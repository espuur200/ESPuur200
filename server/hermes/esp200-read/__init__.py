"""esp200-read: read-only tools for the ESPuur200's conversations (tools.py)."""
from __future__ import annotations

from typing import Any

from . import tools as t

TOOLSET = "esp200_read"


def _search(args: dict[str, Any], **_kw) -> str:
    return t.notes_search(args)


def _read(args: dict[str, Any], **_kw) -> str:
    return t.notes_read(args)


def _myvault(args: dict[str, Any], **_kw) -> str:
    return t.myvault_search(args)


def register(ctx) -> None:
    ctx.register_tool(name="notes_search", toolset=TOOLSET, schema=t.NOTES_SEARCH_SCHEMA,
                      handler=_search, emoji="🔎")
    ctx.register_tool(name="notes_read", toolset=TOOLSET, schema=t.NOTES_READ_SCHEMA,
                      handler=_read, emoji="📖")
    ctx.register_tool(name="myvault_search", toolset=TOOLSET, schema=t.MYVAULT_SEARCH_SCHEMA,
                      handler=_myvault, emoji="🎙️")
