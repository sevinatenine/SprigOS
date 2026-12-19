# SprigOS (native Pico firmware for the Hack Club Sprig)

A tiny OS in C (Pico SDK) that runs directly on the RP2040. It replaces the stock Sprig firmware.
To go back to stock Sprig, re-flash the official Sprig UF2.

**Status: PC-tested only (FAT driver, media codec, Game Boy core, UI/boot-screen renders in `tests/`). Not yet built with the Pico SDK or run on hardware since the latest round of changes, and the Game Boy app has never run on a real Sprig.**
Expect to tweak pins/display settings (below) and watch RAM on the first build.

## What changed in this version
- **Game Boy (DMG) emulator** (launcher entry **GAME BOY**, or open a `.gb` / `.gbc` file from Files). `src/gb.c` is a pure-C core (SM83 CPU, MBC1/2/3/5, timer, scanline PPU with sprites + window, 4-channel APU) that streams the ROM from the SD card through a 96 KB pool of 4 KB pages, so ROMs up to 8 MB work. Colour-only cartridges are refused with a message; Game Boy Color games that also run on DMG play in DMG mode.
  Controls: **WASD** = D-pad, **L** = A, **K** = B, **I** = START, **J** = SELECT. **Hold I+J** for the pause menu (resume, save/load state, reset, palette, volume, quit). The global volume/exit chords are off while playing.
  Saves: battery RAM (and the MBC3 clock) go to `NAME.SAV` next to the ROM, loaded at start, written ~3 s after the game changes it and on quit; save state = `NAME.SS0`. `NAME` is the first 5 letters/digits of the ROM name plus 3 hex digits of its full name (only 8.3 names are written). Nothing is written while a computer has the card mounted over USB.
  The picture is the 160x144 screen squashed to 160x128 (neighbouring lines blended). The core runs two GB frames per 30 fps screen frame and draws every second one; if a game is slow at 125 MHz, switch SETTINGS > CPU SPEED on. The hot emulator functions live in RAM (`GB_PICO`), which costs roughly 15 KB of heap; the Game Boy core is built with `-O3` to improve CPU/PPU throughput.
  New in `fs.c`: `fs_write_file()` creates/replaces an 8.3 file (used for saves). Tests on a PC: `gcc -O2 -o gb_test tests/gb_test.c src/gb.c && ./gb_test` (core), `tests/sd_write_test.c` (file writing on a FAT32 image).
- **Sprig games work (needs one setup step).** The Spade engine from the old Sprig JS firmware (`firmware.zip`) is ported into `src/js/` and `src/sprig_js.c`, running on JerryScript 2.4.0.
  Run `tools/build_jerry.sh` once (needs git, cmake, arm-none-eabi-gcc, internet), then build SprigOS as usual. Without that library SprigOS still builds and Sprig Games says `JS ENGINE NOT LINKED`.
  In a game: **hold A+J for 1 s = quit**, hold W+I / S+K = volume. Game files up to 32 KB (JS heap is 96 KB; `tools/build_jerry.sh 128` for bigger games if RAM allows).
  `playTune` sound goes through core 1 like the rest of the audio. If you edit `src/js/shared/sprig_engine/engine.js`, run `python3 tools/gen_engine_js.py`.
- **USB file transfer uses the SD card.** With `FLASH_DRIVE 0` (default), the Sprig enumerates as a USB mass-storage drive backed by the same microSD card used by Files. Copy ROMs, `.js`, and `.smf` files to the drive from your computer, eject it before unplugging, and the files are then available on-device. The firmware blocks SD rescans and app-side writes while the host has the volume mounted (including host suspend).\n- **The whole 2 MB of flash is firmware now.** The USB mass-storage drive and the file browser use the **same microSD card** (FAT32/FAT16/FAT12); files copied from a computer over USB are written to the card. `FLASH_DRIVE 1` in `src/flashdisk.h` brings the old flash drive back.
  Settings live in the last 4 KB flash sector. Files: J rescans the card. Computer connected over USB = no card re-init (unplug first to rescan).
