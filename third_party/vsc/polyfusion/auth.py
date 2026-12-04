"""Local-only user authentication and persisted session management for VSC."""

from __future__ import annotations

import hashlib
import hmac
import os
import re
import secrets
import sqlite3
import time
import uuid
from email.utils import parseaddr
from typing import Optional

import jwt as _pyjwt

from polyfusion import email_send
from polyfusion import local_accounts

_USERNAME_RE = re.compile(r"^[a-zA-Z0-9_-]{3,32}$")
_EMAIL_RE = re.compile(
    r"^[A-Za-z0-9!#$%&'*+/=?^_`{|}~-]+(?:\.[A-Za-z0-9!#$%&'*+/=?^_`{|}~-]+)*@"
    r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?"
    r"(?:\.[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?)+$"
)
_MIN_PASSWORD_LEN = 8
MAX_EMAIL_LEN = 254
_ACCESS_TTL = 3600
_EMAIL_CONFIRM_ENV = "POLYFUSION_REQUIRE_EMAIL_CONFIRMATION"
_LOCAL_AUTH_DB_ENV = local_accounts.LOCAL_AUTH_DB_ENV
_LOCAL_AUTH_ISSUER = "polyfusion-local-auth"
_LOCAL_VERIFY_ISSUER = "polyfusion-local-auth-verify"
_LOCAL_VERIFY_PROVIDER = "local-verify"
_LOCAL_VERIFY_TTL = 86_400
_LOCAL_RESET_PROVIDER = "local-password-reset"
_LOCAL_RESET_TTL = 3_600
_LOCAL_AUTH_ITERATIONS = 210_000
_PUBLIC_BASE_URL_ENV = "PUBLIC_BASE_URL"


class AuthError(Exception):
    """Raised for user-facing authentication failures."""


class AuthConfigError(AuthError):
    """Raised when a request cannot be served because local auth is misconfigured.

    Distinct from :class:`AuthError` (a client input problem) so the HTTP layer can
    map it to a service-level status. Example: email confirmation is required but
    email delivery is not configured, so registration must fail closed rather than
    silently create a verified account.
    """


class AuthStorageError(AuthError):
    """Raised when local account/session storage cannot be consulted safely."""


class EmailVerificationRequired(AuthError):
    """Raised after a correct password is supplied for an unverified account."""

    def __init__(self, email: str):
        super().__init__("email verification required")
        self.email = email


def email_confirmation_required() -> bool:
    return os.environ.get(_EMAIL_CONFIRM_ENV, "1").strip().lower() not in {
        "0",
        "false",
        "no",
        "off",
    }


def smtp_verification_active() -> bool:
    return email_confirmation_required() and email_send.smtp_enabled()


def _local_auth_db_path():
    return local_accounts.database_path()


def _local_conn():
    return local_accounts.open_connection()


def _local_row_by_id(conn: sqlite3.Connection, user_id: str):
    return local_accounts.row_by_id(conn, user_id)


def _local_row_by_email(conn: sqlite3.Connection, email: str):
    return local_accounts.row_by_email(conn, email)


def _local_secret(conn: sqlite3.Connection) -> str:
    row = conn.execute(
        "SELECT value FROM local_auth_meta WHERE key = 'jwt_secret'"
    ).fetchone()
    if row:
        return str(row["value"])
    secret = secrets.token_urlsafe(48)
    conn.execute(
        "INSERT INTO local_auth_meta(key, value) VALUES('jwt_secret', ?)", (secret,)
    )
    return secret


def _hash_password(password: str, salt: bytes) -> str:
    return hashlib.pbkdf2_hmac(
        "sha256", password.encode("utf-8"), salt, _LOCAL_AUTH_ITERATIONS
    ).hex()


def _local_email_verified(row: sqlite3.Row) -> bool:
    return bool(row["email_verified"])


def _local_user_dict(row: sqlite3.Row) -> dict:
    return {
        "user_id": row["user_id"],
        "username": row["username"],
        "email": row["email"],
        "email_verified": _local_email_verified(row),
        "affiliation": row["affiliation"],
        "is_admin": bool(row["is_admin"]),
        "auth_provider": "local",
    }


