"""Per-user in-site notifications, backed by local SQLite storage.

Notifications are created by trusted internal callers (the feedback worker,
after AI 校对 completes) and read by the authenticated user site-wide. The
store mirrors the ``credits``/``usage`` pattern: keyed by ``user_id``, WAL
mode, ``foreign_keys=ON``.
"""

from __future__ import annotations

import os
import sqlite3
import threading
import time
import uuid
from pathlib import Path
from typing import Any

__all__ = [
    "NotificationError",
    "create_notification",
    "list_notifications",
    "unread_count",
    "mark_read",
    "mark_all_read",
    "delete_notification",
]

_MAX_CATEGORY_LEN = 40
_MAX_TITLE_LEN = 160
_MAX_BODY_LEN = 1000
_DEFAULT_LIMIT = 50
_MAX_LIMIT = 200
_ALLOWED_ACTION_PATHS = {"", "/admin/"}
_SCHEMA_LOCK = threading.Lock()
_INITIALIZED_DATABASES: set[Path] = set()


class NotificationError(ValueError):
    """Raised for notification validation or storage failures."""


def _notifications_db_path() -> Path:
    path = os.environ.get("POLYFUSION_NOTIFICATIONS_DB", "").strip()
    if path:
        return Path(path).expanduser()
    return Path.home() / ".polyfusion" / "notifications.sqlite3"


def _initialize_schema(conn: sqlite3.Connection, db_path: Path) -> None:
    with _SCHEMA_LOCK:
        if db_path in _INITIALIZED_DATABASES:
            return
        conn.execute("pragma journal_mode=WAL")
        conn.execute(
            """
            create table if not exists notifications (
              id text primary key,
              user_id text not null,
              category text not null,
              title text not null,
              body text not null default '',
              action_path text not null default '',
              created_at real not null,
              read_at real
            )
            """
        )
        columns = {str(row["name"]) for row in conn.execute("pragma table_info(notifications)")}
        if "action_path" not in columns:
            conn.execute("alter table notifications add column action_path text not null default ''")
        conn.execute("create index if not exists idx_notifications_user on notifications(user_id, created_at desc)")
        _INITIALIZED_DATABASES.add(db_path)


def _conn() -> sqlite3.Connection:
    db_path = _notifications_db_path()
    db_path.parent.mkdir(parents=True, exist_ok=True)
    conn = sqlite3.connect(db_path, timeout=10.0, isolation_level=None)
    conn.row_factory = sqlite3.Row
    conn.execute("pragma foreign_keys=ON")
    _initialize_schema(conn, db_path)
    return conn


def _row(row: sqlite3.Row) -> dict[str, Any]:
    return {
        "id": row["id"],
        "category": row["category"],
        "title": row["title"],
        "body": row["body"],
        "action_path": row["action_path"],
        "created_at": row["created_at"],
        "read_at": row["read_at"],
        "read": row["read_at"] is not None,
    }


def create_notification(
    user_id: str,
    *,
    category: str,
    title: str,
    body: str = "",
    action_path: str = "",
) -> dict[str, Any]:
    """Insert one notification for ``user_id`` and return the new row."""
    user_id = (user_id or "").strip()
    if not user_id:
        raise NotificationError("user_id is required")
    category = (category or "").strip()[:_MAX_CATEGORY_LEN]
    title = (title or "").strip()
    if not title:
        raise NotificationError("title is required")
    title = title[:_MAX_TITLE_LEN]
    body = (body or "").strip()[:_MAX_BODY_LEN]
    action_path = (action_path or "").strip()
    if action_path not in _ALLOWED_ACTION_PATHS:
        raise NotificationError("unsupported notification action")
    notification_id = uuid.uuid4().hex
    created_at = time.time()
    conn = _conn()
    try:
        conn.execute(
            "insert into notifications(id, user_id, category, title, body, action_path, created_at, read_at) "
            "values (?, ?, ?, ?, ?, ?, ?, null)",
            (notification_id, user_id, category, title, body, action_path, created_at),
        )
    finally:
        conn.close()
    return {
        "id": notification_id,
        "category": category,
        "title": title,
        "body": body,
        "action_path": action_path,
        "created_at": created_at,
        "read_at": None,
        "read": False,
    }


def list_notifications(user_id: str, *, limit: int = _DEFAULT_LIMIT) -> list[dict[str, Any]]:
    user_id = (user_id or "").strip()
    if not user_id:
        return []
    limit = max(1, min(int(limit or _DEFAULT_LIMIT), _MAX_LIMIT))
    conn = _conn()
    rows = conn.execute(
        "select id, category, title, body, action_path, created_at, read_at from notifications "
        "where user_id = ? order by created_at desc limit ?",
        (user_id, limit),
    ).fetchall()
    conn.close()
    return [_row(r) for r in rows]


def unread_count(user_id: str) -> int:
    user_id = (user_id or "").strip()
    if not user_id:
        return 0
    conn = _conn()
    row = conn.execute(
        "select count(*) as n from notifications where user_id = ? and read_at is null",
        (user_id,),
    ).fetchone()
    conn.close()
    return int(row["n"]) if row else 0


def mark_read(user_id: str, notification_id: str) -> bool:
    user_id = (user_id or "").strip()
    if not user_id:
        return False
    conn = _conn()
    try:
        cur = conn.execute(
            "update notifications set read_at = ? where id = ? and user_id = ? and read_at is null",
            (time.time(), notification_id, user_id),
        )
        return cur.rowcount > 0
    finally:
        conn.close()


def mark_all_read(user_id: str) -> int:
    user_id = (user_id or "").strip()
    if not user_id:
        return 0
    conn = _conn()
    try:
        cur = conn.execute(
            "update notifications set read_at = ? where user_id = ? and read_at is null",
            (time.time(), user_id),
        )
        return cur.rowcount
    finally:
        conn.close()


def delete_notification(user_id: str, notification_id: str) -> bool:
    user_id = (user_id or "").strip()
    if not user_id:
        return False
    conn = _conn()
    try:
        cur = conn.execute(
            "delete from notifications where id = ? and user_id = ?",
            (notification_id, user_id),
        )
        return cur.rowcount > 0
    finally:
        conn.close()
