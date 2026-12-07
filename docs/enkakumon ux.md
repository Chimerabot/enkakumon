# enkakumon UX/UI

enkakumon is a digital pet whose health reflects the air and activity around it. This document covers the pet's rules and the Python touchscreen UI (`src/ui/`) that presents it. The daemon, which reads the sensors and computes the pet's state, is described in [`enkakumon daemon.md`](enkakumon%20daemon.md).

## Constraints

- The Pi runs the whole system as soon as it is turned on, with no setup from another device. `sudo make install` enables `enkakumon.service` (daemon) and `enkakumon-ui.service` (UI), which start both at boot.
- On battery, the device must last at least 48 hours with all sensors, the screen and the pet running. Keep constantly running code minimal and light.
     - *Note:* The current version of the project has not been run on battery for 48 hours; in its current state it runs off USB power.
- The last 48 hours of data are always stored (see [History in `enkakumon daemon.md`](enkakumon%20daemon.md#history)).

## Split between UI and daemon

- **Daemon (C):** health, pet state, which surprise runs and whether it succeeds, the settings and their storage, and history.
- **UI (Python):** drawing, touch, choosing and speaking dialogue, screen sleep, and the live 10-minute graph buffer. No game logic lives in the UI.

## Running

- `enkakumon-ui.service` runs `python src/ui/main.py enkakumon.conf` with the venv at `~/enkakumon-env`. It has `adafruit-blinka`, `adafruit-circuitpython-tsc2007` and `adafruit-circuitpython-rgb-display`, plus system Pillow. No other frameworks are used. Voice needs `espeak-ng` and `alsa-utils`.
- `src/ui/conf.py` reads `enkakumon.conf` with the same rules as the daemon.
- One loop with no threads. `select()` waits up to 50 ms for daemon lines, and touch is polled between waits.
- Exit codes: SIGTERM or Ctrl-C blanks the screen and exits 0. A config error exits 1, and a display init failure exits 2.

## Hardware

| Device | Connection | Notes |
| --- | --- | --- |
| ILI9341 display, 240×320 portrait | SPI CE0, D/C GPIO 25, RST GPIO 24, 24 MHz | Frames are drawn off-screen with Pillow and pushed in one call (no flicker). A full redraw takes about 0.2 s. The backlight is wired to power. |
| TSC2007 touch | I2C 0x48 | Raw readings are mapped to pixels with the `TOUCH_*` keys. `python src/ui/display.py` is the calibration tool. A press gives one tap (about 150 ms of release ends it). |
| Speaker (Adafruit STEMMA 3885) | PWM on GPIO 12 (`dtparam=audio=on`, `dtoverlay=audremap,pins_12_13`) | Speech is played with `espeak-ng --stdout \| aplay -D SPEECH_DEVICE`. Only the left channel is wired. |

## Style

- Black on white for both the pet and the graphs. Use color only to convey important information.
- Text uses `assets/pirkkala.ttf`, sparingly. It is a pixel font: render it only at 16, 32 or 48 px. It covers ASCII only, so on-screen text must be ASCII ("CO2", "C").

## Navigation

Two buttons at the bottom, "Pet" and "Data", switch sides. The current side's button is filled black. The Pet side shows on start.

## Pet

- **Sprite:** `assets/enkakumon-sprite.png` holds 100×100 frames, drawn at 2× in black on white. Frame 1 is idle, 3 unhealthy, 5 sleeping and 6 dead. Frames 2 and 4 are the speaking frames for idle and unhealthy. A black health bar below the sprite shows `health`.
- **Icons:** `assets/enkakumon-icons.png` holds 16×16 icons, drawn at 2× and 4 px in from their corner. The status icon at the top left shows the worst current CO2, temperature, VOC or noise reading. It is icon 3 if all are within their warn levels, 4 if any is above (orange on Data), and 5 if any is above 1.5× (red). Icon 6 replaces it for the whole of a surprise. Icons 1 and 2 are the settings button at the top right.
- **Health:** an integer from 0 to 100 that starts at 100. The pet is unhealthy at 50 or below and dead at 0. Every five minutes of awake time, each significant reading is averaged, skipping missing values. If any average is above its limit, health goes down by 1; otherwise it goes up by 1. If none of them had readings, health doesn't change.

  | Reading | Sensor | Limit (`enkakumon.conf`) |
  | --- | --- | --- |
  | CO2 | SCD40 | 1300 ppm (`PET_CO2_MAX`) |
  | Temperature | SCD40 | 30 °C (`PET_TEMP_MAX`) |
  | Air quality (VOC index) | SGP40 | 150 (`PET_VOC_MAX`) |
  | Noise | microphone | 70 dB SPL (`PET_DB_MAX`) |
  | Proximity | APDS9960 | 200 of 255, meaning the pet is covered (`PET_PROXIMITY_MAX`) |

  All the limits except proximity are also the warn levels on the Data graphs.
- **Health bar:** every health change shows on the bar for 5 seconds, as a green (gain) or red (loss) segment, with the rest black.
- **Hurt:** every health loss outside a surprise makes the pet say a random hurt line for those 5 seconds. The line is spoken too if voice is on.
- **Sleep:** the pet falls asleep after 30 s of darkness (clear light below `PET_DARK_LIGHT`) while not covered, and wakes as soon as it is light. While it sleeps, health updates and surprises pause, and a surprise in progress is cancelled without a penalty. Being covered is not sleep: it counts as bad proximity.
- **Death:** at 0 health the pet is dead. Health updates and surprises stop, and the screen reads "tap to reincarnate". A tap on the pet hatches a new one at 100.
- **Persistence:** a shutdown freezes the pet rather than resetting it, and a dead pet stays dead (see [Pet in `enkakumon daemon.md`](enkakumon%20daemon.md#pet)).

### Surprises

Surprises are tasks that use the other sensors and change health by larger amounts. Only one runs at a time, and each of the four kinds is equally likely. They come after a random one to two times the interval setting of awake time (10 to 20 minutes by default). The countdown pauses while the settings page or the Data side is open, so a surprise starts only on the Pet screen. A surprise that is already running carries on.

Each task lasts 30 seconds. Completing it in time gives +15 health; failing gives −15.

- **Color:** the pet asks to see red, green or blue, and the prompt shows a swatch of that color. The task is done when that APDS9960 channel reads at least 1.5× each of the other two (`PET_COLOR_RATIO`).
- **Walk:** done after 10 new pedometer steps (`PET_WALK_STEPS`).
- **Music:** done after the microphone has read at least 60 dB SPL (`PET_MUSIC_DB`) for 5 seconds in total (`PET_MUSIC_S`).
- **Talk:** the pet only speaks, for 10 seconds, with no health change.

**Dialogue:** when a surprise starts, the UI picks a random line from that surprise's block of `assets/dialogue.txt` and shows it at the top of the Pet screen, in up to three lines. Blocks are separated by blank lines. In order they are: music, color (`#color` is replaced by the color's name), walk, talk while healthy, talk while unwell, and hurt. Talk uses the healthy lines if the status icon is green when the surprise starts. If voice is on, the line is spoken with eSpeak NG (the `SPEECH_*` keys). While the pet speaks, it switches between its frame and its speaking frame every quarter-second. Speech stops when the surprise ends or voice is turned off.

## Settings

The icon at the top right of the Pet screen opens the settings page. While the page is open, the icon shows icon 2; tapping it or "Pet" closes the page. Each row is one setting, and a tap on the row changes it. The "on" choice is filled black.

- **Events:** on/off (default on). Turning it off cancels a surprise in progress without a penalty, and no more surprises come until it is on again.
- **Interval:** 1m / 5m / 10m (default 10m), the base of the surprise interval. A change reschedules the next surprise at once. The row is greyed while events are off.
- **Screen sleep:** on/off (default on). When on, the screen turns off after five minutes without a tap or motion (more than `SCREEN_MOTION_MIN` m/s² beyond 1 g). Nothing is drawn while it is off. Motion or a tap turns it back on, and that tap does nothing else.
- **Voice:** on/off (default on). Turns speech through the speaker on or off.

The daemon stores the settings with the pet. A new pet keeps them.

## Data

Each Data screen shows one metric, and a button at the top left cycles through them: CO2 (ppm, blue), Temperature (C, dark red), Air quality (VOC index, green), Noise (dB SPL, purple), then "other". The button shows the metric's name, colored, marked with ">".

- **Graph screens** (`render_graph` in `src/ui/display.py`): from top to bottom, the title, the current value in 48 px with its unit, and a line graph with min/max labels on the y axis and time labels on the x axis. Other text is 16 px, and secondary text is grey. A dashed orange line marks the warn level, the metric's `PET_*_MAX`. The current value turns orange above the warn level and red above 1.5× it. Missing samples break the line. When the latest value is missing, "no data" replaces the value.
- **Period:** a button at the top right cycles through 10m, 1h, 12h, 24h and 48h. The 10-minute view is drawn from live readings, and the longer ones from the daemon's history. A dashed grey vertical line marks where the device was off.
- **Other:** four quadrants show color, proximity, recent steps (counted over the last 10 minutes) and light level. The color quadrant has a swatch of the color's hue at full brightness, next to the raw red, green and blue readings.

## Daemon interface

The UI is a client of the daemon's socket. The protocol is defined in [IPC in `enkakumon daemon.md`](enkakumon%20daemon.md#ipc).

- **Receives:** one JSON line per second. Each reading is appended to a 600-sample buffer per metric. A silence longer than 2.5 s is filled with missing samples, so outages draw as gaps. Malformed lines are skipped. Health, state, task and settings come from the latest line. A change in `task` starts or ends a surprise's dialogue, and a drop in `health` triggers the hurt line.
- **Sends:**
  - `tap` on a tap on the Pet screen (not on the settings button).
  - `set <name> <value>` on a settings tap. The change shows at once, and the daemon's next line confirms it.
  - `hold 1` when the UI leaves the Pet screen and `hold 0` when it returns. This is what pauses the surprise countdown.
  - `history <minutes>` for the 1h to 48h periods. The request is repeated every minute, or after 5 s with no answer. Nothing is asked while the screen is off.
- **Offline:** if the daemon is unreachable, the screen shows "daemon offline" and the UI retries every 2 s. If the daemon refuses the connection because `MAX_CLIENTS` is reached, the UI keeps retrying without logging each attempt.