- **Power-aware SD startup.** The backlight is switched off while the microSD card powers up, then restored; card initialization/mount is retried up to three times. The SD SPI clock is kept at a conservative 4 MHz for more tolerance of the Sprig's shared display/card wiring. The default backlight is now 6/10; SPEAKER LIMIT and BACKLIGHT LIMIT remain enabled by default.
- **STORAGE HEALTH** shows card readiness, capacity/free space, SD read/write errors and USB host state. L rescans (only when the computer is not mounted); K flushes pending writes (only when the computer is not mounted).
- **Settings > SPEAKER LIMIT** (on = quieter peak, easy on AAA cells; off = full output) and **BACKLIGHT LIMIT** (on = BRIGHT capped at 8/10; off = full range). Both default ON; CPU stays at 125 MHz unless CPU SPEED is enabled.
- **Boot screens + custom boot text.** Settings > BOOT SCREEN: THEME, ORB, HANDHELD, TERMINAL, SD IMAGE, SD CLIP, NONE (L previews, any key skips). Settings > BOOT TEXT edits the name (up to 12 chars: W/S letter, A/D cursor, K reset, L done).
  SD IMAGE shows `BOOT.RAW` from the card root: `python3 tools/make_boot_image.py picture.png`.
  **SD CLIP plays a short custom clip, `BOOT.VID`, from the card root:** `python3 tools/make_boot_clip.py intro.gif` (also mp4/mov with ffmpeg installed, or a folder of pictures). Options: `--fps 1..30` (default 12), `--seconds` (default 3, max 600 frames), `--half` (80x64 pixel-doubled: 4x smaller and faster to read off the card). The clip streams from the SD one frame at a time (no extra RAM). If `BOOT.VID` is missing or damaged it falls back to `BOOT.RAW`, then to the theme splash. Format: 16-byte header `SPBV`, version, mode, frames, fps, then raw RGB565 frames. PC check: `python3 tests/run_clip_test.py`.
  (Saved settings from the previous firmware are migrated: NONE stays NONE.)
- **A different full-colour 32x32 icon set per theme**, drawn to look like what that world's apps really look like (not recolours, and not the same shape every time): FULL COLOR is Mac OS X Tiger with candy-gel objects, curved gloss and a QuickTime Q, Finder face, light-switch Preferences and colour wheel; WINDOWS 7 is Aero glass with the orange Windows Media Player orb, a yellow Explorer folder, a Computer monitor and a glass selection plate; WIN 98 is flat 16-colour pixel art with a yellow folder, hourglass, joystick and a CD for the media player; SPOTIFY uses the three-arc logo; OLD MAC has a floppy and a compact Mac; TERMINAL and AMBER use cassette / 7-segment / invader art; and so on for TIGER, OCEAN, GAME BOY, SYNTHWAVE, IOS, IOS DARK, XBOX, STEAM and DISCORD. Each theme marks the selected icon its own way (`selfx` in `theme.c`). Art is generated by `python3 tools/make_iconsets.py [--preview sheet.png]` into `src/ui_iconsets.h` (~215 KB of flash; edit the `MAPS` table to change which object an app uses in a theme, or the style functions, and re-run). Theme rows pick a set with `.iconset = ICS_...` and a marker with `.selfx = SEL_...`; `ICS_NONE` brings back the old 1-bit tile.
- **App-style themes:** IOS, IOS DARK, XBOX, STEAM, DISCORD (rounded brand-colour tiles / flat bars), SPOTIFY, WIN 98, WINDOWS 7, next to the old TIGER, OCEAN, FULL COLOR, OLD MAC, TERMINAL, AMBER, GAME BOY, SYNTHWAVE.
  Preview all of them on a PC: `python3 tests/run_boot_preview.py` -> `tests/preview/out/*.png`. Add a theme by appending a row in `theme.c` (STYLE_APP rows get brand-colour tiles from `app_tint[]` in `ui.c`, or set the last field to one colour).

