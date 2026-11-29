# ESP32-S3 firmware sizes

`tools/esp_sizes.py`, ESP-IDF v6.1.1, -O2 (CONFIG_COMPILER_OPTIMIZATION_PERF). Increment over the baseline firmware with the abstraction layer and no library.

| Variant | Image | Flash code | Flash data (.rodata) | .data | .bss | Increment image | Incr. code | Incr. rodata | Incr. static RAM |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| none | 176431 | 74736 | 40048 | 12168 | 46040 | 0 | 0 | 0 | 0 |
| e200 | 198607 | 96128 | 40832 | 12168 | 46040 | 22176 | 21392 | 784 | 0 |
| double | 201131 | 98620 | 40864 | 12168 | 46040 | 24700 | 23884 | 816 | 0 |
| decnumber | 209307 | 105932 | 41728 | 12168 | 46168 | 32876 | 31196 | 1680 | 128 |
| intel | 2520535 | 351560 | 2073280 | 46216 | 46040 | 2344104 | 276824 | 2033232 | 34048 |
| mpdec | 238035 | 129132 | 47088 | 12200 | 46040 | 61604 | 54396 | 7040 | 32 |
| mapm | 229451 | 123668 | 43136 | 13032 | 48120 | 53020 | 48932 | 3088 | 2944 |
