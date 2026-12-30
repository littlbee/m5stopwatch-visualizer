# StopWatch Visualizer

Firmware that turns the [M5Stack StopWatch](https://docs.m5stack.com/en/core/StopWatch) (C152 and C152-V11) into a wearable music visualizer:

- nine visualizations that react to the microphone, from robot eyes to a boiling flask
- a dB(A) meter you can calibrate
- an image viewer for PNG, JPG and looping GIFs, uploaded from a phone or computer
- a 180 degree display flip, to wear the watch on its lanyard hole

> **Based on [m5stack/M5StopWatch-UserDemo](https://github.com/m5stack/M5StopWatch-UserDemo)**, the official demo firmware by M5Stack. The launcher, Settings app, hardware drivers and the first visualization come from there, and its commit history is kept in this repository. This is an unofficial project, not made or supported by M5Stack.

![Seven of the visualizations](docs/preview.png)

## Using it

The launcher shows three apps: Visualizer, Images and Settings. Swipe or press A/B to choose, tap the icon to open. Hold A and B together for half a second to come back to the launcher. During the first 5 starts the watch shows a short guide first; hold A and B to close it.

To wear the watch upside down, for example on its lanyard hole, tap "Flip Display" in Settings. Picture and touch turn by 180 degrees at once and stay that way after a restart. A and B keep their functions, so A is then on the other side.

### Visualizer

A shows the previous visualization, B the next. The watch remembers the last one.

| Visualization | What it does |
|---|---|
| Spectrum | The FFT graphic of the original demo without the frequency number |
| Eyes | Loudness opens the eyes, each beat makes them hop to the other side, low notes make them look down and high notes up. Color and expression follow the intensity of the last second: blue, cyan, green, lime, orange. In silence they get sleepy after 6 seconds and fall asleep after 14 |
| Flask | Fluorescent liquid that boils, splashes and smokes with the sound. The color changes every 16 beats or 16 seconds |
| Bars | Frequency bars with falling peak markers and a reflection |
| Ridges | The last moments of the spectrum as a neon landscape |
| Scope | The waveform bent into a ring, with echoes |
| Starfield | Loudness sets the speed, beats fire the warp drive |
| VU meter | Analog needle with a peak lamp |
| dB meter | Estimated sound level in dB(A), the maximum since you opened it, and a comment |

#### Sensitivity

In every visualization except the dB meter, hold a finger on the screen for 2 seconds. Press A for calmer or B for livelier, from 1 to 10 (5 is normal). Hold the screen again or wait 6 seconds to finish. One value applies to all of them, it is saved on the watch, and it does not change the dB number.

#### Calibrating the dB meter

The number is only an estimate until you calibrate it. Put the watch next to a phone with a sound meter app that shows dB(A) and play steady music or noise.

1. In the dB meter, hold a finger on the screen for 2 seconds. "CAL" appears.
2. Press A for lower or B for higher until both show the same.
3. Hold the screen for 2 seconds again, or wait 15 seconds. The value is saved.

Calibrate at a clearly audible level, around 70 to 85 dB. It stays an indication and does not replace a real sound level meter.

### Images

1. Open Images, then press and hold the screen until "Upload images?" appears. Tap Start.
2. Connect a phone or computer to the Wi-Fi network `M5StopWatch-XXXX` (no password).
3. Open `http://192.168.4.1` in a normal browser. The page that phones open by themselves often cannot select files.
4. Select a slot, choose a PNG, JPG or GIF, drag and zoom it into place, and upload.
5. Press Done on the page when you are finished.

In the app, A and B switch between the images. GIFs repeat endlessly. There are 12 slots and about 10 MB of storage in total. GIFs can be up to 800x800 pixels, but around 466x466 or smaller plays most smoothly.

## Flashing the ready-made firmware

Do this first if you only want to try it. You need Python and a USB-C data cable.

1. Install esptool: `python -m pip install esptool`
2. Connect the watch. Hold the power button for about 2 seconds until the green LED lights up, then release it. The watch is now in download mode.
3. Find the port: in Device Manager under "Ports (COM & LPT)", or run `python -m serial.tools.list_ports -v`. If you have several boards, unplug the watch and see which port disappears.
4. Erase the flash. This is needed once, because the storage layout differs from the original demo. It also deletes images and settings from the old firmware:

   ```
   python -m esptool --chip esp32s3 --port COM5 erase_flash
   ```
5. Hold the power button again until the green LED lights up, then write the firmware (from the Releases page of this repository):

   ```
   python -m esptool --chip esp32s3 --port COM5 --baud 921600 write_flash 0x0 stopwatch-visualizer-firmware.bin
   ```
6. Press the power button once to start the watch.

Writing this file again later resets the settings but keeps the images, as long as you skip step 4.

To update an installed version and keep both settings and images, write only the app, without erasing:

```
python -m esptool --chip esp32s3 --port COM5 --baud 921600 write_flash 0x20000 stopwatch-visualizer-update.bin
```

## Building with PlatformIO (Windows, macOS, Linux)

1. Install [Git](https://git-scm.com), [VS Code](https://code.visualstudio.com) and the PlatformIO or pioarduino extension. The platform needs PlatformIO Core 6.2 or newer (`pio --version`).
2. Unpack this folder to a short path without spaces, such as `C:\dev\stopwatch`. Long paths can break the build on Windows.
3. Open the folder in VS Code, or use a terminal in it:

   ```
   pio run -e m5stack-stopwatch
   ```

   The first build downloads ESP-IDF 5.5.5, the compiler and the M5Stack libraries, so it takes a while and needs several GB.
4. Put the watch in download mode (hold power until the green LED lights up). Coming from another firmware, erase once, then enter download mode again:

   ```
   pio run -e m5stack-stopwatch -t erase --upload-port COM5
   ```
5. Flash, then press the power button once:

   ```
   pio run -e m5stack-stopwatch -t upload --upload-port COM5
   ```

## Building with ESP-IDF

Needs [ESP-IDF v5.5.5](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/get-started/index.html). In an ESP-IDF terminal:

```
python fetch_repos.py
idf.py -DIDF_TARGET=esp32s3 build
idf.py -p COM5 erase-flash
idf.py -p COM5 flash
```

Erase only the first time. Enter download mode before each of the last two commands.

## Changing it

- Order or selection of visualizations: the `Modes` list in `main/apps/app_visualizer/app_visualizer.cpp`.
- One file per visualization in `main/apps/app_visualizer/scenes/`. A new one implements `update()` and `draw()` and is added to `engine/scene.h` and `Modes`.
- Flask colors: `Fluorescent` in `flask.cpp`. Eye shapes and colors: `Poses` in `eyes.cpp`.
- Original demo apps (alarm, watch face, stopwatch, IMU, FFT, lucky wheel, FluidBox): add `CONFIG_STOPWATCH_DEMO_APPS=y` to `sdkconfig.defaults`, delete the generated `sdkconfig` and `sdkconfig.m5stack-stopwatch` files, and build again.
- `preview/preview.cpp` renders a visualization on a computer, without the watch. The commands are at the top of the file.

## Troubleshooting

- No port appears: try another cable (many only charge) and repeat download mode.
- The upload fails halfway: use `--baud 460800`, or `upload_speed = 460800` in `platformio.ini`.
- Something looks wrong: read the log with `pio device monitor` or `idf.py monitor`. The visualizer prints its frame rate every 5 seconds.
- Back to the original: flash the StopWatch user demo with M5Burner, see the [M5Stack guide](https://docs.m5stack.com/en/guide/restore_factory/stopwatch).

## What changed compared to the user demo

- New: `main/apps/app_visualizer`, `main/hal/badge_gif*`, `preview`, `patches/mooncake-ui.patch` (makes the GIF decoder accept files that browsers also accept) and `patches/M5GFX.patch` (flips the display).
- Changed: image storage and upload page, extra microphone data and automatic gain in `hal_audio.cpp`, app list, and `partitions.csv`. The unused second firmware slot became image storage.
- Removed: the desktop simulator (`simu`) and the M5Stack GitHub workflows.

## Credits and license

- [M5StopWatch-UserDemo](https://github.com/m5stack/M5StopWatch-UserDemo) by M5Stack, starting from commit [`1eac414`](https://github.com/m5stack/M5StopWatch-UserDemo/commit/1eac414).
- FluidBox by [omiya-bonsai](https://github.com/omiya-bonsai), integrated by [Simon J. Stuart](https://github.com/LK-Simon), who also added the PlatformIO support.
- The visualizer and the other changes were written with Claude.

MIT license, like the original, see [LICENSE](LICENSE). The Montserrat font is under the [SIL Open Font License](main/assets/fonts/montserrat/OFL.txt).