def validate_username(name: str) -> str:
    if not isinstance(name, str):
        raise AuthError("username must be a string")
    name = name.strip()
    if not _USERNAME_RE.match(name):
        raise AuthError("username must be 3-32 chars of [a-zA-Z0-9_-]")
    return name


def validate_password(password: str) -> None:
    if not isinstance(password, str) or len(password) < _MIN_PASSWORD_LEN:
        raise AuthError(f"password must be at least {_MIN_PASSWORD_LEN} characters")


def validate_email(email: str) -> str:
    if not isinstance(email, str):
        raise AuthError("invalid email format")
    email = email.strip()
    if not email or len(email) > MAX_EMAIL_LEN:
        raise AuthError("invalid email format")
    if "\x00" in email or any(ord(ch) < 32 or ord(ch) == 127 for ch in email):
        raise AuthError("invalid email format")
    _real_name, address = parseaddr(email)
    if not address or "@" not in address or not _EMAIL_RE.match(address):
        raise AuthError("invalid email format")
    return address.casefold()


def _public_base_url() -> str:
    raw = (os.environ.get(_PUBLIC_BASE_URL_ENV) or "").strip().rstrip("/")
    return raw or "http://localhost:8765"


def _build_verify_url(token: str) -> str:
    return f"{_public_base_url()}/api/auth/verify-email?token={token}"


def _build_password_reset_url(token: str) -> str:
    return f"{_public_base_url()}/?reset_token={token}"


def _issue_purpose_token(
    conn: sqlite3.Connection,
    row: sqlite3.Row,
    *,
    provider: str,
    purpose: str,
    ttl: int,
    column: str,
) -> str:
    jti = secrets.token_urlsafe(16)
    conn.execute(
        f"UPDATE local_users SET {column} = ? WHERE user_id = ?",
        (jti, row["user_id"]),
    )
    now = int(time.time())
    return _pyjwt.encode(
        {
            "iss": _LOCAL_VERIFY_ISSUER,
            "provider": provider,
            "sub": row["user_id"],
            "email": row["email"],
            "jti": jti,
            "purpose": purpose,
            "iat": now,
            "exp": now + ttl,
        },
        _local_secret(conn),
        algorithm="HS256",
    )


def _local_issue_verify_token(conn: sqlite3.Connection, row: sqlite3.Row) -> str:
    return _issue_purpose_token(
        conn,
        row,
        provider=_LOCAL_VERIFY_PROVIDER,
        purpose="verify-email",
        ttl=_LOCAL_VERIFY_TTL,
        column="verify_token_jti",
    )


def _local_issue_password_reset_token(
    conn: sqlite3.Connection, row: sqlite3.Row
) -> str:
    return _issue_purpose_token(
        conn,
        row,
        provider=_LOCAL_RESET_PROVIDER,
        purpose="reset-password",
        ttl=_LOCAL_RESET_TTL,
        column="reset_token_jti",
    )


def _decode_purpose_token(
    token: str, *, provider: str, purpose: str, expired_message: str
) -> tuple[dict, sqlite3.Connection, sqlite3.Row]:
    if not token:
        raise AuthError("invalid reset link")
    try:
        unverified = _pyjwt.decode(token, options={"verify_signature": False})
    except Exception as exc:
        raise AuthError("invalid reset link") from exc
    if (
        unverified.get("provider") != provider
        or unverified.get("iss") != _LOCAL_VERIFY_ISSUER
        or unverified.get("purpose") != purpose
    ):
        raise AuthError("invalid reset link")
    conn = _local_conn()
    try:
        row = _local_row_by_id(conn, str(unverified.get("sub") or ""))
        if row is None:
            raise AuthError("invalid reset link")
        try:
            claims = _pyjwt.decode(
                token,
                _local_secret(conn),
                algorithms=["HS256"],
                issuer=_LOCAL_VERIFY_ISSUER,
                options={"verify_aud": False},
            )
        except _pyjwt.ExpiredSignatureError as exc:
            raise AuthError(expired_message) from exc
        except _pyjwt.PyJWTError as exc:
            raise AuthError("invalid reset link") from exc
        if not claims.get("jti"):
            raise AuthError("invalid reset link")
        return claims, conn, row
    except Exception:
        conn.close()
        raise


