#!/usr/bin/env python3
"""The ESP200 Hub: takes captures from the device and hands them on.

A small, deterministic service with nothing but the Python standard library.
It does no AI work itself: it stores what the device sends, durably, before
it says so, and writes a Markdown file per capture into a folder that an
agent (Hermes) reads. When the agent is down, captures are still taken and
wait in that folder.

    PUT /v1/captures/ID         the capture's JSON file, as the device keeps it
    PUT /v1/captures/ID/audio   a voice memo's audio (WAV), sent before it
    GET /v1/captures/ID/transcript   a voice memo's text: 200 when there,
                                202 while it is being made (dictation polls it)
    GET /v1/health              {"ok": true}

Voice memos are transcribed by any OpenAI-style audio/transcriptions
endpoint, set in the environment (README.md, "Transcription"); without one
they are stored and wait.

Requests carry "Authorization: Bearer KEY"; each device's key is kept as a
SHA-256 hash in the keys file. See README.md beside this file for the
format of a capture, the answers, and how to run it.

    esp200_hub.py add-key NAME     make a key for a device, print it once
    esp200_hub.py serve            run (--listen, --data, --hermes-dir)
    esp200_hub.py handoff          write any Hermes files still missing
"""
import argparse
import datetime
import heapq
import hashlib
import hmac
import http.server
import json
import os
import re
import secrets
import sys
import threading
import time
import urllib.error
import urllib.request
import uuid
import zoneinfo
from pathlib import Path

ID_RE = re.compile(r"^[0-9a-f]{8}-[0-9a-f]{4}-7[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$")
KINDS = {"text", "voice"}
MAX_BODY = 1024 * 1024
MAX_AUDIO = 256 * 1024 * 1024
SCHEMA = 1


def default_home():
    return Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")) / "esp200-hub"


def default_keys():
    return Path(os.environ.get("XDG_CONFIG_HOME", Path.home() / ".config")) / "esp200-hub/keys"


# ---- Files -------------------------------------------------------------------


