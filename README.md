<p align="center">
  <img src="vita/sce_sys/icon0.png" width="128" alt="osu!vita">
</p>

<h1 align="center">osu!vita</h1>

<p align="center">
  A native PS Vita port of <a href="https://github.com/osudroid/osu-droid">osu!droid</a>, reimplemented in C++.
  <br>
  <a href="../../releases/latest"><b>Download the latest release</b></a>
</p>

---

osu!vita brings osu!droid, the free circle-clicking rhythm game for Android, to the PS Vita as real homebrew.
It is not emulated and there is no Android layer in between: the game was rebuilt in C++ on top of VitaSDK and
vitaGL, following osu!droid's own code so maps play and score the way they do on Android.

All of the game itself (gameplay, scoring, difficulty calculation, mods, skin and artwork) comes from the
osu!droid team. This repository is a fork of [osudroid/osu-droid](https://github.com/osudroid/osu-droid);
the Android project is left untouched and the Vita port lives in [`vita/`](vita).

> **Note**
> osu!vita is offline only. osu!droid's servers require Android hardware attestation for logging in, so online
> leaderboards, score submission and multiplayer aren't available, and the port doesn't try to get around that.
> Scores, replays and profiles are kept on the Vita.

## Features

- **Native and responsive.** osu!droid's touch handling with up to 10 fingers, tuned for the Vita's screen.
- **Beatmap downloader.** Search, sort, filter by status, preview and download maps over Wi-Fi
  (osu.direct and catboy.best mirrors).
- **Drag-and-drop imports.** A built-in FTP server takes `.osz` maps and `.osk` skins from your PC;
  press **L1 + R1** to scan.
- **Background video.** MP4, AVI and MKV, kept in sync with speed mods.
- **Mods.** Including Customize options for Custom Speed, Difficulty Adjust and Flashlight.
- **Skins.** Full osu!droid skin support, full-resolution sprites, beatmap skins and fast loading.
- **Profiles.** Several local profiles with their own scores, stats and pictures, plus local replays.
- **19 languages.** English, Spanish, French, German, Italian, Brazilian Portuguese, Polish, Indonesian,
  Turkish, Vietnamese, Russian, Ukrainian, Greek, Japanese, Korean, Simplified Chinese, Traditional Chinese,
  Thai and Arabic.
- **Song select like the original**, with your profile panel, and the title song carried over from the menu.

## Installation

You need a PS Vita or PS TV with custom firmware ([HENkaku/Ensō](https://vita.hacks.guide)) and
[VitaShell](https://github.com/TheOfficialFloW/VitaShell).

1. Make sure `libshacccg.suprx` is installed at `ur0:data/external/libshacccg.suprx`. vitaGL needs it to
   draw anything. If you don't have it yet, extract it with
   [ShaRKBR33D](https://github.com/Rinnegatech/ShaRKBR33D) (the game tells you if it's missing).
2. Download `osu-vita.vpk` from [Releases](../../releases/latest) and install it with VitaShell.
3. Launch osu!vita from the LiveArea. Everything it needs is created in `ux0:data/osudroid/`.

### Adding beatmaps and skins

- **Downloader:** tap the download button on the main menu, search, and press ✕ on a map.
- **FTP:** in the downloader, open *Import your own - Maps and Skins [FTP]*, connect to the address it shows
  from your PC and drop `.osz` / `.osk` files in. Press **L1 + R1** to import them.
- **USB / VitaShell:** copy `.osz` files to `ux0:data/osudroid/import/`, or extracted folders to
  `ux0:data/osudroid/Songs/`. Skins go in `ux0:data/osudroid/Skins/`.

| Folder (`ux0:data/osudroid/`) | Contents |
|---|---|
| `Songs/` | Beatmap sets |
| `Skins/` | Skins, one folder each |
| `import/` | `.osz` / `.osk` files waiting to be imported |
| `Replays/` | Local replays |
| `Profile Pictures/` | Pictures for your profiles |

## Controls

Every menu also works by touch. Notes are played on the touchscreen.

| Where | Buttons |
|---|---|
| Anywhere | **START + SELECT** quits |
| Song select | **✕** play, **△** mods, **□** best score, **L1** random, **R1** sort, **START** search, **SELECT** properties |
| Mod menu | **✕** toggle, **□** clear, **START** customize, **○** close |
| Gameplay | **START / ○** pause, **SELECT** quick retry, **L1** show or hide the HUD |
| Results | **✕** retry, **○** back |
| Downloader | **✕** download, **□** without video, **△** preview, **L1** mirror, **R1** sort, **SELECT** status, **START** search, **L1 + R1** scan |
| Settings | **L1 / R1** section, **D-pad** select and change, **✕** toggle |
| Profiles | **✕** use, **△** rename, **□** picture, **SELECT** new, **START** delete, **L1 + R1** scan pictures |

## Building

Requirements: [VitaSDK](https://vitasdk.org) with vitaGL, FFmpeg, OpenSSL, zlib, libpng and libjpeg-turbo
(all available through `vdpm`), and CMake 3.16 or newer.

```sh
git clone https://github.com/akurey9/osu-vita.git
cd osu-vita/vita
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

This produces `build/osudroid_vita.vpk`. The default skin and sounds are taken from osu!droid's
[`assets/`](assets) folder at build time, so build from a full checkout.

The game logic is platform independent and has host tests in [`vita/tests`](vita/tests).
`tests/build_host_tests.bat` builds and runs them with MSVC.

Translations live in [`vita/tools/i18n`](vita/tools/i18n) (`tr_<code>.txt`, one line per string) and are turned
into `assets/lang/*.json` by `gen_lang.py`. The UI fonts are baked by `tools/bake_font.py`.

## Credits

- **[osu!droid](https://github.com/osudroid/osu-droid)** by the osu!droid team and contributors: the game this
  port is based on, its code, default skin, sounds and artwork.
- **Akurey**: PS Vita port (AI-assisted).
- **[osu!](https://osu.ppy.sh)** by Dean "peppy" Herbert.
- **Libraries:** [VitaSDK](https://vitasdk.org), [vitaGL](https://github.com/Rinnegatech/vitaGL),
  [FFmpeg](https://ffmpeg.org), [OpenSSL](https://www.openssl.org), [zlib](https://zlib.net),
  [stb](https://github.com/nothings/stb), [dr_libs](https://github.com/mackron/dr_libs).
- **Fonts:** [Nunito](https://github.com/googlefonts/nunito) and [Noto](https://notofonts.github.io)
  (SIL Open Font License).
- **Beatmap mirrors:** [osu.direct](https://osu.direct) and [catboy.best](https://catboy.best).

The full list ships with the game in [`vita/CREDITS.txt`](vita/CREDITS.txt).

## License

osu!droid is licensed under the [Apache License 2.0](LICENSE.md), and so is this port. Fonts are under the
[SIL Open Font License](vita/assets/fonts/OFL.txt); bundled libraries keep their own licenses.

osu!vita is a fan project. It is not affiliated with or endorsed by ppy Pty Ltd or the osu!droid team.
"osu!" is a trademark of ppy Pty Ltd.
