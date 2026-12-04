"""Per-user core-feature usage counters backed by SQLite."""

from __future__ import annotations

import os
import sqlite3
import threading
import time
from pathlib import Path

__all__ = [
    "UsageError",
    "record_scan",
    "record_report",
    "usage_for",
    "top_users",
    "count_active_users",
    "delete_user_usage",
]


class UsageError(ValueError):
    """Raised for invalid usage calls or unavailable storage."""


_INIT_LOCK = threading.Lock()
_INITIALIZED_PATHS: set[Path] = set()


def _usage_db_path() -> Path:
    path = os.environ.get("POLYFUSION_USAGE_DB", "").strip()
    return Path(path).expanduser() if path else Path.home() / ".polyfusion" / "usage.sqlite3"


def _conn() -> sqlite3.Connection:
    path = _usage_db_path()
    path.parent.mkdir(parents=True, exist_ok=True)
    with _INIT_LOCK:
        if path not in _INITIALIZED_PATHS:
            conn = sqlite3.connect(path, timeout=10.0)
            try:
                conn.execute("pragma journal_mode=WAL")
                conn.execute(
                    """
                    create table if not exists usage (
                      user_id text primary key,
                      scan_count integer not null default 0,
                      report_count integer not null default 0,
                      last_scan_at real,
                      last_report_at real,
                      first_seen_at real not null
                    )
                    """
                )
            finally:
                conn.close()
            _INITIALIZED_PATHS.add(path)
    conn = sqlite3.connect(path, timeout=10.0)
    conn.row_factory = sqlite3.Row
    return conn


def _validate_user_id(user_id: str | None) -> str:
    if not isinstance(user_id, str):
        raise UsageError("user_id is required")
    value = user_id.strip()
    if not value or value in {"__guest__", "__anon__"}:
        raise UsageError("user_id is invalid")
    return value


def _record(user_id: str, field: str, timestamp_field: str) -> dict:
    user_id = _validate_user_id(user_id)
    now = time.time()
    with _conn() as conn:
        conn.execute(
            f"""
            insert into usage (user_id, {field}, {timestamp_field}, first_seen_at)
            values (?, 1, ?, ?)
            on conflict(user_id) do update set
              {field} = usage.{field} + 1,
              {timestamp_field} = excluded.{timestamp_field}
            """,
            (user_id, now, now),
        )
        row = conn.execute("select * from usage where user_id = ?", (user_id,)).fetchone()
    return _row(row)


def _row(row: sqlite3.Row | None) -> dict | None:
    if row is None:
        return None
    result = dict(row)
    result["total"] = result["scan_count"] + result["report_count"]
    return result


def record_scan(user_id: str) -> dict:
    return _record(user_id, "scan_count", "last_scan_at")


def record_report(user_id: str) -> dict:
    return _record(user_id, "report_count", "last_report_at")


def usage_for(user_id: str) -> dict | None:
    user_id = _validate_user_id(user_id)
    with _conn() as conn:
        row = conn.execute("select * from usage where user_id = ?", (user_id,)).fetchone()
    return _row(row)


def top_users(limit: int = 20) -> list[dict]:
    if not isinstance(limit, int) or isinstance(limit, bool):
        raise UsageError("limit must be an integer")
    limit = max(1, min(limit, 100))
    with _conn() as conn:
        rows = conn.execute(
            """
            select user_id, scan_count, report_count, last_scan_at, last_report_at
            from usage
            order by scan_count + report_count desc, first_seen_at asc, user_id asc
            limit ?
            """,
            (limit,),
        ).fetchall()
    return [
        {
            **dict(row),
            "total": row["scan_count"] + row["report_count"],
        }
        for row in rows
    ]


def count_active_users() -> int:
    with _conn() as conn:
        return int(conn.execute("select count(*) from usage where scan_count + report_count > 0").fetchone()[0])


def delete_user_usage(user_id: str) -> int:
    """Delete one user's usage counters and return the number of rows removed."""
    user_id = _validate_user_id(user_id)
    with _conn() as conn:
        cursor = conn.execute("delete from usage where user_id = ?", (user_id,))
    return int(cursor.rowcount)
