# kaiibo overlay

The Ultrahand overlay that chooses the figure. It only writes files in
`/kaihen/kaiibo/` (see the [main README](../README.md)); the module does the
rest.

- `source/store.cpp`: all file logic (library, putting a figure on the reader,
  favourites, recents, pictures, owner setup), with no screen code.
- `source/main.cpp`: the screens.
- `source/shot.cpp`: the R3 screenshot (PNG from libultrahand's frame).
- `tools/make-images.swift`: makes the 128x128 `.rgba` pictures on a Mac.

## Build

`lib/libultrahand` is a submodule (ppkantorski/libultrahand, the Switch 2
branch, pinned). Needs devkitPro with the Switch 2 devkit (libounce) and the
Switch 2 portlibs with libkaihen, from kaiHEN's current source.

```
make ounce PORTLIBS_SWITCH2=<kaiHEN's sdk/switch2>
```

Result: `out/switch/.overlays/kaiibo.ovl`.

## Tests (on a Mac)

```
clang++ -std=c++20 tests/store_test.cpp source/store.cpp -o /tmp/store_test && /tmp/store_test
clang++ -std=c++20 tests/shot_test.cpp source/shot.cpp -o /tmp/shot_test && mkdir -p /tmp/shots && /tmp/shot_test /tmp/shots && python3 tests/shot_check.py /tmp/shots
```
