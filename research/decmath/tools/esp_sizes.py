#!/usr/bin/env python3
"""Build the ESP32-S3 firmware once without any library and once with each
library alone, and report each one's increment over the baseline (flash
code and data, static internal RAM), from `idf.py size --format json2`.

    . ~/esp/esp-idf/export.sh
    python3 research/decmath/tools/esp_sizes.py [variant ...]

Writes results/esp32s3/sizes.json and sizes.md. The baseline already holds
the abstraction layer (dm.c, generic.c, the protocol and the benchmark), so
an increment is the library plus its backend file.
"""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
PROJ = os.path.join(ROOT, "platforms", "esp32s3")
OUT = os.path.join(ROOT, "results", "esp32s3")
VARIANTS = ["none", "e200", "double", "decnumber", "intel", "mpdec", "mapm"]


def build(v):
    bdir = os.path.join(PROJ, f"build-{v}")
    sdk = os.path.join(bdir, "sdkconfig")
    cmd = ["idf.py", "-C", PROJ, "-B", bdir, f"-DSDKCONFIG={sdk}",
           f"-DSDKCONFIG_DEFAULTS=sdkconfig.defaults;variants/only_{v}", "build"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(f"{v}: build failed\n{r.stdout[-2000:]}\n{r.stderr[-2000:]}")
    s = subprocess.run(["idf.py", "-C", PROJ, "-B", bdir, f"-DSDKCONFIG={sdk}", "size", "--format", "json2"],
                       capture_output=True, text=True)
    text = s.stdout[s.stdout.index("{"):s.stdout.rindex("}") + 1]
    return json.loads(text)


def pick(j):
    """Flash code, flash data, internal RAM (.data + .bss) and image size."""
    lay = {m["name"]: m for m in j["layout"]}

    def part(mem, name):
        return lay.get(mem, {}).get("parts", {}).get(name, {}).get("size", 0)
    return {"image": j["total_size"], "flash_code": lay.get("Flash Code", {}).get("used", 0),
            "flash_data": lay.get("Flash Data", {}).get("used", 0), "data": part("DIRAM", ".data"),
            "bss": part("DIRAM", ".bss"), "iram_text": part("IRAM", ".text"), "diram_text": part("DIRAM", ".text")}


def main():
    names = sys.argv[1:] or VARIANTS
    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, "sizes.json")
    res = json.load(open(path)) if os.path.exists(path) else {}
    for v in names:
        print(f"building {v} ...", flush=True)
        res[v] = pick(build(v))
        print(v, res[v], flush=True)
    with open(path, "w") as f:
        json.dump(res, f, indent=1)
    base = res.get("none")
    lines = ["# ESP32-S3 firmware sizes", "",
             "`tools/esp_sizes.py`, ESP-IDF v6.1.1, -O2 (CONFIG_COMPILER_OPTIMIZATION_PERF). Increment over the "
             "baseline firmware with the abstraction layer and no library.", "",
             "| Variant | Image | Flash code | Flash data (.rodata) | .data | .bss | Increment image | Incr. code | "
             "Incr. rodata | Incr. static RAM |", "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|"]
    for v in VARIANTS:
        r = res.get(v)
        if not r or "flash_code" not in r:
            continue
        inc = (lambda k: r[k] - base[k]) if base else (lambda k: 0)
        lines.append(f"| {v} | {r['image']} | {r['flash_code']} | {r['flash_data']} | {r['data']} | {r['bss']} | "
                     f"{inc('image')} | {inc('flash_code')} | {inc('flash_data')} | "
                     f"{inc('data') + inc('bss')} |")
    with open(os.path.join(OUT, "sizes.md"), "w") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
