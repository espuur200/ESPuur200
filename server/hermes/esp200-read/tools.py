"""Read-only tools for Hermes's API server (the ESPuur200's AI Editor, step 14).

The device's conversations reach Hermes through the Hub, on the API server
platform, which is given read-only toolsets only. These tools are how it
still finds the owner's own material there: the LLM Wiki, Hermes's memory
folder (daily logs, brain dumps, filed captures), the Hub's captures and
the meetings in the meeting service. Nothing here writes, runs code or
sends anything but a search to that service.

Python standard library only, so the functions can be tested without
Hermes (test_esp200_read.py). Where things are comes from the environment:

    ESP200_READ_WIKI           the wiki folder (default ~/.openclaw/workspace/wiki)
    ESP200_READ_MEMORY         the memory folder (default ~/.openclaw/workspace/memory)
    ESP200_READ_CAPTURES       the Hub's captures (default ~/.local/share/esp200-hub/captures)
    ESP200_READ_MYVAULT_URL    the meeting service's search endpoint (.../api/search/); unset: none
    ESP200_READ_MYVAULT_KEY_FILE   the key's file (default ~/.hermes/secrets/myvault_api_key)
"""
from __future__ import annotations

import datetime
import json
import os
import re
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path
from typing import Any

MAX_FILE = 2 * 1024 * 1024    # files larger than this are not searched
SNIPPETS = 3                  # matching lines shown per file
SNIPPET_CHARS = 200
READ_DEFAULT, READ_MAX = 12000, 40000
TEXT_SUFFIXES = {".md", ".txt", ".json"}


def areas(env=os.environ) -> dict[str, Path]:
    home = Path.home()
    return {
        "wiki": Path(env.get("ESP200_READ_WIKI") or home / ".openclaw/workspace/wiki"),
        "memory": Path(env.get("ESP200_READ_MEMORY") or home / ".openclaw/workspace/memory"),
        "captures": Path(env.get("ESP200_READ_CAPTURES")
                         or home / ".local/share/esp200-hub/captures"),
    }


def _error(msg: str) -> str:
    return json.dumps({"error": msg}, ensure_ascii=False)


def _capture_text(path: Path) -> tuple[str, dict]:
    """A Hub capture's text (with its transcript, if any) and its details."""
    try:
        cap = json.loads(path.read_text("utf-8"))
    except (OSError, ValueError):
        return "", {}
    if not isinstance(cap, dict) or "kind" not in cap:
        return "", {}
    text = cap.get("text") or ""
    tr = path.with_name(path.name[:-len(".json")] + ".transcript.json")
    if tr.is_file():
        try:
            text = (text + "\n" if text else "") + (json.loads(tr.read_text("utf-8")).get("text") or "")
        except (OSError, ValueError):
            pass
    info = {k: cap.get(k) for k in ("kind", "captured_at", "app", "where") if cap.get(k)}
    return text, info


def _files(area: str, root: Path):
    """(path, text, details) of each searchable file under root."""
    if not root.is_dir():
        return
    for dirpath, dirnames, filenames in os.walk(root):
        dirnames[:] = [d for d in dirnames if not d.startswith(".")]
        for name in filenames:
            if name.startswith("."):
                continue
            p = Path(dirpath) / name
            try:
                if p.stat().st_size > MAX_FILE:
                    continue
            except OSError:
                continue
            if area == "captures":
                if not name.endswith(".json") or name.count(".") != 1:
                    continue  # ID.json only, not its meta or transcript
                text, info = _capture_text(p)
                if text:
                    yield p, text, info
            elif p.suffix in (".md", ".txt"):
                try:
                    yield p, p.read_text("utf-8", "replace"), {}
                except OSError:
                    continue


def _date(p: Path, info: dict) -> str:
    if info.get("captured_at"):
        return str(info["captured_at"])[:10]
    m = re.match(r"(\d{4}-\d{2}-\d{2})", p.name)
    if m:
        return m.group(1)
    try:
        return datetime.date.fromtimestamp(p.stat().st_mtime).isoformat()
    except OSError:
        return ""


