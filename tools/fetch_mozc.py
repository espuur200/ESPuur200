#!/usr/bin/env python3
"""Download the dictionary sources for Japanese input into third_party/mozc.

They are the open-source dictionary of Mozc (https://github.com/google/mozc),
taken from one fixed commit and checked against known SHA-256 sums. They are
not part of this repository; see third_party/mozc/README.md for their
licences. The build turns them into build/dict.bin (tools/mkdict.py).
"""

import hashlib
import os
import shutil
import sys
import time
import urllib.error
import urllib.request

COMMIT = "a4541df29db443b49f81cf54665873b68fde9efa"
BASE = "https://raw.githubusercontent.com/google/mozc/%s/" % COMMIT
FILES = {
    "src/data/dictionary_oss/dictionary00.txt":
        "9e07ce292932c4fff327ed8cb06274c09acca556bd8bdf7c7ef1f6173eae3b61",
    "src/data/dictionary_oss/dictionary01.txt":
        "836fd5fd8399510de0d8ef7b33be913cca6bbaee7b712cc8045fba03f4c75a89",
    "src/data/dictionary_oss/dictionary02.txt":
        "93943858d0cfd092b849a78def6901eaf228177e1ac5663544e865a3a1e45a9e",
    "src/data/dictionary_oss/dictionary03.txt":
        "cb9f1b0b4a7550d682d86244a021cd17e0b15366328819e69135b5f183a1a24b",
    "src/data/dictionary_oss/dictionary04.txt":
        "9fdc4e3948d03463de13ab5782adffbc11dd06e934cb80138c5920029cd3d2f6",
    "src/data/dictionary_oss/dictionary05.txt":
        "199e3b0f050b691823ae7ba943090d437f51af6436b27c5f3dc69cafa12000e4",
    "src/data/dictionary_oss/dictionary06.txt":
        "b95b14f7770ae2a824bc8e9fad8b03c1bc45c504f93a36554b8b56daa0368d2a",
    "src/data/dictionary_oss/dictionary07.txt":
        "7f53649b529d4c8c495d3a8dd9c4d489dfe7696080f7423107ff01331174be48",
    "src/data/dictionary_oss/dictionary08.txt":
        "50a31bb5fc1646721b00be371a5695dffab1292bda143e1e59cc70cbbdd8643f",
    "src/data/dictionary_oss/dictionary09.txt":
        "4e5fcd4cbfbf11395166a37b506f547fc54d20edc0884f5184ecd3fc705f0d9a",
    "src/data/dictionary_oss/suffix.txt":
        "37ace4c057615a10c2e06e19e57010916390b0709f0156d1ee17ce82f3272dd9",
    "src/data/dictionary_oss/id.def":
        "07a05a268c3783b7e02b36e4aa591555a2dd19a1f3c93891576740761c154f2d",
    "src/data/dictionary_oss/connection_single_column.txt":
        "68823a1f6617372ccb89afdbcb334d7a0bcfa82c9c5dda03fc1f80f1cab5c48e",
    "src/data/dictionary_oss/README.txt": None,  # the dictionary's licence notes
    "LICENSE": None,
}

WAITS = (2, 5, 15, 30)  # seconds before each new try


def download(url, path):
    """Save url as path, trying again when the server or the network fails."""
    for wait in WAITS + (None,):
        try:
            with urllib.request.urlopen(url, timeout=60) as r, open(path, "wb") as f:
                shutil.copyfileobj(r, f)
                if r.length:  # the connection closed early
                    raise ConnectionError("%d bytes missing" % r.length)
            return
        except OSError as e:  # URLError, HTTPError and time-outs are OSErrors
            passing = not isinstance(e, urllib.error.HTTPError) or \
                e.code in (408, 429) or e.code >= 500
            if wait is None or not passing:
                sys.exit("%s: %s" % (url, e))
            print("       %s; trying again in %d s" % (e, wait), flush=True)
            time.sleep(wait)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    dest = os.path.join(here, "..", "third_party", "mozc")
    if len(sys.argv) > 1:
        dest = sys.argv[1]
    os.makedirs(dest, exist_ok=True)
    for source, want in FILES.items():
        name = os.path.basename(source)
        if name == "README.txt":
            name = "DICTIONARY_README.txt"  # README.md here is this project's own
        path = os.path.join(dest, name)
        if want and os.path.exists(path) and sha256(path) == want:
            print("have   " + name)
            continue
        print("fetch  " + name, flush=True)
        tmp = path + ".part"
        download(BASE + source, tmp)
        if want and sha256(tmp) != want:
            os.remove(tmp)
            sys.exit("%s: checksum mismatch; nothing was installed for it" % name)
        os.replace(tmp, path)
    print("Done. Run cmake again; the build then makes build/dict.bin.")


if __name__ == "__main__":
    main()
