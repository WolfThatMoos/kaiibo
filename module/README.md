# kaiibo module

The part of kaiibo that runs inside the game: an NSO that kaiHEN loads into
each Switch 2 game (from `/kaihen/subsdks/`, or a game's `exefs/subsdk9`).
See the [main README](../README.md) for installing and using it.

## What it does

- At startup it finds the game's links (GOT slots) to the SDK's `nn::nfp`
  functions and points them at stubs (`stubs.S`, `hook.c`). It works with
  modules the game loads later (`nn::ro::LoadModule`) too.
- At each scan it looks in `/kaihen/kaiibo/` for `once.bin` (one read, then
  renamed `once-used.bin`, `once-used-2.bin`, …) or `active.bin` (until it is
  removed). With neither, every call goes on to the real reader.
- With a figure there, it answers the game's calls as the reader would
  (`amiibo.c`): detection events, tag and model info (format 3 dumps of up to
  2048 bytes, with the console's variant change for them), common and register
  info from `owner.bin`, and application areas kept in `saves/<uid>.bin`.
- Owner setup: if `owner-capture` exists, the next real mount reads the figure's
  register info and writes `owner.bin` and `owner-result.txt`.
- It logs every amiibo call to `/kaihen/kaiibo/logs/<program id>-<run>.txt`.
  The log has the model number, never the UID, owner, nickname or Mii.

It only makes the kernel calls a normal game may make (`make test` checks
them). It has no per-game code: every fix makes it act more like the real
reader, for all games. Its MOD0 header has the extended fields and module name
record of Nintendo's own modules, so games that list loaded modules (Unity's
crash handler, in Big Walk) read it correctly.

## Build and test

```
make        # build/subsdk9 and build/sdcard/kaihen/subsdks/kaiibo.nso
make test   # Apple silicon Mac: replays recorded scans against a fake game and SDK
```

Needs devkitA64 and libounce in `$DEVKITPRO` (default `/opt/devkitpro`). `make
test` can also read a real dump: `TAG=<dump.bin> make test`.

GPL-2.0-only. Startup code, SD card and RO access, and module scanning are
adapted from [KaiCheat](https://github.com/Bryce4643/KaiCheat) 0.6.1, whose
linker script comes from kaiHEN. `include/` has kaiHEN's client headers (ISC).
