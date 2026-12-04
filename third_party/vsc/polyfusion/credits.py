"""Credit-point ledger backed by local SQLite storage."""

from __future__ import annotations

import json
import os
import sqlite3
import time
import uuid
from pathlib import Path
from typing import Any

__all__ = [
    "CreditError",
    "STARTER_CREDITS",
    "FEEDBACK_REWARD_CREDITS",
    "account_summary",
    "award_feedback_reward",
    "balance",
    "debit",
    "delete_user_credits",
    "ensure_registration_grant",
    "ledger_total",
]

STARTER_CREDITS = 100
FEEDBACK_REWARD_CREDITS = 10
_MAX_IDEMPOTENCY_KEY_LEN = 200
_MAX_REASON_LEN = 80
_MAX_SOURCE_TYPE_LEN = 40
_MAX_SOURCE_ID_LEN = 160


class CreditError(ValueError):
    """Raised for credit ledger validation or storage failures."""


def _credits_db_path() -> Path:
    path = os.environ.get("POLYFUSION_CREDITS_DB", "").strip()
    if path:
        return Path(path).expanduser()
    return Path.home() / ".polyfusion" / "credits.sqlite3"


def _conn() -> sqlite3.Connection:
    db_path = _credits_db_path()
    db_path.parent.mkdir(parents=True, exist_ok=True)
    conn = sqlite3.connect(db_path, timeout=10.0, isolation_level=None)
    conn.row_factory = sqlite3.Row
    conn.execute("pragma journal_mode=WAL")
    conn.execute("pragma foreign_keys=ON")
    conn.execute(
        """
        create table if not exists credit_accounts (
          user_id text primary key,
          balance integer not null check (balance >= 0),
          created_at real not null,
          updated_at real not null
        )
        """
    )
    conn.execute(
        """
        create table if not exists credit_ledger (
          id text primary key,
          user_id text not null,
          delta integer not null,
          reason text not null,
          source_type text not null,
          source_id text not null,
          idempotency_key text not null unique,
          balance_after integer not null check (balance_after >= 0),
          status text not null default 'committed',
          metadata text,
          created_at real not null,
          foreign key(user_id) references credit_accounts(user_id) on delete cascade
        )
        """
    )
    conn.execute(
        """
        create index if not exists credit_ledger_user_created_idx
        on credit_ledger (user_id, created_at desc)
        """
    )
    conn.execute(
        """
        create unique index if not exists credit_ledger_user_source_idx
        on credit_ledger (user_id, source_type, source_id)
        """
    )
    return conn


def _json_dumps(value: Any) -> str:
    return json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":"))


def _validate_user_id(user_id: str | None) -> str:
    if not isinstance(user_id, str):
        raise CreditError("user_id is required")
    user_id = user_id.strip()
    if not user_id or user_id in {"__guest__", "__anon__"}:
        raise CreditError("user_id is invalid")
    return user_id


def _validate_text(value: str | None, field: str, maximum: int) -> str:
    if not isinstance(value, str):
        raise CreditError(f"{field} is required")
    value = value.strip()
    if not value or len(value) > maximum:
        raise CreditError(f"{field} is invalid")
    return value


def _validate_positive_amount(amount: int, field: str = "amount") -> int:
    if not isinstance(amount, int) or isinstance(amount, bool) or amount <= 0:
        raise CreditError(f"{field} must be a positive integer")
    return amount


def _existing_event(conn: sqlite3.Connection, idempotency_key: str) -> sqlite3.Row | None:
    return conn.execute(
        """
        select user_id, delta, idempotency_key, balance_after
        from credit_ledger
        where idempotency_key = ?
        limit 1
        """,
        (idempotency_key,),
    ).fetchone()


def _current_balance(conn: sqlite3.Connection, user_id: str) -> int:
    row = conn.execute(
        "select balance from credit_accounts where user_id = ?", (user_id,)
    ).fetchone()
    return int(row["balance"]) if row else 0


def _ensure_account(conn: sqlite3.Connection, user_id: str, now: float) -> None:
    conn.execute(
        """
        insert into credit_accounts (user_id, balance, created_at, updated_at)
        values (?, 0, ?, ?)
        on conflict(user_id) do nothing
        """,
        (user_id, now, now),
    )