def notes_search(args: dict[str, Any], env=os.environ) -> str:
    query = str(args.get("query") or "").strip()
    if not query:
        return _error("query is empty")
    terms = [t.casefold() for t in query.split()]
    want = args.get("area") or "all"
    roots = areas(env)
    if want != "all" and want not in roots:
        return _error(f"area must be all, {', '.join(roots)}")
    try:
        limit = max(1, min(50, int(args.get("limit") or 10)))
    except (TypeError, ValueError):
        limit = 10
    found = []
    for area, root in roots.items():
        if want not in ("all", area):
            continue
        for p, text, info in _files(area, root):
            folded = text.casefold()
            if not all(t in folded for t in terms):
                continue
            lines = []
            for line in text.splitlines():
                if any(t in line.casefold() for t in terms):
                    lines.append(line.strip()[:SNIPPET_CHARS])
                    if len(lines) == SNIPPETS:
                        break
            found.append({"area": area, "path": p.relative_to(root).as_posix(),
                          "date": _date(p, info), **info, "lines": lines})
    found.sort(key=lambda f: f["date"], reverse=True)  # what was said lately first
    return json.dumps({"query": query, "count": len(found), "results": found[:limit]},
                      ensure_ascii=False)


def notes_read(args: dict[str, Any], env=os.environ) -> str:
    area = args.get("area")
    roots = areas(env)
    if area not in roots:
        return _error(f"area must be one of {', '.join(roots)}")
    root = roots[area].resolve()
    rel = str(args.get("path") or "")
    p = (root / rel).resolve()
    if not rel or not p.is_relative_to(root) or any(part.startswith(".") for part in Path(rel).parts):
        return _error("not a path in that area")
    if p.suffix not in TEXT_SUFFIXES or not p.is_file():
        return _error("no such note")
    if area == "captures":
        if p.name.count(".") != 1:
            return _error("no such capture")
        text, info = _capture_text(p)
    else:
        try:
            text, info = p.read_text("utf-8", "replace"), {}
        except OSError:
            return _error("could not read it")
    try:
        start = max(0, int(args.get("start_line") or 0))
        cap = max(1000, min(READ_MAX, int(args.get("max_chars") or READ_DEFAULT)))
    except (TypeError, ValueError):
        start, cap = 0, READ_DEFAULT
    lines = text.splitlines(keepends=True)
    out, n, end = [], 0, start
    for line in lines[start:]:
        if n + len(line) > cap and out:
            break
        out.append(line)
        n += len(line)
        end += 1
    res = {"area": area, "path": p.relative_to(root).as_posix(), **info,
           "start_line": start, "text": "".join(out)}
    if end < len(lines):
        res["next_line"] = end
    return json.dumps(res, ensure_ascii=False)


MYVAULT_PARAMS = ("vector_query", "participant_name", "title", "keywords", "date_from",
                  "date_to", "language")


