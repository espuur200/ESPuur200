#!/usr/bin/env python3
"""Download the outline font for the smoothed glyphs into third_party/noto.

It is Noto Sans Mono CJK JP, Regular and Bold, from one fixed release of
https://github.com/notofonts/noto-cjk, checked against known SHA-256 sums.
The fonts are under the SIL Open Font License 1.1 (third_party/noto/README.md)
and are not part of this repository. The build turns them into
build/fonts.bin (tools/make_fonts.py).
"""

import hashlib
import os
import sys
import tempfile
import zipfile

from fetch_mozc import download

RELEASE = "Sans2.004"
URL = ("https://github.com/notofonts/noto-cjk/releases/download/%s/"
       "11_NotoSansMonoCJKjp.zip" % RELEASE)
ZIP_SHA256 = "6c8faf475ce78fa37486dd5d8920e4bb4450b1b0f3c497edf3ba2d25cf52ab78"
FILES = {
    "NotoSansMonoCJKjp-Regular.otf":
        "4d01725be822d144cf9a56ade981e6fb920cd7a610b8fc24cc601a920beea5b9",
    "NotoSansMonoCJKjp-Bold.otf":
        "dfdffe149bc6cbf52860dabd8b8dadbca40ae87a4fbe143b55c0258db2dadfb8",
    "LICENSE": None,  # the OFL's text, as the release ships it
}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def have(dest):
    for name, want in FILES.items():
        path = os.path.join(dest, name)
        if not os.path.exists(path) or (want and sha256(path) != want):
            return False
    return True


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    dest = os.path.join(here, "..", "third_party", "noto")
    if len(sys.argv) > 1:
        dest = sys.argv[1]
    os.makedirs(dest, exist_ok=True)
    if have(dest):
        print("have   " + ", ".join(FILES))
        return
    with tempfile.TemporaryDirectory() as tmp:
        archive = os.path.join(tmp, "fonts.zip")
        print("fetch  " + URL.rsplit("/", 1)[1] + " (about 28 MB)", flush=True)
        download(URL, archive)
        if sha256(archive) != ZIP_SHA256:
            sys.exit("the archive's checksum does not match; nothing was installed")
        with zipfile.ZipFile(archive) as z:
            for name, want in FILES.items():
                part = os.path.join(dest, name + ".part")
                with z.open(name) as src, open(part, "wb") as out:
                    while True:
                        chunk = src.read(1 << 20)
                        if not chunk:
                            break
                        out.write(chunk)
                if want and sha256(part) != want:
                    os.remove(part)
                    sys.exit("%s: checksum mismatch; it was not installed" % name)
                os.replace(part, os.path.join(dest, name))
                print("have   " + name)
    print("Done. Run cmake again; the build then makes build/fonts.bin.")


if __name__ == "__main__":
    main()