def _register_local(
    username: str,
    email: str,
    password: str,
    *,
    affiliation: str | None,
    verified: bool,
) -> tuple[str, str | None]:
    user_id = f"local-{uuid.uuid4()}"
    salt = secrets.token_bytes(16)
    try:
        with local_accounts.connection() as conn:
            local_accounts.insert_user(
                conn,
                user_id=user_id,
                username=username,
                email=email,
                salt=salt.hex(),
                password_hash=_hash_password(password, salt),
                affiliation=affiliation,
                created_at=time.time(),
                email_verified=verified,
            )
            token = None
            if not verified:
                row = _local_row_by_id(conn, user_id)
                token = _local_issue_verify_token(conn, row)
            return user_id, token
    except sqlite3.IntegrityError as exc:
        raise AuthError("registration failed") from exc
    except sqlite3.Error as exc:
        raise AuthError("service unavailable") from exc


def register(
    username: str,
    email: str,
    password: str,
    password2: str,
    *,
    affiliation: str | None = None,
) -> dict:
    username = validate_username(username)
    email = validate_email(email)
    validate_password(password)
    if password2 != password:
        raise AuthError("passwords do not match")
    affiliation = affiliation.strip() if affiliation else None
    require_verification = email_confirmation_required()
    if require_verification and not email_send.smtp_enabled():
        # Fail closed: never insert a verified account when the operator asked for
        # email confirmation but cannot deliver the verification message.
        raise AuthConfigError(
            "email confirmation is required but email delivery is not configured"
        )
    user_id, token = _register_local(
        username,
        email,
        password,
        affiliation=affiliation,
        verified=not require_verification,
    )
    sent = False
    if token:
        try:
            email_send.send_verification_email(email, _build_verify_url(token))
            sent = True
        except email_send.EmailSendError:
            sent = False
    return {
        "user_id": user_id,
        "username": username,
        "email": email,
        "email_verification_sent": sent,
        "verification_pending": require_verification,
        "auth_provider": "local",
    }


def _issue_access_token(
    conn: sqlite3.Connection, row: sqlite3.Row, session_id: str
) -> str:
    now = int(time.time())
    return _pyjwt.encode(
        {
            "iss": _LOCAL_AUTH_ISSUER,
            "provider": "local",
            "type": "access",
            "sub": row["user_id"],
            "sid": session_id,
            "iat": now,
            "exp": now + _ACCESS_TTL,
        },
        _local_secret(conn),
        algorithm="HS256",
    )


def _issue_session(
    conn: sqlite3.Connection, row: sqlite3.Row
) -> tuple[str, str, dict]:
    session = local_accounts.create_session(conn, str(row["user_id"]))
    access = _issue_access_token(conn, row, session["session_id"])
    return access, session["refresh_token"], _local_user_dict(row)


def login(email: str, password: str) -> tuple[str, str, dict]:
    email = validate_email(email)
    if not isinstance(password, str) or not password:
        raise AuthError("invalid credentials")
    try:
        with local_accounts.connection() as conn:
            row = _local_row_by_email(conn, email)
            if row is None:
                raise AuthError("invalid credentials")
            expected = _hash_password(password, bytes.fromhex(row["salt"]))
            if not hmac.compare_digest(expected, row["password_hash"]):
                raise AuthError("invalid credentials")
            if not _local_email_verified(row):
                raise EmailVerificationRequired(str(row["email"]))
            return _issue_session(conn, row)
    except AuthError:
        raise
    except (sqlite3.Error, local_accounts.LocalAccountError) as exc:
        raise AuthStorageError("local authentication unavailable") from exc


def _decode_access(token: str, *, verify_exp: bool = True) -> Optional[dict]:
    if not token:
        return None
    try:
        unverified = _pyjwt.decode(token, options={"verify_signature": False})
        if (
            unverified.get("iss") != _LOCAL_AUTH_ISSUER
            or unverified.get("provider") != "local"
            or unverified.get("type") != "access"
            or not unverified.get("sid")
        ):
            return None
        with local_accounts.connection() as conn:
            return _pyjwt.decode(
                token,
                _local_secret(conn),
                algorithms=["HS256"],
                issuer=_LOCAL_AUTH_ISSUER,
                options={"verify_aud": False, "verify_exp": verify_exp},
            )
    except (sqlite3.Error, local_accounts.LocalAccountError) as exc:
        raise AuthStorageError("local authentication unavailable") from exc
    except Exception:
        return None


