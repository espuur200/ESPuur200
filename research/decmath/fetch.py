#!/usr/bin/env python3
"""Download the candidate decimal libraries for the decimal math study.

Each archive is pinned by URL and SHA-256 and unpacked into
research/decmath/third_party/NAME (git-ignored). Run it again to check the
hashes; an archive already unpacked is left alone.

    python3 research/decmath/fetch.py          # all of them
    python3 research/decmath/fetch.py decnumber intel
"""
import hashlib
import io
import os
import shutil
import sys
import tarfile
import urllib.request
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
DEST = os.path.join(HERE, "third_party")

# name: (url, sha256, member prefix to strip, licence file inside)
LIBS = {
    "decnumber": (
        "https://speleotrove.com/decimal/decNumber-icu-368.zip",
        "14ec2cf30b58758493a7661b78b80abfb281652b61a425b85cda83173518fe25",
        "decNumber/",
        "ICU-license.html",
    ),
    "dectest": (
        "https://speleotrove.com/decimal/dectest.zip",
        "b70a224cd52e82b7a8150aedac5efa2d0cb3941696fd829bdbe674f9f65c3926",
        "",
        None,
    ),
    "intel": (
        "https://www.netlib.org/misc/intel/IntelRDFPMathLib20U2.tar.gz",
        "93c0c78e0989df88f8540bf38d6743734804cef1e40706fd8fe5c6a03f79e173",
        "IntelRDFPMathLib20U2/",
        "eula.txt",
    ),
    "mpdecimal": (
        "https://www.bytereef.org/software/mpdecimal/releases/mpdecimal-4.0.1.tar.gz",
        "96d33abb4bb0070c7be0fed4246cd38416188325f820468214471938545b1ac8",
        "mpdecimal-4.0.1/",
        "COPYRIGHT.txt",
    ),
    "mapm": (
        "https://github.com/LuaDist/mapm/archive/d3627e8e95ecae02581452e88bfe819e0cd8698a.tar.gz",
        "70631f917cb9cfb09f9d9c91033d846ee14696988af8264e182deaed7a6d39b8",
        "mapm-d3627e8e95ecae02581452e88bfe819e0cd8698a/",
        "DOCS/README",
    ),
}


def unpack(data, url, prefix, out):
    def members():
        if url.endswith(".zip"):
            z = zipfile.ZipFile(io.BytesIO(data))
            for info in z.infolist():
                if not info.is_dir():
                    yield info.filename, lambda i=info: z.read(i)
        else:
            t = tarfile.open(fileobj=io.BytesIO(data))
            for m in t.getmembers():
                if m.isfile():
                    yield m.name, lambda m=m: t.extractfile(m).read()

    for name, read in members():
        if not name.startswith(prefix):
            continue
        rel = os.path.normpath(name[len(prefix):])
        if rel.startswith("..") or os.path.isabs(rel):
            raise SystemExit(f"unsafe path in archive: {name}")
        path = os.path.join(out, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(read())


def fetch(name):
    url, sha, prefix, licence = LIBS[name]
    out = os.path.join(DEST, name)
    stamp = os.path.join(out, ".sha256")
    if os.path.exists(stamp) and open(stamp).read().strip() == sha:
        print(f"{name}: present")
        return
    print(f"{name}: {url}")
    req = urllib.request.Request(url, headers={"User-Agent": "decmath-fetch"})
    data = urllib.request.urlopen(req, timeout=120).read()
    got = hashlib.sha256(data).hexdigest()
    if got != sha:
        raise SystemExit(f"{name}: sha256 {got}, expected {sha}")
    if os.path.exists(out):
        shutil.rmtree(out)
    unpack(data, url, prefix, out)
    if licence and not os.path.exists(os.path.join(out, licence)):
        raise SystemExit(f"{name}: licence file {licence} missing")
    with open(stamp, "w") as f:
        f.write(sha + "\n")


def main():
    names = sys.argv[1:] or list(LIBS)
    for n in names:
        if n not in LIBS:
            raise SystemExit(f"unknown library {n}; known: {' '.join(LIBS)}")
        fetch(n)


if __name__ == "__main__":
    main()