def myvault_search(args: dict[str, Any], env=os.environ, timeout=30) -> str:
    url = env.get("ESP200_READ_MYVAULT_URL")
    if not url:
        return _error("the meeting service is not set up for this tool")
    key_file = Path(env.get("ESP200_READ_MYVAULT_KEY_FILE")
                    or Path.home() / ".hermes/secrets/myvault_api_key")
    try:
        key = key_file.read_text("utf-8").strip()
    except OSError:
        return _error("the meeting service's key is missing")
    params = {k: str(args[k]) for k in MYVAULT_PARAMS if args.get(k)}
    if not params:
        return _error("give vector_query or another search field")
    try:
        limit = max(1, min(20, int(args.get("limit") or 5)))
        tchars = max(0, min(20000, int(args.get("transcript_chars") or 1500)))
    except (TypeError, ValueError):
        limit, tchars = 5, 1500
    params["limit"] = str(limit)
    req = urllib.request.Request(url + ("&" if "?" in url else "?") + urllib.parse.urlencode(params),
                                 headers={"X-API-Key": key, "Accept": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            data = json.loads(r.read().decode("utf-8"))
    except urllib.error.HTTPError as e:
        return _error(f"the meeting service answered {e.code}")
    except (OSError, ValueError) as e:
        return _error(f"the meeting service could not be reached: {type(e).__name__}")
    results = []
    for m in data.get("results") or []:
        t = m.get("transcription_text") or ""
        item = {
            "id": m.get("id"), "title": m.get("title"),
            "recorded": m.get("recording_start_datetime"),
            "participants": [p.get("name") for p in m.get("participants") or [] if p.get("name")],
            "tags": [t_.get("name") for t_ in m.get("tags") or [] if t_.get("name")],
            "extracted": [{"type": c.get("content_type"), "text": c.get("content_text")}
                          for c in m.get("extracted_contents") or []],
            "transcript": t[:tchars],
        }
        if len(t) > tchars:
            item["transcript_cut"] = f"{tchars} of {len(t)} characters"
        if m.get("similarity_score") is not None:
            item["similarity"] = m["similarity_score"]
        results.append(item)
    return json.dumps({"count": len(results), "results": results}, ensure_ascii=False)


def _schema(name, description, properties, required=None):
    params = {"type": "object", "properties": properties, "additionalProperties": False}
    if required:
        params["required"] = required
    return {"name": name, "description": description, "parameters": params}


AREA_DOC = ("wiki: the LLM Wiki's pages; memory: Hermes's memory folder (daily logs with "
            "filed ESPuur200 captures, brain dumps); captures: the ESPuur200 Hub's raw captures, "
            "texts and transcribed voice memos")

NOTES_SEARCH_SCHEMA = _schema(
    "notes_search",
    "Search the owner's own notes, read-only: " + AREA_DOC + ". Every word of the query "
    "must appear in a file (any letter case); results come newest first with a few "
    "matching lines. Use notes_read to read one.",
    {"query": {"type": "string", "description": "Words to find (Japanese works too)"},
     "area": {"type": "string", "enum": ["all", "wiki", "memory", "captures"],
              "description": "Where to search (default all)"},
     "limit": {"type": "integer", "minimum": 1, "maximum": 50,
               "description": "Most files to return (default 10)"}},
    ["query"])

NOTES_READ_SCHEMA = _schema(
    "notes_read",
    "Read one of the owner's notes found by notes_search, read-only. Long notes come in "
    "parts: pass next_line back as start_line for the rest.",
    {"area": {"type": "string", "enum": ["wiki", "memory", "captures"]},
     "path": {"type": "string", "description": "The path notes_search gave"},
     "start_line": {"type": "integer", "minimum": 0},
     "max_chars": {"type": "integer", "minimum": 1000, "maximum": READ_MAX}},
    ["area", "path"])

MYVAULT_SEARCH_SCHEMA = _schema(
    "myvault_search",
    "Search the owner's recorded meetings in the meeting service, read-only: titles, participants, "
    "summaries, decisions, action items, quotes and the transcript's start. vector_query "
    "is a semantic search; the others filter.",
    {"vector_query": {"type": "string"}, "participant_name": {"type": "string"},
     "title": {"type": "string"}, "keywords": {"type": "string",
                                               "description": "Comma-separated"},
     "date_from": {"type": "string", "description": "YYYY-MM-DD"},
     "date_to": {"type": "string", "description": "YYYY-MM-DD"},
     "language": {"type": "string", "enum": ["en", "ja"]},
     "limit": {"type": "integer", "minimum": 1, "maximum": 20},
     "transcript_chars": {"type": "integer", "minimum": 0, "maximum": 20000,
                          "description": "Characters of each transcript (default 1500)"}})