def _local_claims(token: str) -> Optional[dict]:
    return _decode_access(token)


def verify_jwt(token: str) -> Optional[dict]:
    """Verify a local access JWT and require its persisted session to be active."""
    claims = _decode_access(token)
    if claims is None:
        return None
    try:
        with local_accounts.connection() as conn:
            session = local_accounts.active_session_by_id(
                conn, str(claims.get("sid") or "")
            )
            if session is None or session["user_id"] != claims.get("sub"):
                return None
    except (sqlite3.Error, local_accounts.LocalAccountError) as exc:
        raise AuthStorageError("local authentication unavailable") from exc
    return claims


def is_local_token(access_token: Optional[str]) -> bool:
    return bool(access_token and _decode_access(access_token) is not None)


def get_user(access_token: Optional[str]) -> Optional[dict]:
    claims = verify_jwt(access_token or "")
    if claims is None:
        return None
    try:
        with local_accounts.connection() as conn:
            row = _local_row_by_id(conn, str(claims["sub"]))
            return _local_user_dict(row) if row else None
    except sqlite3.Error:
        return None


def validate_session_tokens(
    access_token: Optional[str], refresh_token: Optional[str] = None
) -> tuple[str, str, str | None] | None:
    """Validate access or rotate a valid refresh token into a new session."""
    if access_token:
        claims = verify_jwt(access_token)
        if claims is not None:
            return str(claims["sub"]), access_token, refresh_token
    if not refresh_token:
        return None
    try:
        with local_accounts.connection() as conn:
            replacement = local_accounts.rotate_session(conn, refresh_token)
            if replacement is None:
                return None
            row = _local_row_by_id(conn, replacement["user_id"])
            if row is None:
                return None
            access = _issue_access_token(conn, row, replacement["session_id"])
            return str(row["user_id"]), access, replacement["refresh_token"]
    except (sqlite3.Error, ValueError):
        return None


def validate_session(
    access_token: Optional[str], refresh_token: Optional[str] = None
) -> Optional[str]:
    session = validate_session_tokens(access_token, refresh_token)
    return session[0] if session else None


def logout(access_token: Optional[str], refresh_token: Optional[str] = None) -> None:
    try:
        with local_accounts.connection() as conn:
            if refresh_token:
                local_accounts.revoke_refresh_token(conn, refresh_token)
            claims = _decode_access(access_token or "", verify_exp=False)
            if claims and claims.get("sid"):
                local_accounts.revoke_session_by_id(conn, str(claims["sid"]))
    except (sqlite3.Error, ValueError):
        pass


def resend_verification(email: str) -> None:
    email = validate_email(email)
    try:
        with local_accounts.connection() as conn:
            row = _local_row_by_email(conn, email)
            if row is None or bool(row["email_verified"]):
                return
            if not smtp_verification_active():
                return
            token = _local_issue_verify_token(conn, row)
        email_send.send_verification_email(email, _build_verify_url(token))
    except email_send.EmailSendError as exc:
        raise AuthError("verification email could not be sent") from exc
    except sqlite3.Error as exc:
        raise AuthError("service unavailable") from exc


def request_password_reset(email: str) -> None:
    email = validate_email(email)
    if not email_send.smtp_enabled():
        raise AuthError("password reset email is not configured")
    try:
        with local_accounts.connection() as conn:
            row = _local_row_by_email(conn, email)
            if row is None:
                return
            token = _local_issue_password_reset_token(conn, row)
        email_send.send_password_reset_email(email, _build_password_reset_url(token))
    except email_send.EmailSendError as exc:
        raise AuthError("password reset email could not be sent") from exc
    except sqlite3.Error as exc:
        raise AuthError("service unavailable") from exc