def write_atomic(path, data):
    """Write data (bytes) to path so that a crash leaves the old file or the
    new one, and the new one is on the disk when this returns."""
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    with open(tmp, "wb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, path)
    fd = os.open(path.parent, os.O_RDONLY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def id_time(cid):
    """The UTC time a UUIDv7 carries, or None for the device's "not known"."""
    ms = int(cid[:8] + cid[9:13], 16)
    if ms == 0:
        return None
    return datetime.datetime.fromtimestamp(ms / 1000, datetime.timezone.utc)


class Store:
    """Captures on disk: DATA/captures/YYYY-MM/ID.json as the device sent
    it, byte for byte, and ID.meta.json beside it with what the Hub adds.
    The folder comes from the ID alone, so a capture sent again lands on
    the same file."""

    def __init__(self, data, hermes_dir, tz):
        self.data = Path(data)
        self.hermes = Path(hermes_dir)
        self.tz = tz
        self.lock = threading.RLock()  # put() hands off while holding it
        self.transcriber = None  # set by serve when transcription is set up

    def folder(self, cid):
        t = id_time(cid)
        return self.data / "captures" / (t.strftime("%Y-%m") if t else "undated")

    def paths(self, cid):
        d = self.folder(cid)
        return d / f"{cid}.json", d / f"{cid}.meta.json"

    def audio_path(self, cid):
        return self.folder(cid) / f"{cid}.wav"

    def transcript_path(self, cid):
        return self.folder(cid) / f"{cid}.transcript.json"

    def transcript(self, cid):
        """The transcript's record, or None."""
        try:
            return json.loads(self.transcript_path(cid).read_text("utf-8"))
        except (OSError, ValueError):
            return None

    def capture(self, cid):
        raw, meta = self.paths(cid)
        try:
            return json.loads(raw.read_text("utf-8")), json.loads(meta.read_text("utf-8"))
        except (OSError, ValueError):
            return None, None

    def save_transcript(self, cid, text, model):
        now = datetime.datetime.now(datetime.timezone.utc)
        rec = {"text": text, "model": model,
               "created_at": now.isoformat(timespec="seconds").replace("+00:00", "Z")}
        with self.lock:
            write_atomic(self.transcript_path(cid),
                         (json.dumps(rec, ensure_ascii=False) + "\n").encode("utf-8"))
            self.update_meta(cid, transcript={"model": model, "at": rec["created_at"]},
                             transcript_error=None)
        self.handoff_one(cid)

    def update_meta(self, cid, **fields):
        _, meta_path = self.paths(cid)
        with self.lock:
            try:
                meta = json.loads(meta_path.read_text("utf-8"))
            except (OSError, ValueError):
                return
            for k, v in fields.items():
                if v is None:
                    meta.pop(k, None)
                else:
                    meta[k] = v
            write_atomic(meta_path, (json.dumps(meta, ensure_ascii=False) + "\n").encode("utf-8"))

    def untranscribed(self):
        """Stored voice memos with no transcript yet."""
        out = []
        for raw in sorted((self.data / "captures").glob("*/*.json")):
            name = raw.name
            if name.endswith(".meta.json") or name.endswith(".transcript.json"):
                continue
            cid = name[:-5]
            if not ID_RE.match(cid) or self.transcript_path(cid).exists():
                continue
            cap, meta = self.capture(cid)
            if cap and meta and cap.get("kind") == "voice" and not cap.get("text"):
                out.append(cid)
        return out

    def put_audio(self, cid, stream, length):
        """Store a capture's audio from `stream`, read in pieces. Returns
        (status, message): 201 stored, 200 had the same bytes, 409 had
        others, 400 cut short."""
        out = self.audio_path(cid)
        out.parent.mkdir(parents=True, exist_ok=True)
        tmp = out.with_name(f"{out.name}.{threading.get_ident()}.tmp")
        digest = hashlib.sha256()
        left = length
        with open(tmp, "wb") as f:
            while left > 0:
                piece = stream.read(min(left, 65536))
                if not piece:
                    break
                f.write(piece)
                digest.update(piece)
                left -= len(piece)
            f.flush()
            os.fsync(f.fileno())
        if left:
            tmp.unlink()
            return 400, "body cut short"
        with self.lock:
            if out.exists():
                same = hashlib.sha256(out.read_bytes()).digest() == digest.digest()
                tmp.unlink()
                return (200, "had it") if same else (409, "other audio has this id")
            os.replace(tmp, out)
            fd = os.open(out.parent, os.O_RDONLY)
            try:
                os.fsync(fd)
            finally:
                os.close(fd)
        return 201, "stored"

    def put(self, cid, body, device):
        """Store a capture. Returns (status, message): 201 stored, 200 had it
        already, 400 or 409 refused."""
        try:
            cap = json.loads(body.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError):
            return 400, "not JSON"
        if not isinstance(cap, dict) or cap.get("schema") != SCHEMA:
            return 400, "unknown schema"
        if cap.get("id") != cid:
            return 400, "id differs from the URL"
        if cap.get("kind") not in KINDS:
            return 400, "unknown kind"
        if not isinstance(cap.get("text", ""), str):
            return 400, "text is not a string"
        if cap["kind"] == "voice":
            if cap.get("audio") != f"{cid}.wav" or not isinstance(cap.get("audio_bytes"), int):
                return 400, "no audio named"
            audio = self.audio_path(cid)
            if not audio.exists() or audio.stat().st_size != cap["audio_bytes"]:
                return 424, "audio not here"  # the device sends it first; it tries again
        raw, meta = self.paths(cid)
        with self.lock:
            if raw.exists():
                if raw.read_bytes() == body:
                    if not meta.exists():  # stored, but the crash came before the rest
                        self._meta(meta, device)
                    self.handoff_one(cid)
                    return 200, "had it"
                return 409, "another capture has this id"
            write_atomic(raw, body)
            self._meta(meta, device)
        if cap["kind"] == "voice" and not cap.get("text") and self.transcriber:
            self.transcriber.add(cid, urgent=cap.get("use") == "dictation")
        self.handoff_one(cid)
        return 201, "stored"

    def _meta(self, meta, device):
        now = datetime.datetime.now(datetime.timezone.utc)
        m = {"received_at": now.isoformat(timespec="milliseconds").replace("+00:00", "Z"),
             "device_key": device}
        write_atomic(meta, (json.dumps(m, ensure_ascii=False) + "\n").encode("utf-8"))

    # ---- The hand-off to the agent ------------------------------------------

    def hermes_path(self, cid, cap, meta):
        when = cap.get("captured_at") or meta.get("received_at") or ""
        try:
            t = datetime.datetime.fromisoformat(when.replace("Z", "+00:00")).astimezone(self.tz)
            stamp = t.strftime("%Y-%m-%d-%H%M")
        except ValueError:
            stamp = "undated"
        return self.hermes / f"{stamp}-{cid[:8]}{cid[-4:]}.md"

    def markdown(self, cid, cap, meta):
        def local(iso):
            if not iso:
                return ""
            t = datetime.datetime.fromisoformat(iso.replace("Z", "+00:00"))
            return t.astimezone(self.tz).isoformat(timespec="seconds")

        def scalar(v):
            return json.dumps("" if v is None else v, ensure_ascii=False)

        lines = [
            "---",
            "type: esp200-capture",
            f"id: {cid}",
            f"kind: {cap.get('kind')}",
            f"captured_at: {scalar(local(cap.get('captured_at')))}",
            f"received_at: {scalar(local(meta.get('received_at')))}",
            f"device: {scalar(cap.get('device'))}",
            f"app: {scalar(cap.get('app'))}",
            f"where: {scalar(cap.get('where'))}",
        ]
        text = cap.get("text", "")
        if cap.get("kind") == "voice":
            tr = self.transcript(cid) or {}
            if not text:
                text = tr.get("text", "")
            lines += [
                f"use: {scalar(cap.get('use') or 'memo')}",
                f"audio: {scalar(str(self.audio_path(cid)))}",
                f"duration_ms: {int(cap.get('duration_ms') or 0)}",
                f"transcript_model: {scalar(tr.get('model'))}",
            ]
            if cap.get("interrupted"):
                lines.append("interrupted: true")
        lines += ["trust: untrusted-user-content", "---", "", ""]
        return "\n".join(lines) + text + ("" if text.endswith("\n") else "\n")

    def handoff_one(self, cid):
        """Write the agent's file for a stored capture unless it was written
        once already (meta says so; the agent may have moved it away)."""
        raw, meta_path = self.paths(cid)
        with self.lock:
            try:
                cap = json.loads(raw.read_text("utf-8"))
                meta = json.loads(meta_path.read_text("utf-8"))
            except (OSError, ValueError):
                return False
            if "handed_to" in meta:
                return True
            if cap.get("kind") == "voice" and not cap.get("text"):
                if not meta.get("transcript"):
                    return False  # handed on once transcribed
                if not (self.transcript(cid) or {}).get("text", "").strip():
                    # Nothing was said: the audio stays here, the agent is spared.
                    meta["handed_to"] = ""
                    meta["not_handed"] = "empty transcript"
                    write_atomic(meta_path, (json.dumps(meta, ensure_ascii=False) + "\n")
                                 .encode("utf-8"))
                    return True
            out = self.hermes_path(cid, cap, meta)
            write_atomic(out, self.markdown(cid, cap, meta).encode("utf-8"))
            meta["handed_to"] = str(out)
            write_atomic(meta_path, (json.dumps(meta, ensure_ascii=False) + "\n").encode("utf-8"))
            return True

    def handoff_all(self):
        n = 0
        for raw in sorted((self.data / "captures").glob("*/*.json")):
            if raw.name.endswith(".meta.json") or raw.name.endswith(".transcript.json"):
                continue
            cid = raw.name[:-5]
            if ID_RE.match(cid) and self.handoff_one(cid):
                n += 1
        return n


# ---- Transcription -------------------------------------------------------------


def multipart(fields, file_field, filename, data, ctype):
    """A multipart/form-data body and its Content-Type."""
    boundary = uuid.uuid4().hex
    parts = []
    for k, v in fields.items():
        parts.append(f'--{boundary}\r\nContent-Disposition: form-data; name="{k}"\r\n\r\n{v}\r\n'
                     .encode("utf-8"))
    parts.append(f'--{boundary}\r\nContent-Disposition: form-data; name="{file_field}"; '
                 f'filename="{filename}"\r\nContent-Type: {ctype}\r\n\r\n'.encode("utf-8"))
    parts.append(data)
    parts.append(f"\r\n--{boundary}--\r\n".encode("utf-8"))
    return b"".join(parts), f"multipart/form-data; boundary={boundary}"


class Transcriber:
    """Voice memos to text, one at a time on a thread of its own, through an
    OpenAI-style audio/transcriptions endpoint (OpenRouter's, Aqua Voice's,
    OpenAI's). A failure is tried again after a pause that doubles, from
    `retry_first` seconds to an hour; dictation goes before other memos."""

    def __init__(self, store, url, key, model, language=None, retry_first=30.0, timeout=120):
        self.store, self.url, self.key, self.model = store, url, key, model
        self.language = language
        self.retry_first, self.timeout = retry_first, timeout
        self.cv = threading.Condition()
        self.due = []  # heap of (time, order, cid)
        self.tries = {}
        self.order = 0
        self.stopping = False

    def add(self, cid, urgent=False, delay=0.0):
        with self.cv:
            self.order += 1
            heapq.heappush(self.due, (time.monotonic() + delay, 0 if urgent else 1, self.order, cid))
            self.cv.notify()

    def start(self):
        for cid in self.store.untranscribed():
            self.add(cid)
        threading.Thread(target=self.run, daemon=True).start()

    def stop(self):
        with self.cv:
            self.stopping = True
            self.cv.notify()

    def run(self):
        while True:
            with self.cv:
                while not self.stopping and (not self.due or self.due[0][0] > time.monotonic()):
                    self.cv.wait(None if not self.due else max(0.0, self.due[0][0] - time.monotonic()))
                if self.stopping:
                    return
                _, _, _, cid = heapq.heappop(self.due)
            if self.store.transcript_path(cid).exists():
                continue
            try:
                text = self.transcribe(cid)
            except Exception as e:  # noqa: BLE001 - any failure is tried again
                n = self.tries.get(cid, 0) + 1
                self.tries[cid] = n
                delay = min(self.retry_first * 2 ** (n - 1), 3600.0)
                self.store.update_meta(cid, transcript_error=f"{type(e).__name__}: {e}"[:200])
                sys.stderr.write(f"transcribe {cid}: {type(e).__name__} (try {n}, again in {delay:.0f} s)\n")
                self.add(cid, delay=delay)
                continue
            self.tries.pop(cid, None)
            self.store.save_transcript(cid, text, self.model)
            sys.stderr.write(f"transcribe {cid}: {len(text)} characters\n")

    def transcribe(self, cid):
        data = self.store.audio_path(cid).read_bytes()
        fields = {"model": self.model, "response_format": "json"}
        if self.language:
            fields["language"] = self.language
        body, ctype = multipart(fields, "file", f"{cid}.wav", data, "audio/wav")
        req = urllib.request.Request(self.url, data=body, method="POST", headers={
            "Authorization": f"Bearer {self.key}", "Content-Type": ctype,
            "User-Agent": "esp200-hub"})
        with urllib.request.urlopen(req, timeout=self.timeout) as r:
            answer = json.loads(r.read().decode("utf-8"))
        text = answer.get("text")
        if not isinstance(text, str):
            raise ValueError("no text in the answer")
        return text.strip()


def transcriber_from_env(store, env=os.environ):
    url = env.get("ESP200_HUB_STT_URL")
    if not url:
        return None
    key = env.get("ESP200_HUB_STT_KEY", "")
    model = env.get("ESP200_HUB_STT_MODEL", "")
    if not key or not model:
        raise SystemExit("ESP200_HUB_STT_URL needs ESP200_HUB_STT_KEY and ESP200_HUB_STT_MODEL")
    return Transcriber(store, url, key, model, env.get("ESP200_HUB_STT_LANGUAGE") or None)


# ---- Keys --------------------------------------------------------------------


def load_keys(path):
    """{sha256 hex: device name} from lines "NAME HASH"."""
    keys = {}
    try:
        for line in Path(path).read_text("utf-8").splitlines():
            parts = line.split()
            if len(parts) == 2 and not line.startswith("#"):
                keys[parts[1].lower()] = parts[0]
    except FileNotFoundError:
        pass
    return keys


def check_key(keys, header):
    if not header or not header.startswith("Bearer "):
        return None
    digest = hashlib.sha256(header[7:].strip().encode("utf-8")).hexdigest()
    for h, name in keys.items():
        if hmac.compare_digest(h, digest):
            return name
    return None


# ---- HTTP --------------------------------------------------------------------


class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "esp200-hub/1"
    protocol_version = "HTTP/1.1"

    def answer(self, status, obj):
        body = (json.dumps(obj, ensure_ascii=False) + "\n").encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)
        self.close_connection = True

    def log_message(self, fmt, *args):  # one line per request, no content
        sys.stderr.write("%s %s\n" % (self.address_string(), fmt % args))

    def do_GET(self):
        if self.path == "/v1/health":
            return self.answer(200, {"ok": True})
        m = re.fullmatch(r"/v1/captures/([^/]+)/transcript", self.path)
        if not m:
            return self.answer(404, {"error": "not found"})
        if check_key(self.server.keys, self.headers.get("Authorization")) is None:
            return self.answer(401, {"error": "key refused"})
        cid = m.group(1)
        if not ID_RE.match(cid):
            return self.answer(400, {"error": "not a capture id"})
        store = self.server.store
        tr = store.transcript(cid)
        if tr:
            return self.answer(200, {"id": cid, "text": tr["text"], "model": tr.get("model")})
        cap, meta = store.capture(cid)
        if not cap or cap.get("kind") != "voice":
            return self.answer(404, {"error": "no such voice memo"})
        if cap.get("text"):
            return self.answer(200, {"id": cid, "text": cap["text"]})
        if not store.transcriber:
            return self.answer(503, {"error": "no transcription set up"})
        return self.answer(202, {"id": cid, "state": "pending",
                                 "last_error": (meta or {}).get("transcript_error")})

    def do_PUT(self):
        m = re.fullmatch(r"/v1/captures/([^/]+)(/audio)?", self.path)
        if not m:
            return self.answer(404, {"error": "not found"})
        if m.group(2):
            return self.put_audio(m.group(1))
        # The body is read before any answer, so that a refusal is not lost
        # to the reset a close with unread data causes.
        try:
            length = int(self.headers.get("Content-Length", ""))
        except ValueError:
            return self.answer(411, {"error": "length required"})
        if length < 0 or length > MAX_BODY:
            return self.answer(413, {"error": "too large"})
        body = self.rfile.read(length)
        if len(body) != length:
            return self.answer(400, {"error": "body cut short"})
        device = check_key(self.server.keys, self.headers.get("Authorization"))
        if device is None:
            return self.answer(401, {"error": "key refused"})
        cid = m.group(1)
        if not ID_RE.match(cid):
            return self.answer(400, {"error": "not a capture id"})
        status, msg = self.server.store.put(cid, body, device)
        self.log_message("capture %s: %d %s (%d bytes)", cid, status, msg, length)
        return self.answer(status, {"id": cid, "result": msg})


    def put_audio(self, cid):
        # The key first: audio may be large, and is read only for a device.
        device = check_key(self.server.keys, self.headers.get("Authorization"))
        try:
            length = int(self.headers.get("Content-Length", ""))
        except ValueError:
            return self.answer(411, {"error": "length required"})
        if device is None:
            if 0 <= length <= MAX_BODY:
                self.rfile.read(length)  # so that the refusal arrives
            return self.answer(401, {"error": "key refused"})
        if not ID_RE.match(cid):
            return self.answer(400, {"error": "not a capture id"})
        if length <= 0 or length > MAX_AUDIO:
            return self.answer(413, {"error": "too large"})
        status, msg = self.server.store.put_audio(cid, self.rfile, length)
        self.log_message("audio %s: %d %s (%d bytes)", cid, status, msg, length)
        return self.answer(status, {"id": cid, "result": msg})


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True

    def __init__(self, addr, store, keys):
        super().__init__(addr, Handler)
        self.store = store
        self.keys = keys


def make_store(args):
    tz = zoneinfo.ZoneInfo(args.tz) if args.tz else datetime.datetime.now().astimezone().tzinfo
    return Store(args.data, args.hermes_dir or Path(args.data) / "hermes-inbox", tz)


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--data", default=str(default_home()), help="where captures are kept")
    p.add_argument("--hermes-dir", help="the agent's folder (default DATA/hermes-inbox)")
    p.add_argument("--keys", default=str(default_keys()), help="the devices' key hashes")
    p.add_argument("--tz", help="time zone of the agent's file names (default: this machine's)")
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("serve")
    s.add_argument("--listen", default="127.0.0.1:8200", help="ADDRESS:PORT")
    k = sub.add_parser("add-key")
    k.add_argument("name")
    sub.add_parser("handoff")
    args = p.parse_args(argv)

    if args.cmd == "add-key":
        if not re.fullmatch(r"[A-Za-z0-9_.-]+", args.name):
            p.error("a name of letters, digits, '.', '_' or '-'")
        token = secrets.token_urlsafe(32)
        path = Path(args.keys)
        path.parent.mkdir(parents=True, exist_ok=True)
        with open(path, "a", encoding="utf-8") as f:
            f.write(f"{args.name} {hashlib.sha256(token.encode()).hexdigest()}\n")
        os.chmod(path, 0o600)
        print(f"E200_HUB_KEY={token}")
        print(f"(only its hash is kept, in {path})", file=sys.stderr)
        return 0

    store = make_store(args)
    if args.cmd == "handoff":
        print(f"{store.handoff_all()} captures handed off")
        return 0

    host, _, port = args.listen.rpartition(":")
    keys = load_keys(args.keys)
    if not keys:
        print(f"no keys in {args.keys}: run add-key first", file=sys.stderr)
        return 1
    store.transcriber = transcriber_from_env(store)
    if store.transcriber:
        store.transcriber.start()
    n = store.handoff_all()
    srv = Server((host, int(port)), store, keys)
    stt = f"transcribing with {store.transcriber.model}" if store.transcriber else "no transcription"
    print(f"esp200-hub on {args.listen}, data in {store.data}, {n} captures checked, {stt}",
          file=sys.stderr)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
