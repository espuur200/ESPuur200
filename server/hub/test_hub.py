"""Tests for the Hub: python3 -m unittest server/hub/test_hub.py (ctest runs
them as "hub")."""
import hashlib
import http.client
import json
import socket
import sys
import tempfile
import threading
import unittest
import zoneinfo
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import esp200_hub as hub  # noqa: E402

KEY = "device-key"
CID = "01a22a19-22db-7fff-bfff-ffffffffffff"  # 2026-11-30 01:37:00.123 UTC
UNDATED = "00000000-0000-7000-8000-000000000001"


def capture(cid=CID, text="hello\n世界", **over):
    c = {"schema": 1, "id": cid, "kind": "text", "captured_at": "2026-11-30T01:37:00.123Z",
         "tz": "JST-9", "uptime_ms": 1234, "device": "esp200", "app": "Notes",
         "where": "ideas.md:3", "text": text}
    c.update(over)
    return (json.dumps(c, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")


class HubTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        root = Path(self.dir.name)
        self.store = hub.Store(root / "data", root / "hermes", zoneinfo.ZoneInfo("Asia/Tokyo"))
        keys = {hashlib.sha256(KEY.encode()).hexdigest(): "esp200"}
        self.srv = hub.Server(("127.0.0.1", 0), self.store, keys)
        self.port = self.srv.server_address[1]
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

    def tearDown(self):
        self.srv.shutdown()
        self.srv.server_close()
        self.dir.cleanup()

    def put(self, cid, body, key=KEY, suffix="", ctype="application/json"):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        headers = {"Content-Type": ctype}
        if key is not None:
            headers["Authorization"] = f"Bearer {key}"
        c.request("PUT", f"/v1/captures/{cid}{suffix}", body=body, headers=headers)
        r = c.getresponse()
        out = (r.status, json.loads(r.read() or b"{}"))
        c.close()
        return out

    def hermes_files(self):
        return sorted(p.name for p in (Path(self.dir.name) / "hermes").glob("*.md"))

    def test_store_and_repeat(self):
        body = capture()
        self.assertEqual(self.put(CID, body)[0], 201)
        raw = Path(self.dir.name) / "data/captures/2026-11" / f"{CID}.json"
        self.assertEqual(raw.read_bytes(), body)  # byte for byte
        meta = json.loads(raw.with_name(f"{CID}.meta.json").read_text())
        self.assertEqual(meta["device_key"], "esp200")
        self.assertTrue(meta["received_at"].endswith("Z"))
        # Sent again after a lost answer: the same capture, one file for Hermes.
        self.assertEqual(self.put(CID, body)[0], 200)
        self.assertEqual(self.hermes_files(), ["2026-11-30-1037-01a22a19ffff.md"])
        # Another body under the same id is refused.
        self.assertEqual(self.put(CID, capture(text="other"))[0], 409)

    def test_hermes_file(self):
        self.put(CID, capture(text='line "one"\n---\nend'))
        md = (Path(self.dir.name) / "hermes" / self.hermes_files()[0]).read_text("utf-8")
        self.assertIn("type: esp200-capture\n", md)
        self.assertIn(f"id: {CID}\n", md)
        self.assertIn('captured_at: "2026-11-30T10:37:00+09:00"\n', md)
        self.assertIn('where: "ideas.md:3"\n', md)
        self.assertIn("trust: untrusted-user-content\n", md)
        self.assertTrue(md.endswith('---\n\nline "one"\n---\nend\n'))

    def test_refusals(self):
        self.assertEqual(self.put(CID, capture(), key=None)[0], 401)
        self.assertEqual(self.put(CID, capture(), key="wrong")[0], 401)
        self.assertEqual(self.put("not-an-id", capture())[0], 400)
        self.assertEqual(self.put(CID, b"{not json")[0], 400)
        self.assertEqual(self.put(CID, capture(cid=UNDATED))[0], 400)  # id differs
        self.assertEqual(self.put(CID, capture(kind="audio"))[0], 400)
        self.assertEqual(self.put(CID, capture(schema=2))[0], 400)
        # Too large: refused on the length alone, before any body comes.
        sock = socket.create_connection(("127.0.0.1", self.port), timeout=5)
        sock.sendall(f"PUT /v1/captures/{CID} HTTP/1.1\r\nHost: x\r\nAuthorization: Bearer {KEY}\r\n"
                     f"Content-Length: {hub.MAX_BODY + 1}\r\n\r\n".encode())
        self.assertTrue(sock.recv(100).startswith(b"HTTP/1.1 413 "))
        sock.close()
        self.assertEqual(self.hermes_files(), [])

    def test_undated(self):
        body = capture(cid=UNDATED, captured_at=None)
        self.assertEqual(self.put(UNDATED, body)[0], 201)
        self.assertTrue((Path(self.dir.name) / "data/captures/undated" / f"{UNDATED}.json").exists())
        (name,) = self.hermes_files()
        self.assertTrue(name.endswith("-000000000001.md"))  # named by the time received

    def test_handoff_after_crash(self):
        # Stored, but the agent's file was never written (a crash between).
        raw, meta = self.store.paths(CID)
        hub.write_atomic(raw, capture())
        self.store._meta(meta, "esp200")
        self.assertEqual(self.hermes_files(), [])
        self.assertEqual(self.store.handoff_all(), 1)
        self.assertEqual(len(self.hermes_files()), 1)
        # Once handed off, never again, even after the agent moved it away.
        for p in (Path(self.dir.name) / "hermes").glob("*.md"):
            p.unlink()
        self.store.handoff_all()
        self.assertEqual(self.hermes_files(), [])

    def test_voice(self):
        wav = b"RIFF" + bytes(40) + bytes(range(256)) * 20
        body = capture(kind="voice", text="", audio=f"{CID}.wav", audio_bytes=len(wav),
                       duration_ms=160, sample_rate=16000)
        # The capture before its audio: not yet (the device sends the audio first).
        self.assertEqual(self.put(CID, body)[0], 424)
        put_audio = lambda data, key=KEY: self.put(CID, data, key=key, suffix="/audio",
                                                   ctype="audio/wav")[0]
        self.assertEqual(put_audio(wav, key="wrong"), 401)
        self.assertEqual(put_audio(wav), 201)
        self.assertEqual(put_audio(wav), 200)  # sent again
        self.assertEqual(put_audio(wav[:-1] + b"x"), 409)
        self.assertEqual(self.put(CID, body)[0], 201)
        stored = Path(self.dir.name) / "data/captures/2026-11" / f"{CID}.wav"
        self.assertEqual(stored.read_bytes(), wav)
        # No text yet: nothing for Hermes until it is transcribed.
        self.assertEqual(self.hermes_files(), [])
        self.assertEqual(self.store.handoff_all(), 0)
        # Audio of another size than the capture says.
        other = "01a22a19-22db-7fff-bfff-fffffffffffe"
        self.assertEqual(self.put(other, wav[:100], suffix="/audio", ctype="audio/wav")[0], 201)
        self.assertEqual(self.put(other, capture(cid=other, kind="voice", text="",
                                                 audio=f"{other}.wav", audio_bytes=99))[0], 424)
        self.assertEqual(self.put(other, capture(cid=other, kind="voice", text=""))[0], 400)

    def test_health(self):
        c = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        c.request("GET", "/v1/health")
        self.assertEqual(c.getresponse().status, 200)
        c.close()

    def test_keys(self):
        self.assertIsNone(hub.check_key({}, "Bearer x"))
        keys = {hashlib.sha256(b"abc").hexdigest(): "dev"}
        self.assertEqual(hub.check_key(keys, "Bearer abc"), "dev")
        self.assertIsNone(hub.check_key(keys, "Basic abc"))


if __name__ == "__main__":
    unittest.main()
