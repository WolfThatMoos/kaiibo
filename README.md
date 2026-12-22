# kaiibo

**Virtual amiibo for the Nintendo Switch 2, running under [kaiHEN](https://github.com/ouncebrew/kaihen).**
Open the overlay in a game, pick a figure from your own amiibo dumps, and the
game reads it as if it were on the reader.

<p align="center">
  <img src="docs/gallery.webp" width="720" alt="kaiibo's screens, one after another: Main, Scan once, Favorites, Browse, Recently Scanned, Settings and Owner">
</p>

<details>
<summary><b>All screenshots</b> (click to open)</summary>

| | | |
|:-:|:-:|:-:|
| [<img src="docs/screenshots/1-main.jpg" width="260">](docs/screenshots/1-main.jpg)<br>Main | [<img src="docs/screenshots/2-scan-once.jpg" width="260">](docs/screenshots/2-scan-once.jpg)<br>Scan once | [<img src="docs/screenshots/3-favorites.jpg" width="260">](docs/screenshots/3-favorites.jpg)<br>Favorites |
| [<img src="docs/screenshots/4-browse.jpg" width="260">](docs/screenshots/4-browse.jpg)<br>Browse | [<img src="docs/screenshots/5-recently-scanned.jpg" width="260">](docs/screenshots/5-recently-scanned.jpg)<br>Recently Scanned | [<img src="docs/screenshots/6-settings.jpg" width="260">](docs/screenshots/6-settings.jpg)<br>Settings |
| [<img src="docs/screenshots/7-owner.jpg" width="260">](docs/screenshots/7-owner.jpg)<br>Owner | | |

</details>

> [!CAUTION]
> **Experimental.** Switch 2 games only for now.

kaiibo has two parts:

- **The module** (`kaiibo.nso`): kaiHEN loads it into each Switch 2 game. It
  answers the game's amiibo calls with the figure you chose, and passes
  everything else on to the real reader.
- **The overlay** (`kaiibo.ovl`, for Ultrahand): chooses the amiibo.

## What it does

- **Your own dumps:** put amiibo `.bin` files in `/kaihen/kaiibo/library/`, in
  any folders. They are only read, never changed.
- **Scan once** (one read, then it's lifted off) or **Keep on the reader**
  (until you take it off). Real amiibo still work whenever nothing virtual is
  on the reader.
- **Favorites** (up to 10), **Browse** folder by folder, **Recently Scanned**,
  and a picture of each amiibo.
- **Owner and nickname:** copied once from a real amiibo you've registered,
  then shown on every virtual amiibo. Games that need an owner (Kirby Air
  Riders) accept the amiibo instead of sending you to the console's amiibo
  settings.
- **Game saves:** each amiibo keeps the data a game writes to it, and gets it
  back at the next scan.
- **Newer figures** (Kirby Air Riders' 2048-byte dumps) and v3 amiibo are recognised as such,
  so that game lets them play in matches.
- **One global module:** no per-game installs, and an update is one file,
  used from the next game launch.

**Tested on our console:** Donkey Kong Bananza, Kirby Air Riders, Mario Tennis
Fever, Hyrule Warriors: Age of Imprisonment, Metroid Prime 4: Beyond, Pragmata,
Kirby and the Forgotten Land, Super Mario Bros. Wonder and The Legend of Zelda:
Ocarina of Time. Other games may need more: see [Reporting a game](#reporting-a-game).

## Requirements

- A Nintendo Switch 2 running kaiHEN.
- **For a global module:** a kaiHEN with global subsdks (the
  `/kaihen/subsdks` folder, [ouncebrew/kaihen#54](https://github.com/ouncebrew/kaihen/pull/54)).
  Without it, you can install the module per game instead (below).
- **For the overlay:** a Switch 2 build of
  [Ultrahand](https://github.com/ppkantorski/Ultrahand-Overlay). There's no
  official release of it yet. Without the overlay you can still put figures on
  the reader by copying files (see [Files](#files)).

## Install

Copy the release zip's folders to the root of the SD card:

```
kaihen/subsdks/kaiibo.nso       the module
switch/.overlays/kaiibo.ovl     the overlay
kaihen/kaiibo/library/          put your amiibo dumps here
```

No reboot is needed: kaiHEN reads the module at each game launch.
Keep kaiHEN's own `/kaihen/bin/attach/subsdk`: kaiibo goes beside it, never in
its place.

**kaiHEN without global subsdks:** put the module in each game's mod folder
instead, as `/kaihen/contents/<program id>/exefs/subsdk9`. The program ID is in
the last line of `/kaihen/layeredfs/status.txt` after the game has run once.
If a `subsdk9` is already there, another mod uses that name: don't replace it.

## Use

1. In a game, open Ultrahand and choose **kaiibo**.
2. **Scan once** or **Keep on the reader** → Favorites, Browse or Recently
   Scanned → **A** on a figure. **Y** stars or unstars it.
3. Scan where the game asks for an amiibo.

**Take off all** removes whatever is on the reader. **X** opens Settings.

### Setting up the owner

1. Register an owner (your Mii) and a nickname on an amiibo you own, in System
   Settings → amiibo. This nickname is used on all registered amiibo.
2. Start any game that uses amiibo, such as Kirby Air Riders.
3. In kaiibo: **X** Settings → Owner → **Copy from my amiibo**. It takes virtual
   amiibo off the reader. Then scan your real amiibo in the game.

The Owner screen then shows the Mii and nickname. **Delete owner** (press A
twice) removes it; the figures' saved game data stays.

### Pictures

Put a picture beside each dump with the same name (`Link.png` next to
`Link.bin`), then on a Mac, with the SD card mounted:

```
swift overlay/tools/make-images.swift /Volumes/<SD>/kaihen/kaiibo/library
```

It makes a small `.rgba` file next to each PNG, JPEG or WebP picture.

## Files

Everything is in `/kaihen/kaiibo/`:

| File | What |
|---|---|
| `library/…/<name>.bin` | your amiibo dumps (540 bytes, or up to 2048 for newer figures) |
| `library/…/<name>.rgba` | a figure's picture |
| `once.bin` | the figure on the reader for one scan; renamed `once-used.bin` after it is read |
| `active.bin` | the figure on the reader until the file is removed |
| `owner.bin` | the owner and nickname every virtual figure shows |
| `saves/<figure id>.bin` | the data games wrote to each figure |
| `favorites.txt`, `recent.txt`, `staged.txt` | the overlay's lists |
| `logs/` | the module's log for each game launch |

The overlay just writes `once.bin` or `active.bin`. Any app, or a file transfer,
can do the same: write the dump under another name, then rename it.

Overlay screenshots are saved in `/config/kaiibo/shots/`.

## Uninstall

Delete `/kaihen/subsdks/kaiibo.nso` (and any per-game `subsdk9` copies) and
`/switch/.overlays/kaiibo.ovl`. Keep `/kaihen/kaiibo/` if you want your library,
owner and saves.

## Reporting a game

If a game doesn't see the figure, open an issue with the game's name and its
newest log from `/kaihen/kaiibo/logs/`. The log lists the amiibo functions the
game used and the figure's model number. It doesn't contain the figure's unique
ID, the owner, the nickname or the Mii.

## How it works

kaiHEN can't replace the console's NFC service the way emuiibo does under
Atmosphère, so kaiibo works inside the game. kaiHEN loads the module into each
Switch 2 game, where it points the game's links to the SDK's `nn::nfp`
functions at its own. While a figure file is on the SD card, the module answers
those calls with it, as a real reader would. Otherwise every call goes straight
to the real reader. The module only reads and writes files on the SD card; the
overlay never touches the game.

## Building

You need devkitPro with devkitA64 and the Switch 2 devkit
([ouncebrew/ounce-devkit](https://github.com/ouncebrew/ounce-devkit), libounce).
The overlay also needs the Switch 2 portlibs and libkaihen from kaiHEN's current
source.

```
git clone --recurse-submodules https://github.com/WolfThatMoos/kaiibo.git
cd kaiibo/module && make                 # build/sdcard/kaihen/subsdks/kaiibo.nso
cd ../overlay && make ounce PORTLIBS_SWITCH2=<kaiHEN's sdk/switch2>   # out/switch/.overlays/kaiibo.ovl
```

Tests run on an Apple silicon Mac: `make test` in `module/`, and in `overlay/`
the commands in [overlay/README.md](overlay/README.md).

## Credits and license

GPL-2.0 (see [LICENSE](LICENSE)).

- The module's startup code, SD card and RO access, and module scanning are
  adapted from [KaiCheat](https://github.com/Bryce4643/KaiCheat) (GPL-2.0),
  whose linker script comes from kaiHEN. `module/include/` has kaiHEN's client
  headers (ISC).
- The overlay uses [libultrahand](https://github.com/ppkantorski/libultrahand)
  (ppkantorski, GPL-2.0).
- The idea of virtual amiibo comes from
  [emuiibo](https://github.com/XorTroll/emuiibo) (XorTroll). kaiibo is not
  affiliated with emuiibo or Amiigo.

amiibo is a trademark of Nintendo. This project is not affiliated with Nintendo
and contains no Nintendo keys or amiibo data.
