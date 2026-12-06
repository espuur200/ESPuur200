# Decimal math engine study

The investigation asked for in `docs/brief.md` (and its follow-up, `docs/brief-next.md`): candidate decimal
libraries for Calc, measured against the engine Calc already has
(`core/src/dec.c`, `decmath.c`, called `e200` here). The report, in Japanese,
is `docs/report.md`; working notes are in `docs/findings_log.md`.

This directory is a CMake project of its own. It does not take part in the
ESPuur200 build, and nothing in `core/` or the apps was changed for it.

## Layout

```
fetch.py              downloads the libraries (pinned URL and SHA-256) into third_party/ (git-ignored)
include/dm.h          the abstraction layer: contexts, slots, operations, flags, native/wrapper/unsupported
src/dm.c              its common part; src/dm_proto.c the line protocol the test drivers speak
src/generic.c         functions the libraries lack, built from their own decimal operations
src/backends/         e200, double, decnumber, intel (64 and 128), mpdec, mapm
src/constants.h       pi to 1050 digits (tools/gen_constants.py, from mpmath)
tests/                dm_run (protocol on stdin), drivers, JSON cases, oracle
benchmarks/           bench.c (host and board), bench_host.c
platforms/esp32s3/    ESP-IDF v6.1.1 firmware: the protocol and the benchmark on the CoreS3-SE
tools/                esp_sizes.py (flash/RAM per library), board_bench.py, gen_constants.py,
                      make_tables.py (results/tables.md), decision_matrix.py (the report's
                      decision matrix, computed; --check compares report.md)
results/              host/ and esp32s3/: raw results the report quotes
```

## Running

```sh
python3 research/decmath/fetch.py
cmake -S research/decmath -B research/decmath/build && cmake --build research/decmath/build -j
ctest --test-dir research/decmath/build            # smoke: the deterministic cases on four backends

# the oracle needs mpmath (and gmpy2 for speed): a venv is fine
python3 research/decmath/tests/cases/make_cases.py  # regenerate tests/cases/*.json
python3 research/decmath/tests/run_tests.py         # T01-T14, T23 on every profile -> results/host/summary.md
python3 research/decmath/tests/random_tests.py      # T22 and the T02/T03 sweeps (about 10 minutes)
python3 research/decmath/tests/dectest_run.py       # T21, speleotrove dectest through the layer
python3 research/decmath/tests/apps_tests.py        # T15-T19
research/decmath/build/dm_bench > bench.csv          # host latency
research/decmath/build/thread_test decnumber 34 half_even 6
```

Sanitizers: configure another build directory with `-DDM_SANITIZE=ON` (ASan and
UBSan) and pass `--runner that/dm_run` to `run_tests.py`.

Intel's own test suite (`third_party/intel/TESTS/readtest`) is built from its
makefile with `OS_TYPE=LINUX CC=gcc CALL_BY_REF=0 GLOBAL_RND=0 GLOBAL_FLAGS=0
UNCHANGED_BINARY_FLAGS=0 COPT=` and run as `./readtest < readtest.in`.

## On the board

```sh
. ~/esp/esp-idf/export.sh
idf.py -C research/decmath/platforms/esp32s3 build           # USB Serial/JTAG console
python3 research/decmath/tools/esp_sizes.py                  # one build per library, sizes.md
```

On the PPK2 bench (UART0 through the XIAO bridge, see the top CLAUDE.md), build
with `sdkconfig.bench_uart` as its first lines say, flash with
`tools/i2c_keyboard.py flash-board --build research/decmath/platforms/esp32s3/build-uart`,
then:

```sh
python3 research/decmath/tools/board_bench.py --port $XDG_RUNTIME_DIR/esp200-console
python3 research/decmath/tests/run_tests.py --serial $XDG_RUNTIME_DIR/esp200-console --out research/decmath/results/esp32s3 --profiles e200:12:half_up decnumber:34:half_even
```

The drivers switch the bridge to `raw 1` (without it the XIAO puts wake bytes
before each frame). The study firmware replaces the ESPuur200 firmware until that
is flashed again.

## Licences

The libraries keep their own licences in `third_party/` (not committed): decNumber
ICU License, Intel BSD-3-Clause, libmpdec BSD-2-Clause, MAPM its own freeware
licence. WP 34S (GPL) was not taken in.
