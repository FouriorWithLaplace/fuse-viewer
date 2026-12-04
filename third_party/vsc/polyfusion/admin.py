"""Administrator-only local account and usage read APIs."""

from __future__ import annotations

import re
from datetime import datetime, timedelta, timezone
from typing import Any

from polyfusion import history as history_mod
from polyfusion import local_accounts
from polyfusion import usage as usage_mod

try:
    from polyfusion import credits as credits_mod
except Exception:  # optional internal feature
    credits_mod = None

__all__ = [
    "AdminError",
    "AdminPermissionError",
    "DEFAULT_LIMIT",
    "MAX_LIMIT",
    "TOP_AFFILIATIONS_N",
    "list_users",
    "stats",
    "usage_top",
    "user_detail",
]

MAX_LIMIT = 200
DEFAULT_LIMIT = 50
TOP_AFFILIATIONS_N = 10
_USER_ID_RE = re.compile(r"^[A-Za-z0-9_-]{1,160}$")


class AdminError(ValueError):
    """Raised for invalid administrator API input."""


class AdminPermissionError(PermissionError):
    """Raised when the live local role is not administrator."""


def _clamp_limit(limit: int | None) -> int:
    if limit is None:
        return DEFAULT_LIMIT
    if isinstance(limit, bool):
        raise AdminError("limit must be an integer")
    return max(1, min(int(limit), MAX_LIMIT))


def _usage_limit(limit: int | str | None) -> int:
    """Validate the usage-ranking limit, clamping numeric values like the API has always done.

    Non-integer input (``"abc"``, booleans, ``None``-as-string) raises
    ``AdminError`` so the HTTP layer returns 400; numeric out-of-range values
    clamp to the supported window, preserving the pre-migration contract.
    """
    if isinstance(limit, bool):
        raise AdminError("limit must be an integer")
    try:
        value = int(limit)
    except (TypeError, ValueError) as exc:
        raise AdminError("limit must be an integer") from exc
    return max(1, min(value, 100))


def _require_admin(conn, principal_id: str):
    try:
        return local_accounts.assert_admin(conn, principal_id)
    except local_accounts.AdminRequiredError as exc:
        raise AdminPermissionError("administrator role required") from exc


def _iso_timestamp(value: float | int | str | None) -> str | None:
    if value is None:
        return None
    try:
        return datetime.fromtimestamp(float(value), timezone.utc).isoformat().replace(
            "+00:00", "Z"
        )
    except (TypeError, ValueError, OverflowError):
        return None


def _user_row(row) -> dict[str, Any]:
    return {
        "id": str(row["user_id"]),
        "username": str(row["username"]),
        "email": str(row["email"]),
        "affiliation": row["affiliation"],
        "email_verified": bool(row["email_verified"]),
        "is_admin": bool(row["is_admin"]),
        "created_at": _iso_timestamp(row["created_at"]),
    }


def list_users(
    principal_id: str,
    *,
    limit: int | None = None,
    offset: int = 0,
    q: str | None = None,
    affiliation: str | None = None,
) -> tuple[int, list[dict]]:
    """Return an exact filtered count and stable local-account page."""
    limit = _clamp_limit(limit)
    try:
        offset = max(0, int(offset))
    except (TypeError, ValueError) as exc:
        raise AdminError("offset must be an integer") from exc
    try:
        with local_accounts.connection() as conn:
            _require_admin(conn, principal_id)
            total, rows = local_accounts.list_users(
                conn,
                limit=limit,
                offset=offset,
                q=q,
                affiliation=affiliation,
            )
            return total, [_user_row(row) for row in rows]
    except AdminPermissionError:
        raise
    except local_accounts.LocalAccountError as exc:
        raise AdminError("local account directory unavailable") from exc
    except ValueError as exc:
        raise AdminError(str(exc)) from exc


def usage_top(principal_id: str, limit: int | str = 20) -> dict[str, Any]:
    """Join local usage rankings with local usernames in one batched lookup."""
    limit = _usage_limit(limit)
    with local_accounts.connection() as conn:
        _require_admin(conn, principal_id)
        rows = usage_mod.top_users(limit)
        usernames = local_accounts.batch_usernames(
            conn, [str(row["user_id"]) for row in rows]
        )
    return {
        "limit": limit,
        "rows": [
            {
                "user_id": row["user_id"],
                "username": usernames.get(str(row["user_id"])),
                "scan_count": row["scan_count"],
                "report_count": row["report_count"],
                "total": row["total"],
            }
            for row in rows
        ],
    }


def user_detail(principal_id: str, user_id: str) -> dict[str, Any]:
    """Return one local profile with usage and optional credits."""
    user_id = str(user_id).strip()
    if not _USER_ID_RE.fullmatch(user_id):
        raise AdminError("user_id is invalid")
    with local_accounts.connection() as conn:
        _require_admin(conn, principal_id)
        row = local_accounts.row_by_id(conn, user_id)
    if row is None:
        raise LookupError("user not found")

    created_at = _iso_timestamp(row["created_at"])
    days_registered = max(
        0,
        (datetime.now(timezone.utc) - datetime.fromtimestamp(float(row["created_at"]), timezone.utc)).days,
    )
    credit_points = None
    if credits_mod is not None:
        try:
            credit_points = credits_mod.balance(user_id)
        except Exception:
            pass
    return {
        "profile": {
            "username": row["username"],
            "email": row["email"],
            "affiliation": row["affiliation"],
            "created_at": created_at,
        },
        "usage": usage_mod.usage_for(user_id),
        "credit_points": credit_points,
        "days_registered": days_registered,
    }


def stats(principal_id: str) -> dict[str, Any]:
    """Return exact local user counts and computation totals."""
    cutoff = (datetime.now(timezone.utc) - timedelta(days=7)).timestamp()
    with local_accounts.connection() as conn:
        _require_admin(conn, principal_id)
        total_users = local_accounts.count_users(conn)
        new_users_7d = local_accounts.count_new_users(conn, since=cutoff)
        top = local_accounts.top_affiliations(conn, limit=TOP_AFFILIATIONS_N)
    return {
        "total_users": total_users,
        "new_users_7d": new_users_7d,
        "total_computations": history_mod.count_history(),
        "top_affiliations": top,
    }