def _apply_delta(
    user_id: str,
    delta: int,
    *,
    reason: str,
    source_type: str,
    source_id: str,
    idempotency_key: str,
    metadata: dict[str, Any] | None = None,
) -> dict:
    user_id = _validate_user_id(user_id)
    if not isinstance(delta, int) or isinstance(delta, bool) or delta == 0:
        raise CreditError("delta must be a non-zero integer")
    reason = _validate_text(reason, "reason", _MAX_REASON_LEN)
    source_type = _validate_text(source_type, "source_type", _MAX_SOURCE_TYPE_LEN)
    source_id = _validate_text(source_id, "source_id", _MAX_SOURCE_ID_LEN)
    idempotency_key = _validate_text(
        idempotency_key, "idempotency_key", _MAX_IDEMPOTENCY_KEY_LEN
    )
    created_at = time.time()
    metadata_json = _json_dumps(metadata or {}) if metadata else None

    try:
        with _conn() as conn:
            conn.execute("begin immediate")
            existing = _existing_event(conn, idempotency_key)
            if existing is not None:
                if existing["user_id"] != user_id:
                    conn.rollback()
                    raise CreditError("credit event belongs to another user")
                current_balance = _current_balance(conn, user_id)
                conn.commit()
                return {
                    "credited": False,
                    "applied": False,
                    "delta": int(existing["delta"]),
                    "credit_points": current_balance,
                    "balance": current_balance,
                    "idempotency_key": idempotency_key,
                }

            _ensure_account(conn, user_id, created_at)
            current = _current_balance(conn, user_id)
            next_balance = current + delta
            if next_balance < 0:
                conn.rollback()
                raise CreditError("insufficient credits")
            cursor = conn.execute(
                """
                update credit_accounts
                set balance = ?, updated_at = ?
                where user_id = ? and balance = ?
                """,
                (next_balance, created_at, user_id, current),
            )
            if cursor.rowcount != 1:
                conn.rollback()
                raise CreditError("credit update failed")
            conn.execute(
                """
                insert into credit_ledger (
                  id, user_id, delta, reason, source_type, source_id,
                  idempotency_key, balance_after, status, metadata, created_at
                ) values (?, ?, ?, ?, ?, ?, ?, ?, 'committed', ?, ?)
                """,
                (
                    str(uuid.uuid4()),
                    user_id,
                    delta,
                    reason,
                    source_type,
                    source_id,
                    idempotency_key,
                    next_balance,
                    metadata_json,
                    created_at,
                ),
            )
            conn.commit()
            return {
                "credited": delta > 0,
                "applied": True,
                "delta": delta,
                "credit_points": next_balance,
                "balance": next_balance,
                "idempotency_key": idempotency_key,
            }
    except CreditError:
        raise
    except sqlite3.IntegrityError as exc:
        try:
            with _conn() as conn:
                existing = _existing_event(conn, idempotency_key)
                if existing is not None and existing["user_id"] == user_id:
                    current_balance = _current_balance(conn, user_id)
                    return {
                        "credited": False,
                        "applied": False,
                        "delta": int(existing["delta"]),
                        "credit_points": current_balance,
                        "balance": current_balance,
                        "idempotency_key": idempotency_key,
                    }
        except sqlite3.Error:
            pass
        raise CreditError("credit event already exists") from exc
    except sqlite3.Error as exc:
        raise CreditError("credit service unavailable") from exc


def ensure_registration_grant(user_id: str) -> dict:
    """Apply the one-time starter grant for a registered user."""
    user_id = _validate_user_id(user_id)
    return _apply_delta(
        user_id,
        STARTER_CREDITS,
        reason="registration_grant",
        source_type="registration",
        source_id=user_id,
        idempotency_key=f"registration:{user_id}",
    )


def award_feedback_reward(user_id: str, feedback_id: str) -> dict:
    """Apply the fixed feedback reward once per server-generated feedback id."""
    user_id = _validate_user_id(user_id)
    feedback_id = _validate_text(feedback_id, "feedback_id", _MAX_SOURCE_ID_LEN)
    return _apply_delta(
        user_id,
        FEEDBACK_REWARD_CREDITS,
        reason="feedback_reward",
        source_type="feedback",
        source_id=feedback_id,
        idempotency_key=f"feedback:{feedback_id}",
    )


def debit(
    user_id: str,
    amount: int,
    *,
    idempotency_key: str,
    reason: str,
    metadata: dict[str, Any] | None = None,
) -> dict:
    """Apply an idempotent internal debit for future paid features."""
    user_id = _validate_user_id(user_id)
    amount = _validate_positive_amount(amount)
    idempotency_key = _validate_text(
        idempotency_key, "idempotency_key", _MAX_IDEMPOTENCY_KEY_LEN
    )
    reason = _validate_text(reason, "reason", _MAX_REASON_LEN)
    return _apply_delta(
        user_id,
        -amount,
        reason=reason,
        source_type="debit",
        source_id=idempotency_key,
        idempotency_key=idempotency_key,
        metadata=metadata,
    )


def balance(user_id: str) -> int | None:
    user_id = _validate_user_id(user_id)
    try:
        with _conn() as conn:
            row = conn.execute(
                "select balance from credit_accounts where user_id = ?", (user_id,)
            ).fetchone()
            return int(row["balance"]) if row else None
    except sqlite3.Error as exc:
        raise CreditError("credit service unavailable") from exc


def account_summary(user_id: str) -> dict:
    user_id = _validate_user_id(user_id)
    try:
        with _conn() as conn:
            row = conn.execute(
                """
                select user_id, balance, created_at, updated_at
                from credit_accounts
                where user_id = ?
                limit 1
                """,
                (user_id,),
            ).fetchone()
    except sqlite3.Error as exc:
        raise CreditError("credit service unavailable") from exc
    if row is None:
        return {"user_id": user_id, "credit_points": None}
    return {
        "user_id": row["user_id"],
        "credit_points": int(row["balance"]),
        "created_at": row["created_at"],
        "updated_at": row["updated_at"],
    }


def ledger_total(user_id: str) -> int:
    user_id = _validate_user_id(user_id)
    try:
        with _conn() as conn:
            row = conn.execute(
                "select coalesce(sum(delta), 0) as total from credit_ledger where user_id = ?",
                (user_id,),
            ).fetchone()
            return int(row["total"])
    except sqlite3.Error as exc:
        raise CreditError("credit service unavailable") from exc


def delete_user_credits(user_id: str) -> int:
    """Hard-delete one user's MVP credit state and return deleted ledger rows."""
    user_id = _validate_user_id(user_id)
    try:
        with _conn() as conn:
            conn.execute("begin immediate")
            ledger = conn.execute(
                "delete from credit_ledger where user_id = ?", (user_id,)
            )
            conn.execute("delete from credit_accounts where user_id = ?", (user_id,))
            conn.commit()
            return int(ledger.rowcount)
    except sqlite3.Error as exc:
        raise CreditError("credit service unavailable") from exc
