"""Authoritative SQLite repository for PolyFusion local accounts."""

from __future__ import annotations

import hashlib
import os
import re
import secrets
import sqlite3
import time
from collections.abc import Iterator, Sequence
from contextlib import contextmanager
from email.utils import parseaddr
from pathlib import Path
from typing import Any

LOCAL_AUTH_DB_ENV = "POLYFUSION_LOCAL_AUTH_DB"
SCHEMA_VERSION = 1
BUSY_TIMEOUT_MS = 10_000
SESSION_TTL_SECONDS = 7 * 24 * 60 * 60
MAX_EMAIL_LEN = 254
MAX_LIST_LIMIT = 500

_EMAIL_RE = re.compile(
    r"^[A-Za-z0-9!#$%&'*+/=?^_`{|}~-]+(?:\.[A-Za-z0-9!#$%&'*+/=?^_`{|}~-]+)*@"
    r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?"
    r"(?:\.[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?)+$"
)


class LocalAccountError(RuntimeError):
    """Base error for local-account repository operations."""


class MigrationError(LocalAccountError):
    """Raised when an existing database cannot be migrated safely."""


class NormalizedEmailCollisionError(MigrationError):
    """Raised when legacy rows share the same canonical email address."""

    def __init__(self, collisions: dict[str, list[str]]):
        self.collisions = collisions
        details = "; ".join(
            f"{email}: {', '.join(user_ids)}"
            for email, user_ids in sorted(collisions.items())
        )
        super().__init__(f"normalized email collisions detected: {details}")


class AdminRequiredError(LocalAccountError):
    """Raised when the requested user does not have the admin role."""


class LastAdminError(LocalAccountError):
    """Raised when an operation would remove the final administrator."""


def database_path(explicit: str | os.PathLike[str] | None = None) -> Path:
    """Resolve the configured local-auth database path."""
    if explicit is not None and str(explicit).strip():
        return Path(explicit).expanduser()
    configured = os.environ.get(LOCAL_AUTH_DB_ENV, "").strip()
    if configured:
        return Path(configured).expanduser()
    return Path.home() / ".polyfusion" / "auth.sqlite3"


def normalize_email(email: str) -> str:
    """Validate an address and return its canonical case-folded mailbox."""
    if not isinstance(email, str):
        raise ValueError("invalid email format")
    email = email.strip()
    if not email or len(email) > MAX_EMAIL_LEN:
        raise ValueError("invalid email format")
    if "\x00" in email or any(ord(char) < 32 or ord(char) == 127 for char in email):
        raise ValueError("invalid email format")
    _real_name, address = parseaddr(email)
    if not address or "@" not in address or not _EMAIL_RE.fullmatch(address):
        raise ValueError("invalid email format")
    return address.casefold()


def _secure_storage(path: Path) -> None:
    parent_existed = path.parent.exists()
    path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    if not parent_existed:
        os.chmod(path.parent, 0o700)
    elif path.parent.stat().st_mode & 0o077:
        raise LocalAccountError(
            f"local account directory must have mode 0700: {path.parent}"
        )
    for candidate in (path, Path(f"{path}-wal"), Path(f"{path}-shm")):
        if candidate.exists():
            os.chmod(candidate, 0o600)


def _configure(conn: sqlite3.Connection) -> None:
    conn.row_factory = sqlite3.Row
    conn.execute(f"PRAGMA busy_timeout = {BUSY_TIMEOUT_MS}")
    conn.execute("PRAGMA foreign_keys = ON")
    if str(conn.execute("PRAGMA journal_mode").fetchone()[0]).lower() != "wal":
        conn.execute("PRAGMA journal_mode = WAL")


def _columns(conn: sqlite3.Connection, table: str) -> set[str]:
    return {str(row["name"]) for row in conn.execute(f"PRAGMA table_info({table})")}


def _add_missing_user_columns(conn: sqlite3.Connection) -> None:
    columns = _columns(conn, "local_users")
    additions = {
        "email_verified": "INTEGER NOT NULL DEFAULT 1",
        "verify_token_jti": "TEXT",
        "reset_token_jti": "TEXT",
        "normalized_email": "TEXT",
        "is_admin": "INTEGER NOT NULL DEFAULT 0 CHECK (is_admin IN (0, 1))",
    }
    for name, declaration in additions.items():
        if name not in columns:
            conn.execute(f"ALTER TABLE local_users ADD COLUMN {name} {declaration}")