## Build
```
export PICO_SDK_PATH=/path/to/pico-sdk
mkdir build && cd build && cmake .. && make -j4
```
Hold BOOTSEL, plug in the Sprig, drag `build/sprigos.uf2` onto the `RPI-RP2` drive.
First boot formats the flash drive (only if it is blank), then the Sprig shows up on your computer as **SPRIG DRIVE**.
Updating the OS later only touches the OS part of flash; the files on the drive stay.

## Controls
| Chord (works in every app) | Action |
|---|---|
| W + I | Volume up |
| S + K | Volume down |
| A + J | Exit app (back to launcher) |

Menus: W/S move, L (or D) opens.

## Look
Tiger-style retro LCD theme: orange/black stripes, chunky 2x icons, big labels, boot splash with chime. Colours are in `sprig.h` (`C_ACC` etc.); icons are drawn by `tools/make_icons.py` (edit and re-run to regenerate `src/ui_icons.h`).

## The Sprig drive (USB)
Plug the Sprig into a computer and it appears as a normal USB drive (FAT12, 1.25 MB, label `SPRIG DRIVE`).
Drag files on and off like any flash drive, make folders, rename, delete. The `USB` badge in the title bar and the
launcher footer show when a computer has it mounted.
- **Eject** from your computer before unplugging, same as a USB stick. Writes reach flash ~300 ms after the computer stops writing.
- **Copy big `.smf` files one at a time.** The media player plays a file straight out of flash, which needs it stored in one piece;
  on a fresh drive that happens by itself. If a file got split, FILES > I (info) says `PLAYABLE: NO (SPLIT)`: delete it and copy it again.