def verify_email_token(token: str) -> dict:
    try:
        claims, conn, row = _decode_purpose_token(
            token,
            provider=_LOCAL_VERIFY_PROVIDER,
            purpose="verify-email",
            expired_message="verification link expired",
        )
    except AuthError as exc:
        reason = "expired" if "expired" in str(exc) else "invalid"
        return {"ok": False, "already_verified": False, "user_id": None, "reason": reason}
    try:
        user_id = str(row["user_id"])
        if bool(row["email_verified"]):
            return {
                "ok": True,
                "already_verified": True,
                "user_id": user_id,
                "reason": "already_verified",
            }
        if row["verify_token_jti"] != claims["jti"]:
            return {"ok": False, "already_verified": False, "user_id": user_id, "reason": "invalid"}
        conn.execute(
            "UPDATE local_users SET email_verified = 1, verify_token_jti = NULL "
            "WHERE user_id = ?",
            (user_id,),
        )
        conn.commit()
        return {"ok": True, "already_verified": False, "user_id": user_id, "reason": "success"}
    finally:
        conn.close()


def reset_password(
    token: str, password: str, password2: str, *, provider: str = "local"
) -> dict:
    validate_password(password)
    if password2 != password:
        raise AuthError("passwords do not match")
    if provider != "local":
        raise AuthError("invalid reset link")
    claims, conn, row = _decode_purpose_token(
        token,
        provider=_LOCAL_RESET_PROVIDER,
        purpose="reset-password",
        expired_message="reset link expired",
    )
    try:
        if row["reset_token_jti"] != claims["jti"]:
            raise AuthError("invalid reset link")
        salt = secrets.token_bytes(16)
        updated = conn.execute(
            "UPDATE local_users SET salt = ?, password_hash = ?, "
            "reset_token_jti = NULL WHERE user_id = ? AND reset_token_jti = ?",
            (
                salt.hex(),
                _hash_password(password, salt),
                row["user_id"],
                claims["jti"],
            ),
        )
        if updated.rowcount != 1:
            raise AuthError("invalid reset link")
        local_accounts.revoke_user_sessions(conn, str(row["user_id"]))
        conn.commit()
        return {"ok": True, "email": row["email"]}
    finally:
        conn.close()


def change_password(
    access_token: Optional[str], current_password: str, password: str, password2: str
) -> dict:
    validate_password(password)
    if password2 != password:
        raise AuthError("passwords do not match")
    if not current_password:
        raise AuthError("invalid credentials")
    claims = verify_jwt(access_token or "")
    if claims is None:
        raise AuthError("unauthorized")
    try:
        with local_accounts.connection() as conn:
            row = _local_row_by_id(conn, str(claims["sub"]))
            if row is None:
                raise AuthError("unauthorized")
            expected = _hash_password(current_password, bytes.fromhex(row["salt"]))
            if not hmac.compare_digest(expected, row["password_hash"]):
                raise AuthError("invalid credentials")
            salt = secrets.token_bytes(16)
            conn.execute(
                "UPDATE local_users SET salt = ?, password_hash = ?, "
                "reset_token_jti = NULL WHERE user_id = ?",
                (salt.hex(), _hash_password(password, salt), row["user_id"]),
            )
            local_accounts.revoke_user_sessions(
                conn, str(row["user_id"]), except_session_id=str(claims["sid"])
            )
            return {"ok": True}
    except AuthError:
        raise
    except sqlite3.Error as exc:
        raise AuthError("service unavailable") from exc


def delete_local_account(access_token: Optional[str]) -> str:
    claims = verify_jwt(access_token or "")
    if claims is None:
        raise AuthError("unauthorized")
    user_id = str(claims["sub"])
    try:
        with local_accounts.connection() as conn:
            if not local_accounts.delete_user(conn, user_id):
                raise AuthError("account delete failed")
    except local_accounts.LastAdminError as exc:
        raise AuthError(str(exc)) from exc
    except AuthError:
        raise
    except sqlite3.Error as exc:
        raise AuthError("service unavailable") from exc
    return user_id


_COOKIE_TOKEN_RE = re.compile(r"^[A-Za-z0-9_.\-]{8,4096}$")


def parse_session_cookie(cookie_header: Optional[str]) -> Optional[str]:
    if not cookie_header:
        return None
    for part in cookie_header.split(";"):
        if "=" not in part:
            continue
        key, value = part.strip().split("=", 1)
        if key == "polyfusion_session" and _COOKIE_TOKEN_RE.match(value):
            return value
    return None
