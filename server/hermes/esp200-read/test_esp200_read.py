"""Tests for esp200-read's tools: python3 -m unittest test_esp200_read here
(ctest runs them as "hermes_read")."""
import datetime
import http.server
import json
import os
import sys
import tempfile
import threading
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import tools  # noqa: E402


class FakeMyvault:
    def __init__(self):
        self.requests = []
        outer = self

        class H(http.server.BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def do_GET(self):
                outer.requests.append((self.path, self.headers.get("X-API-Key")))
                out = json.dumps({"success": True, "count": 1, "results": [{
                    "id": 7, "title": "1on1", "recording_start_datetime": "2026-11-20T10:00:00+09:00",
                    "transcription_text": "x" * 3000, "participants": [{"name": "A", "email": "a@x"}],
                    "tags": [{"id": 1, "name": "1on1"}], "similarity_score": 0.8,
                    "extracted_contents": [{"content_type": "summary", "content_text": "S"}]}]}).encode()
                self.send_response(200)
                self.send_header("Content-Length", str(len(out)))
                self.end_headers()
                self.wfile.write(out)

        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
        self.url = f"http://127.0.0.1:{self.srv.server_address[1]}/api/search/"
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

    def close(self):
        self.srv.shutdown()
        self.srv.server_close()


class ReadTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        r = Path(self.dir.name)
        (r / "wiki/projects").mkdir(parents=True)
        (r / "wiki/projects/esp200.md").write_text("# ESPuur200\nOpus at 16 kbit/s\nother line\n")
        t = datetime.datetime(2026, 11, 15, 12).timestamp()  # its date is its mtime's
        os.utime(r / "wiki/projects/esp200.md", (t, t))
        (r / "wiki/.git").mkdir()
        (r / "wiki/.git/opus.md").write_text("Opus hidden\n")
        (r / "memory").mkdir()
        (r / "memory/2026-11-30.md").write_text("Captured: 会議のメモ about Opus\n")
        (r / "memory/2026-10-01.md").write_text("old opus note\n")
        cap = r / "captures/2026-11"
        cap.mkdir(parents=True)
        cid = "01a22a19-22db-7fff-bfff-ffffffffffff"
        (cap / f"{cid}.json").write_text(json.dumps({
            "kind": "voice", "captured_at": "2026-11-30T01:37:00Z", "app": "Notes", "text": ""}))
        (cap / f"{cid}.transcript.json").write_text(json.dumps({"text": "音声メモ opus の話"}))
        (cap / f"{cid}.meta.json").write_text(json.dumps({"received_at": "x"}))
        (r / "secret.md").write_text("outside opus\n")
        (r / "key").write_text("vault-key\n")
        self.env = {"ESP200_READ_WIKI": str(r / "wiki"), "ESP200_READ_MEMORY": str(r / "memory"),
                    "ESP200_READ_CAPTURES": str(r / "captures"),
                    "ESP200_READ_MYVAULT_KEY_FILE": str(r / "key")}
        self.cid = cid

    def tearDown(self):
        self.dir.cleanup()

    def search(self, **args):
        return json.loads(tools.notes_search(args, self.env))

    def read(self, **args):
        return json.loads(tools.notes_read(args, self.env))

    def test_search(self):
        res = self.search(query="OPUS")
        self.assertEqual(sorted((f["area"], f["path"]) for f in res["results"]), [
            ("captures", f"2026-11/{self.cid}.json"), ("memory", "2026-10-01.md"),
            ("memory", "2026-11-30.md"), ("wiki", "projects/esp200.md")])
        self.assertEqual([f["date"] for f in res["results"]],  # newest first
                         ["2026-11-30", "2026-11-30", "2026-11-15", "2026-10-01"])
        self.assertEqual(res["count"], 4)  # not the hidden folder nor outside the areas
        wiki = [f for f in res["results"] if f["area"] == "wiki"][0]
        self.assertEqual(wiki["lines"], ["Opus at 16 kbit/s"])
        cap = [f for f in res["results"] if f["area"] == "captures"][0]
        self.assertEqual((cap["date"], cap["kind"]), ("2026-11-30", "voice"))
        self.assertEqual(cap["lines"], ["音声メモ opus の話"])
        self.assertEqual(self.search(query="会議 opus")["count"], 1)
        self.assertEqual(self.search(query="opus", area="wiki")["count"], 1)
        self.assertEqual(self.search(query="opus", limit=1)["count"], 4)
        self.assertEqual(len(self.search(query="opus", limit=1)["results"]), 1)
        self.assertIn("error", self.search(query=" "))
        self.assertIn("error", self.search(query="x", area="disk"))

    def test_read(self):
        res = self.read(area="wiki", path="projects/esp200.md")
        self.assertTrue(res["text"].startswith("# ESPuur200\n"))
        self.assertNotIn("next_line", res)
        res = self.read(area="captures", path=f"2026-11/{self.cid}.json")
        self.assertEqual(res["text"], "音声メモ opus の話")
        for bad in ("../secret.md", "/etc/passwd", ".git/opus.md", "../../key",
                    f"2026-11/{self.cid}.meta.json", "missing.md"):
            area = "captures" if "2026-11" in bad else "wiki"
            self.assertIn("error", self.read(area=area, path=bad), bad)
        self.assertIn("error", self.read(area="home", path="x.md"))

    def test_read_in_parts(self):
        Path(self.env["ESP200_READ_WIKI"], "long.md").write_text("".join(
            f"line {i} " + "y" * 90 + "\n" for i in range(100)))
        res = self.read(area="wiki", path="long.md", max_chars=1000)
        self.assertEqual(res["next_line"], 10)
        res = self.read(area="wiki", path="long.md", start_line=95, max_chars=1000)
        self.assertTrue(res["text"].startswith("line 95 "))
        self.assertNotIn("next_line", res)

    def test_myvault(self):
        self.assertIn("not set up", tools.myvault_search({"vector_query": "x"}, self.env))
        mv = FakeMyvault()
        try:
            env = dict(self.env, ESP200_READ_MYVAULT_URL=mv.url)
            self.assertIn("error", json.loads(tools.myvault_search({}, env)))
            res = json.loads(tools.myvault_search({"vector_query": "budget 予算", "limit": 50,
                                                   "transcript_chars": 100}, env))
            path, key = mv.requests[0]
            self.assertEqual(key, "vault-key")
            self.assertIn("vector_query=budget+%E4%BA%88%E7%AE%97", path)
            self.assertIn("limit=20", path)
            m = res["results"][0]
            self.assertEqual((m["id"], m["participants"], m["tags"]), (7, ["A"], ["1on1"]))
            self.assertEqual(len(m["transcript"]), 100)
            self.assertEqual(m["transcript_cut"], "100 of 3000 characters")
            self.assertEqual(m["extracted"], [{"type": "summary", "text": "S"}])
            self.assertNotIn("a@x", json.dumps(res))
        finally:
            mv.close()


if __name__ == "__main__":
    unittest.main()