def _backfill_normalized_emails(conn: sqlite3.Connection) -> None:
    normalized_to_ids: dict[str, list[str]] = {}
    updates: list[tuple[str, str]] = []
    for row in conn.execute("SELECT user_id, email FROM local_users ORDER BY user_id"):
        user_id = str(row["user_id"])
        try:
            normalized = normalize_email(str(row["email"]))
        except (TypeError, ValueError) as exc:
            raise MigrationError(
                f"local user {user_id!r} has an invalid email address"
            ) from exc
        normalized_to_ids.setdefault(normalized, []).append(user_id)
        updates.append((normalized, user_id))

    collisions = {
        email: user_ids
        for email, user_ids in normalized_to_ids.items()
        if len(user_ids) > 1
    }
    if collisions:
        raise NormalizedEmailCollisionError(collisions)
    conn.executemany(
        "UPDATE local_users SET normalized_email = ? WHERE user_id = ?", updates
    )


def _schema_is_current(conn: sqlite3.Connection) -> bool:
    required_tables = {
        "local_users",
        "local_auth_meta",
        "local_sessions",
        "local_admin_role_audit",
    }
    tables = {
        str(row["name"])
        for row in conn.execute("SELECT name FROM sqlite_master WHERE type = 'table'")
    }
    if not required_tables <= tables:
        return False
    required_user_columns = {
        "user_id",
        "username",
        "email",
        "salt",
        "password_hash",
        "affiliation",
        "created_at",
        "email_verified",
        "verify_token_jti",
        "reset_token_jti",
        "normalized_email",
        "is_admin",
    }
    if not required_user_columns <= _columns(conn, "local_users"):
        return False
    required_indexes = {
        "local_users_normalized_email_uidx",
        "local_sessions_user_idx",
        "local_admin_role_audit_target_idx",
    }
    indexes = {
        str(row["name"])
        for row in conn.execute("SELECT name FROM sqlite_master WHERE type = 'index'")
    }
    if not required_indexes <= indexes:
        return False
    return not conn.execute(
        "SELECT 1 FROM local_users WHERE normalized_email IS NULL LIMIT 1"
    ).fetchone()