- Writing the drive pauses the audio for a moment (flash can't be written while the other core reads it).
- The on-device Delete and Format refuse to run while USB is plugged into a computer, so they can't corrupt what the computer has cached.
- The USB serial console is gone (the port is the drive now). Debug with a UART instead.

## Apps
- **Files**: browse the drive. W/S move, L open, A back, I info, K delete, A+J leave. `.smf` plays, `.js` runs. Updates live as the computer changes the drive.
- **Media Player**: same browser, only `.smf` audio/video files (see Media below)
- **Sprig Games**: same browser, only `.js` Sprig games (needs JS engine glue, see below)
- **Game Boy**: DMG emulator for `.gb` ROMs on the SD card (see above)
- **Snake**, **Breakout**, **Tetris**, **Pong**: native games (copy `app_snake` in `src/apps.c` as a template for new ones)
- **Calculator**, **Stopwatch**, **Piano**, **Color Picker**
- **System Info**: clock, RAM use, free heap, volume, drive free space and USB state

## Writing your own native game
```c
void app_mygame(void) {
  while (os_frame()) {          // flushes screen, limits fps, reads buttons
    // update using `held` / `pressed` bitmasks (BM(B_W) etc.)
    gfx_clear(C_BG);            // redraw the WHOLE frame every time
    gfx_rect(10, 10, 20, 20, C_ACC);
  }
}
```
Add the prototype in `sprig.h`, the file to `CMakeLists.txt`, and a row in the `apps[]` table in `os.c`.
Sound effects: `audio_beep(hz, ms)`.

## Memory budget (RP2040 = 264 KB SRAM)
| Use | Size |
|---|---|
| Framebuffer 160x128 RGB565 | 40 KB |
| Audio engine (core 1) | < 1 KB (songs are in flash) |
| Stacks, OS, app statics | ~10 KB |
| **Free heap for games** | **~200 KB** (minus ~64-128 KB if you link the JS engine) |

CPU: 200 MHz overclock (set in `main`), core 0 = apps, core 1 = audio.

## Loading Sprig games (old notes; see "What changed" above for the engine)
Copy your `.js` games onto the Sprig drive (any folder) and open them from **Sprig Games** (or **Files**).
Running them requires JerryScript plus the Sprig engine bindings from Hack Club's `sprig` repo.
Implement `int sprig_js_run(const char *src, uint32_t len)` there, mapping the Sprig API
(`setMap`, `addSprite`, `onInput`, `playTune`, ...) onto `gfx_*`, `held/pressed` and `audio_*`.
Until it's linked, opening a game shows `JS ENGINE NOT LINKED`. That is the biggest remaining piece of work.
Later formats (GBA etc.) follow the same pattern: add an extension in `app_files.c` and a runner.

**Battery note:** software can reduce load and retry SD startup, but it cannot create missing voltage/current. If the card still fails on batteries while working on USB, try a fresh matched pair of alkaline cells, check polarity and battery contacts, and test without the backlight/audio load. Rechargeable 1.2 V cells may behave differently from 1.5 V alkaline cells. Do not assume the battery meter can diagnose voltage; this board revision has no confirmed battery-voltage ADC wiring in this source tree.

## Things to verify on your board
- **Pins** in `sprig.h` (display, buttons in `os.c`, speaker) match my recollection of the Sprig; check them against the official hardware docs.
- **Speaker**: the Sprig uses a MAX98357A **I2S** amplifier (not a plain PWM buzzer). The firmware sends I2S on GP9 (data), GP10 (BCLK), GP11 (LRCLK = BCLK+1); set `PIN_I2S_DATA` / `PIN_I2S_BCLK` in `sprig.h` if your board differs. System Info > L plays a test beep.
- **Display**: if the image is rotated, mirrored, shifted, or colours look inverted, change `LCD_MADCTL` / `LCD_INVERT` (some panels also need a pixel offset in the CASET/RASET window).
- **Overclock**: if it's unstable, delete the `set_sys_clock_khz` line in `os.c`.
- **Speed**: flush is blocking (~11 ms), so frames are capped at 30 fps. For 60 fps, move the flush to DMA (costs a second 40 KB buffer).
- OS binary must stay under 768 KB (the drive starts at flash offset 0x0C0000). If it ever grows past that, `flashdisk.c` disables the drive at boot and Files says `DRIVE DISABLED`. The JS engine will need that limit raised: move `FS_OFFSET` in `flashdisk.h` (and `DRIVE_SIZE` in `tools/smf.py`), which makes the drive smaller.
- USB: if the drive doesn't show up, check `tusb_init()` in `os.c` against your Pico SDK version (SDK 2.x accepts the no-argument form used here).

## Media (SMF1 format + converter)
Flash map (2 MB): `0x000000` OS (768 KB) | `0x0C0000` Sprig drive (1.25 MB, FAT12).
Needs `python3`, `numpy`, `ffmpeg`.
```
python3 tools/smf.py convert clip.mp4 -o clip.smf --fit-kb 300     # video + audio
python3 tools/smf.py convert song.mp3 -o song.smf                   # audio only
python3 tools/smf.py preview clip.smf check.mp4                     # see what the Sprig will show
```
Then drag the `.smf` files onto the SPRIG DRIVE and open them in **Media Player**: W/S pick, L play/pause, A/D seek +-5 s, A+J back. W+I / S+K volume as everywhere.

**Format** (all decoding straight from flash, ~10-40 KB RAM for video, ~0 for audio):
- Audio: IMA-ADPCM 4-bit mono (4:1 vs 16-bit PCM), default 11 kHz = 5.5 KB/s, in seekable 256-byte blocks. Plays on core 1.
- Video: 256-colour RGB565 palette per clip (not limited to 16 colours), 4x4-block codec with
  skip / flat / two-colour / motion-copy blocks, keyframes every 2 s for seeking. Default 80x64 shown 2x (160x128).
  Use `--size 160x128` for full-res (bigger files).
- Picture is synced to the audio playhead.
- `--fit-kb N` automatically lowers video quality until the whole file fits N KB.
- Capacity: the drive is 1.25 MB total, shared with everything else. Audio is 5.5 KB/s at 11 kHz, so roughly 3.5 min of audio alone
  (about 5 min at `--audio-rate 8000`); video + sound together is closer to 2 min at 80x64, depending on how busy the picture is.
- Flash is the limit, not the Pico's speed. A microSD card (if your Sprig has one wired) would lift it.

Tests on a PC (need gcc):
- codec, encoder vs. the C decoder in `src/smf.c`: `python3 tests/run_tests.py`
- FAT driver `src/fs.c` against Windows/macOS-style volumes: `python3 tests/run_fs_tests.py`
