# stb

`stb_image_write.h` (v1.19) and `stb_image.h` (v2.34) from Sean Barrett's
stb, commit `6b5799bae8a1fe3792691ef4b72ae26434c3e799`
(https://github.com/nothings/stb), unchanged, public domain or MIT at your
choice (`LICENSE`).

They read and write PNG in the desktop build only: the simulator's
screenshots and the render tests' golden images (`sim/png.c`). No device
build uses them ([ADR-0006](../../docs/dev/decisions/ADR-0006-Grey-in-the-Core.md),
decision 4).