def _migrate_connection(conn: sqlite3.Connection) -> None:
    version = int(conn.execute("PRAGMA user_version").fetchone()[0])
    if version > SCHEMA_VERSION:
        raise MigrationError(
            f"database schema version {version} is newer than supported "
            f"version {SCHEMA_VERSION}"
        )
    if version == SCHEMA_VERSION and _schema_is_current(conn):
        return

    conn.execute("BEGIN IMMEDIATE")
    try:
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS local_users (
                user_id TEXT PRIMARY KEY,
                username TEXT NOT NULL UNIQUE,
                email TEXT NOT NULL UNIQUE,
                salt TEXT NOT NULL,
                password_hash TEXT NOT NULL,
                affiliation TEXT,
                created_at REAL NOT NULL,
                email_verified INTEGER NOT NULL DEFAULT 1,
                verify_token_jti TEXT,
                reset_token_jti TEXT,
                normalized_email TEXT,
                is_admin INTEGER NOT NULL DEFAULT 0 CHECK (is_admin IN (0, 1))
            )
            """
        )
        _add_missing_user_columns(conn)
        _backfill_normalized_emails(conn)
        conn.execute(
            """
            CREATE UNIQUE INDEX IF NOT EXISTS local_users_normalized_email_uidx
            ON local_users(normalized_email)
            """
        )
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS local_auth_meta (
                key TEXT PRIMARY KEY,
                value TEXT NOT NULL
            )
            """
        )
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS local_sessions (
                session_id TEXT PRIMARY KEY,
                user_id TEXT NOT NULL
                    REFERENCES local_users(user_id) ON DELETE CASCADE,
                refresh_token_hash TEXT NOT NULL UNIQUE,
                created_at REAL NOT NULL,
                expires_at REAL NOT NULL,
                last_used_at REAL NOT NULL,
                revoked_at REAL
            )
            """
        )
        conn.execute(
            """
            CREATE INDEX IF NOT EXISTS local_sessions_user_idx
            ON local_sessions(user_id, revoked_at, expires_at)
            """
        )
        conn.execute(
            """
            CREATE TABLE IF NOT EXISTS local_admin_role_audit (
                id INTEGER PRIMARY KEY AUTOINCREMENT,
                target_user_id TEXT NOT NULL,
                target_email TEXT NOT NULL,
                old_is_admin INTEGER NOT NULL CHECK (old_is_admin IN (0, 1)),
                new_is_admin INTEGER NOT NULL CHECK (new_is_admin IN (0, 1)),
                operator TEXT NOT NULL,
                reason TEXT NOT NULL,
                changed_at REAL NOT NULL
            )
            """
        )
        conn.execute(
            """
            CREATE INDEX IF NOT EXISTS local_admin_role_audit_target_idx
            ON local_admin_role_audit(target_user_id, changed_at DESC, id DESC)
            """
        )
        conn.execute(f"PRAGMA user_version = {SCHEMA_VERSION}")
        conn.commit()
    except Exception:
        conn.rollback()
        raise


def open_connection(
    db: str | os.PathLike[str] | None = None,
    *,
    migrate_schema: bool = True,
) -> sqlite3.Connection:
    """Open a configured SQLite connection and migrate it when requested."""
    path = database_path(db)
    _secure_storage(path)
    conn = sqlite3.connect(path, timeout=BUSY_TIMEOUT_MS / 1000)
    try:
        _configure(conn)
        _secure_storage(path)
        if migrate_schema:
            _migrate_connection(conn)
        return conn
    except Exception:
        conn.close()
        raise


@contextmanager
def connection(
    db: str | os.PathLike[str] | None = None,
    *,
    migrate_schema: bool = True,
) -> Iterator[sqlite3.Connection]:
    """Yield a configured connection with commit/rollback handling."""
    conn = open_connection(db, migrate_schema=migrate_schema)
    try:
        yield conn
        conn.commit()
    except Exception:
        conn.rollback()
        raise
    finally:
        conn.close()
        _secure_storage(database_path(db))


@contextmanager
def existing_connection(
    db: str | os.PathLike[str] | None = None,
    *,
    writable: bool = False,
    migrate_schema: bool = False,
) -> Iterator[sqlite3.Connection]:
    """Open an existing authority database without silently creating one.

    Operator inspection commands use a read-only URI and intentionally avoid
    migration and WAL-mode changes.  Mutating operator commands may request a
    writable connection, but still fail before touching a mistyped path.
    """
    path = database_path(db)
    if not path.is_file():
        raise LocalAccountError(f"local account database does not exist: {path}")
    mode = "rw" if writable else "ro"
    uri = f"{path.resolve().as_uri()}?mode={mode}"
    conn = sqlite3.connect(uri, uri=True, timeout=BUSY_TIMEOUT_MS / 1000)
    conn.row_factory = sqlite3.Row
    conn.execute(f"PRAGMA busy_timeout = {BUSY_TIMEOUT_MS}")
    conn.execute("PRAGMA foreign_keys = ON")
    try:
        if migrate_schema:
            _migrate_connection(conn)
        yield conn
        if writable:
            conn.commit()
    except Exception:
        if writable:
            conn.rollback()
        raise
    finally:
        conn.close()


def migrate(db: str | os.PathLike[str] | None = None) -> dict[str, Any]:
    with connection(db) as conn:
        return check_database(conn)


def row_by_id(conn: sqlite3.Connection, user_id: str) -> sqlite3.Row | None:
    return conn.execute(
        "SELECT * FROM local_users WHERE user_id = ?", (str(user_id).strip(),)
    ).fetchone()


def row_by_email(conn: sqlite3.Connection, email: str) -> sqlite3.Row | None:
    return conn.execute(
        "SELECT * FROM local_users WHERE normalized_email = ?",
        (normalize_email(email),),
    ).fetchone()


def get_user_by_id(
    user_id: str, db: str | os.PathLike[str] | None = None
) -> sqlite3.Row | None:
    with connection(db) as conn:
        return row_by_id(conn, user_id)


def get_user_by_email(
    email: str, db: str | os.PathLike[str] | None = None
) -> sqlite3.Row | None:
    with connection(db) as conn:
        return row_by_email(conn, email)


def insert_user(
    conn: sqlite3.Connection,
    *,
    user_id: str,
    username: str,
    email: str,
    salt: str,
    password_hash: str,
    affiliation: str | None,
    created_at: float,
    email_verified: bool,
) -> None:
    """Insert a non-admin local account with normalized identity fields."""
    conn.execute(
        """
        INSERT INTO local_users(
            user_id, username, email, normalized_email, salt, password_hash,
            affiliation, created_at, email_verified, is_admin
        ) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, 0)
        """,
        (
            user_id,
            username,
            email,
            normalize_email(email),
            salt,
            password_hash,
            affiliation,
            float(created_at),
            int(bool(email_verified)),
        ),
    )


def _like_pattern(value: str) -> str:
    escaped = value.casefold().replace("\\", "\\\\")
    escaped = escaped.replace("%", "\\%").replace("_", "\\_")
    return f"%{escaped}%"


def _directory_where(
    *, q: str | None = None, affiliation: str | None = None
) -> tuple[str, list[str]]:
    clauses: list[str] = []
    params: list[str] = []
    if q and q.strip():
        pattern = _like_pattern(q.strip()[:64])
        clauses.append(
            "(lower(username) LIKE ? ESCAPE '\\' "
            "OR normalized_email LIKE ? ESCAPE '\\')"
        )
        params.extend((pattern, pattern))
    if affiliation is not None and affiliation.strip():
        clauses.append("affiliation = ?")
        params.append(affiliation.strip()[:128])
    return (" WHERE " + " AND ".join(clauses) if clauses else ""), params


def list_users(
    conn: sqlite3.Connection,
    *,
    limit: int = 50,
    offset: int = 0,
    q: str | None = None,
    affiliation: str | None = None,
) -> tuple[int, list[sqlite3.Row]]:
    """Return exact filtered total and one stable user-directory page."""
    limit = max(1, min(int(limit), MAX_LIST_LIMIT))
    offset = max(0, int(offset))
    where, params = _directory_where(q=q, affiliation=affiliation)
    total = int(
        conn.execute(f"SELECT COUNT(*) FROM local_users{where}", params).fetchone()[0]
    )
    rows = conn.execute(
        f"""
        SELECT user_id, username, email, affiliation, email_verified,
               is_admin, created_at
        FROM local_users{where}
        ORDER BY created_at DESC, user_id DESC
        LIMIT ? OFFSET ?
        """,
        [*params, limit, offset],
    ).fetchall()
    return total, rows


def count_users(conn: sqlite3.Connection) -> int:
    return int(conn.execute("SELECT COUNT(*) FROM local_users").fetchone()[0])


def count_new_users(
    conn: sqlite3.Connection, *, since: float
) -> int:
    return int(
        conn.execute(
            "SELECT COUNT(*) FROM local_users WHERE created_at >= ?", (float(since),)
        ).fetchone()[0]
    )


def top_affiliations(conn: sqlite3.Connection, *, limit: int = 10) -> list[dict]:
    limit = max(1, min(int(limit), 100))
    return [
        {"affiliation": str(row["affiliation"] or ""), "count": int(row["n"])}
        for row in conn.execute(
            """
            SELECT COALESCE(affiliation, '') AS affiliation, COUNT(*) AS n
            FROM local_users
            GROUP BY COALESCE(affiliation, '')
            ORDER BY n DESC, affiliation ASC
            LIMIT ?
            """,
            (limit,),
        )
    ]


def batch_usernames(
    conn: sqlite3.Connection, user_ids: Sequence[str]
) -> dict[str, str]:
    unique_ids = list(dict.fromkeys(str(user_id) for user_id in user_ids if user_id))
    result: dict[str, str] = {}
    for start in range(0, len(unique_ids), 500):
        batch = unique_ids[start : start + 500]
        placeholders = ",".join("?" for _ in batch)
        rows = conn.execute(
            f"SELECT user_id, username FROM local_users "
            f"WHERE user_id IN ({placeholders})",
            batch,
        ).fetchall()
        result.update({str(row["user_id"]): str(row["username"]) for row in rows})
    return result


def assert_admin(conn: sqlite3.Connection, user_id: str) -> sqlite3.Row:
    row = row_by_id(conn, user_id)
    if row is None or not bool(row["is_admin"]):
        raise AdminRequiredError("administrator role required")
    return row


@contextmanager
def _immediate_transaction(conn: sqlite3.Connection) -> Iterator[None]:
    if conn.in_transaction:
        savepoint = "local_accounts_immediate"
        conn.execute(f"SAVEPOINT {savepoint}")
        try:
            yield
            conn.execute(f"RELEASE SAVEPOINT {savepoint}")
        except Exception:
            conn.execute(f"ROLLBACK TO SAVEPOINT {savepoint}")
            conn.execute(f"RELEASE SAVEPOINT {savepoint}")
            raise
        return

    conn.execute("BEGIN IMMEDIATE")
    try:
        yield
        conn.commit()
    except Exception:
        conn.rollback()
        raise


def _role_input(operator: str, reason: str) -> tuple[str, str]:
    operator = str(operator).strip()
    reason = str(reason).strip()
    if not operator:
        raise ValueError("operator is required")
    if not reason:
        raise ValueError("reason is required")
    return operator, reason


def set_admin_role(
    conn: sqlite3.Connection,
    user_id: str,
    *,
    is_admin: bool,
    operator: str,
    reason: str,
    now: float | None = None,
) -> bool:
    """Set one role and append its audit row in the same write transaction."""
    operator, reason = _role_input(operator, reason)
    changed_at = time.time() if now is None else float(now)
    new_value = int(bool(is_admin))
    with _immediate_transaction(conn):
        row = row_by_id(conn, user_id)
        if row is None:
            raise LocalAccountError("local user not found")
        old_value = int(bool(row["is_admin"]))
        if old_value == new_value:
            return False
        if old_value and not new_value:
            count = int(
                conn.execute(
                    "SELECT COUNT(*) FROM local_users WHERE is_admin = 1"
                ).fetchone()[0]
            )
            if count <= 1:
                raise LastAdminError("cannot revoke the final administrator")
        conn.execute(
            "UPDATE local_users SET is_admin = ? WHERE user_id = ?",
            (new_value, row["user_id"]),
        )
        conn.execute(
            """
            INSERT INTO local_admin_role_audit(
                target_user_id, target_email, old_is_admin, new_is_admin,
                operator, reason, changed_at
            ) VALUES(?, ?, ?, ?, ?, ?, ?)
            """,
            (
                row["user_id"],
                row["email"],
                old_value,
                new_value,
                operator,
                reason,
                changed_at,
            ),
        )
    return True


def grant_admin(
    conn: sqlite3.Connection,
    user_id: str,
    *,
    operator: str,
    reason: str,
    now: float | None = None,
) -> bool:
    return set_admin_role(
        conn,
        user_id,
        is_admin=True,
        operator=operator,
        reason=reason,
        now=now,
    )


def revoke_admin(
    conn: sqlite3.Connection,
    user_id: str,
    *,
    operator: str,
    reason: str,
    now: float | None = None,
) -> bool:
    return set_admin_role(
        conn,
        user_id,
        is_admin=False,
        operator=operator,
        reason=reason,
        now=now,
    )


def list_admins(conn: sqlite3.Connection) -> list[sqlite3.Row]:
    return conn.execute(
        """
        SELECT user_id, username, email, created_at
        FROM local_users WHERE is_admin = 1
        ORDER BY created_at ASC, user_id ASC
        """
    ).fetchall()


def list_role_audit(
    conn: sqlite3.Connection, *, limit: int = 100
) -> list[sqlite3.Row]:
    limit = max(1, min(int(limit), MAX_LIST_LIMIT))
    return conn.execute(
        """
        SELECT id, target_user_id, target_email, old_is_admin, new_is_admin,
               operator, reason, changed_at
        FROM local_admin_role_audit
        ORDER BY changed_at DESC, id DESC
        LIMIT ?
        """,
        (limit,),
    ).fetchall()


def hash_refresh_token(token: str) -> str:
    if not isinstance(token, str) or not token:
        raise ValueError("refresh token is required")
    return hashlib.sha256(token.encode("utf-8")).hexdigest()


def _new_refresh_token() -> str:
    return f"local-{secrets.token_urlsafe(48)}"


def create_session(
    conn: sqlite3.Connection,
    user_id: str,
    *,
    ttl_seconds: int = SESSION_TTL_SECONDS,
    token: str | None = None,
    now: float | None = None,
) -> dict[str, Any]:
    if row_by_id(conn, user_id) is None:
        raise LocalAccountError("local user not found")
    if int(ttl_seconds) <= 0:
        raise ValueError("ttl_seconds must be positive")
    created_at = time.time() if now is None else float(now)
    token = token or _new_refresh_token()
    session_id = f"session-{secrets.token_urlsafe(24)}"
    conn.execute(
        """
        INSERT INTO local_sessions(
            session_id, user_id, refresh_token_hash, created_at,
            expires_at, last_used_at, revoked_at
        ) VALUES(?, ?, ?, ?, ?, ?, NULL)
        """,
        (
            session_id,
            user_id,
            hash_refresh_token(token),
            created_at,
            created_at + int(ttl_seconds),
            created_at,
        ),
    )
    return {
        "session_id": session_id,
        "refresh_token": token,
        "user_id": user_id,
        "created_at": created_at,
        "expires_at": created_at + int(ttl_seconds),
    }


def active_session_by_id(
    conn: sqlite3.Connection, session_id: str, *, now: float | None = None
) -> sqlite3.Row | None:
    checked_at = time.time() if now is None else float(now)
    return conn.execute(
        """
        SELECT s.*, u.username, u.email, u.affiliation, u.email_verified,
               u.is_admin
        FROM local_sessions AS s
        JOIN local_users AS u ON u.user_id = s.user_id
        WHERE s.session_id = ? AND s.revoked_at IS NULL AND s.expires_at > ?
        """,
        (str(session_id).strip(), checked_at),
    ).fetchone()


def active_session_by_refresh(
    conn: sqlite3.Connection, token: str, *, now: float | None = None
) -> sqlite3.Row | None:
    checked_at = time.time() if now is None else float(now)
    return conn.execute(
        """
        SELECT s.*, u.username, u.email, u.affiliation, u.email_verified,
               u.is_admin
        FROM local_sessions AS s
        JOIN local_users AS u ON u.user_id = s.user_id
        WHERE s.refresh_token_hash = ? AND s.revoked_at IS NULL
              AND s.expires_at > ?
        """,
        (hash_refresh_token(token), checked_at),
    ).fetchone()


def rotate_session(
    conn: sqlite3.Connection,
    token: str,
    *,
    ttl_seconds: int = SESSION_TTL_SECONDS,
    now: float | None = None,
) -> dict[str, Any] | None:
    """Atomically consume an active refresh token and issue its replacement."""
    rotated_at = time.time() if now is None else float(now)
    with _immediate_transaction(conn):
        old = active_session_by_refresh(conn, token, now=rotated_at)
        if old is None:
            return None
        revoked = conn.execute(
            """
            UPDATE local_sessions SET revoked_at = ?, last_used_at = ?
            WHERE session_id = ? AND revoked_at IS NULL
            """,
            (rotated_at, rotated_at, old["session_id"]),
        )
        if revoked.rowcount != 1:
            return None
        replacement = create_session(
            conn,
            str(old["user_id"]),
            ttl_seconds=ttl_seconds,
            now=rotated_at,
        )
    return replacement


def revoke_session_by_id(
    conn: sqlite3.Connection, session_id: str, *, now: float | None = None
) -> bool:
    revoked_at = time.time() if now is None else float(now)
    cursor = conn.execute(
        """
        UPDATE local_sessions SET revoked_at = ?
        WHERE session_id = ? AND revoked_at IS NULL
        """,
        (revoked_at, str(session_id).strip()),
    )
    return cursor.rowcount == 1


def revoke_refresh_token(
    conn: sqlite3.Connection, token: str, *, now: float | None = None
) -> bool:
    revoked_at = time.time() if now is None else float(now)
    cursor = conn.execute(
        """
        UPDATE local_sessions SET revoked_at = ?
        WHERE refresh_token_hash = ? AND revoked_at IS NULL
        """,
        (revoked_at, hash_refresh_token(token)),
    )
    return cursor.rowcount == 1


def revoke_user_sessions(
    conn: sqlite3.Connection,
    user_id: str,
    *,
    except_session_id: str | None = None,
    now: float | None = None,
) -> int:
    revoked_at = time.time() if now is None else float(now)
    if except_session_id:
        cursor = conn.execute(
            """
            UPDATE local_sessions SET revoked_at = ?
            WHERE user_id = ? AND session_id != ? AND revoked_at IS NULL
            """,
            (revoked_at, user_id, except_session_id),
        )
    else:
        cursor = conn.execute(
            """
            UPDATE local_sessions SET revoked_at = ?
            WHERE user_id = ? AND revoked_at IS NULL
            """,
            (revoked_at, user_id),
        )
    return int(cursor.rowcount)


def delete_user(conn: sqlite3.Connection, user_id: str) -> bool:
    """Delete one account, refusing to remove the final administrator."""
    with _immediate_transaction(conn):
        row = row_by_id(conn, user_id)
        if row is None:
            return False
        if bool(row["is_admin"]):
            admins = int(
                conn.execute(
                    "SELECT COUNT(*) FROM local_users WHERE is_admin = 1"
                ).fetchone()[0]
            )
            if admins <= 1:
                raise LastAdminError("cannot delete the final administrator")
        cursor = conn.execute(
            "DELETE FROM local_users WHERE user_id = ?", (row["user_id"],)
        )
        return cursor.rowcount == 1


def check_database(conn: sqlite3.Connection) -> dict[str, Any]:
    required_tables = {
        "local_users",
        "local_auth_meta",
        "local_sessions",
        "local_admin_role_audit",
    }
    present = {
        str(row["name"])
        for row in conn.execute(
            "SELECT name FROM sqlite_master WHERE type = 'table'"
        )
    }
    version = int(conn.execute("PRAGMA user_version").fetchone()[0])
    foreign_keys = bool(conn.execute("PRAGMA foreign_keys").fetchone()[0])
    journal_mode = str(conn.execute("PRAGMA journal_mode").fetchone()[0]).lower()
    timeout = int(conn.execute("PRAGMA busy_timeout").fetchone()[0])
    missing_normalized = int(
        conn.execute(
            "SELECT COUNT(*) FROM local_users WHERE normalized_email IS NULL"
        ).fetchone()[0]
    )
    return {
        "ok": (
            version == SCHEMA_VERSION
            and required_tables <= present
            and foreign_keys
            and journal_mode == "wal"
            and timeout >= BUSY_TIMEOUT_MS
            and missing_normalized == 0
        ),
        "schema_version": version,
        "expected_schema_version": SCHEMA_VERSION,
        "journal_mode": journal_mode,
        "foreign_keys": foreign_keys,
        "busy_timeout_ms": timeout,
        "missing_tables": sorted(required_tables - present),
        "users_without_normalized_email": missing_normalized,
        "user_count": count_users(conn),
        "admin_count": len(list_admins(conn)),
    }


def integrity_check(db: str | os.PathLike[str] | None = None) -> list[str]:
    """Inspect an existing database without migrating or changing journal mode."""
    path = database_path(db)
    if not path.is_file():
        raise LocalAccountError(f"local account database does not exist: {path}")
    uri = f"{path.resolve().as_uri()}?mode=ro"
    conn = sqlite3.connect(uri, uri=True, timeout=BUSY_TIMEOUT_MS / 1000)
    try:
        return [str(row[0]) for row in conn.execute("PRAGMA integrity_check")]
    finally:
        conn.close()


def backup_database(
    destination: str | os.PathLike[str],
    *,
    db: str | os.PathLike[str] | None = None,
) -> Path:
    """Create a consistent online backup without migrating the source.

    The source is opened read-only so its ``user_version``, schema, and journal
    mode are never changed as a side effect of backing it up; migration remains
    an explicit ``migrate`` step. The destination is secured with mode ``0600``
    and a ``0700`` parent directory.
    """
    source_path = database_path(db)
    if not source_path.is_file():
        raise LocalAccountError(
            f"local account database does not exist: {source_path}"
        )
    destination_path = Path(destination).expanduser()
    if source_path.resolve() == destination_path.resolve():
        raise ValueError("backup destination must differ from source database")
    _secure_storage(destination_path)
    source_uri = f"{source_path.resolve().as_uri()}?mode=ro"
    source = sqlite3.connect(source_uri, uri=True, timeout=BUSY_TIMEOUT_MS / 1000)
    target = sqlite3.connect(str(destination_path))
    try:
        source.backup(target)
    finally:
        target.close()
        source.close()
    _secure_storage(destination_path)
    return destination_path
