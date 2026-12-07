# enkakumon daemon

`enkakumond` is the C side of enkakumon. It reads every sensor once a second, runs the pet's health system, stores 48 hours of history, and serves all of it to the touchscreen UI over a local Unix socket. The UI is described in [`enkakumon ux.md`](enkakumon%20ux.md). C code follows [`CLAUDE.md`](CLAUDE.md).

## Layout

```
src/            main.c (loop), conf.c, i2c.c, sensors.c, mic.c, ipc.c, history.c, metrics.c
src/analysis/   pet.c: the health system
src/vendor/     Sensirion gas index algorithm (BSD-3; do not modify)
test/           unit tests for make test / asan / memcheck
```

Only libc, libm, pthreads and libasound. Tunable values live in `enkakumon.conf` (`KEY = value`, `#` comments), which the UI also reads.

## Build and run

- Runs on the Pi only (Raspberry Pi OS Lite 64-bit). Needs `build-essential libasound2-dev valgrind socat`.
- `make` builds `enkakumond`. `make test`, `make asan` and `make memcheck` run `test/` (use memcheck on the Pi, where ASan fails at startup). `make soakcheck` runs the daemon for `SOAK_S` (default 1 h) and fails if RSS grows, the fd count changes, the heartbeat gets more than 5 s old, or SIGTERM doesn't exit 0.
- `sudo make install` installs and enables `enkakumon.service`, which starts the daemon at boot as user `enkakumon` (groups `i2c`, `audio`) with `Restart=on-failure`.
- By hand: `./enkakumond [--print] [conf]`. `--print` also writes one line of values per second to stdout, with `--` for missing ones.
- Exit codes: 0 on SIGTERM or SIGINT, 1 for a config error, 2 if the socket, timer or another non-sensor resource is unusable. A missing sensor is never fatal.

## Loop

A single-threaded `poll()` loop. An absolute 1 s `timerfd` drives each cycle: sensors → mic → pet → history → publish. A cycle must finish within 100 ms; slower cycles and missed ticks are logged. Each cycle also touches `HEARTBEAT_PATH` and appends a timing line to `LOG_DIR/cycles.csv` (columns in `EVALUATION.md`). Signals arrive through a `signalfd`. A clean stop saves the pet, writes the partial history minute, stops the SCD40, closes every fd and unlinks the socket.

The mic captures on its own thread (blocking `snd_pcm_readi`, `MIC_PERIOD_FRAMES` per read) into a mutex-guarded ring of about 1 s.

A failing sensor reads as missing (`null`), is logged once, and its init is retried every `RETRY_S`.

## Sensors

All I2C devices share `I2C_DEV` (raw `ioctl(I2C_RDWR)`). Sensirion words carry a CRC-8 (poly 0x31, init 0xFF).

| Device | Bus | Readings |
| --- | --- | --- |
| SCD40 | I2C 0x62 | `co2` (ppm), `temp_c` (°C, minus `TEMP_OFFSET_C`), `rh` (%); new data every 5 s |
| SGP40 | I2C 0x59 | `voc` (index 1–500, ~100 normal), from the vendored algorithm fed exactly once a second and compensated with SCD40 temp/RH (`DEFAULT_*` until it has data); `null` for the first 45 s |
| APDS9960 | I2C 0x39 | `light` (raw clear), `red`, `green`, `blue` (raw), `proximity` (0–255) |
| LSM6DSOX | I2C 0x6A | `motion` (m/s², \|acceleration\| minus 9.81), `steps` (hardware pedometer; restarts at 0 on re-init, wraps at 65535) |
| SPH0645 mic | I2S, ALSA card matching `MIC_NAME` | `db` (dB SPL, 1 s average: 20·log10(RMS / 2³¹) + `DB_OFFSET`); `null` after 2 s with no samples |

The touchscreen, display and speaker belong to the UI (see [Hardware in `enkakumon ux.md`](enkakumon%20ux.md#hardware)).

## Pet

`src/analysis/pet.c` runs the health system: health, state (`idle`, `unhealthy`, `sleeping`, `dead`), surprises and their outcomes. Its rules are in [Pet in `enkakumon ux.md`](enkakumon%20ux.md#pet). The thresholds are the `PET_*` keys in `enkakumon.conf`.

It also stores the settings (events, interval, screen sleep, voice; see [Settings in `enkakumon ux.md`](enkakumon%20ux.md#settings)). Only events and the interval affect the daemon. The others are kept for the UI.

Health and settings are saved to `PET_PATH` every `PET_SAVE_S` (60 s), whenever a setting changes, and on a clean stop. A save writes a temp file, fsyncs it and renames it over the old one, so a power cut leaves one whole file. A shutdown therefore freezes the pet rather than resetting it; a dead pet stays dead.

## History

`src/history.c` keeps 48 hours of minute averages in `HISTORY_PATH`: a preallocated ring of 2880 64-byte records (184 KB), each CRC-checked and fdatasynced as it is written. A torn record is skipped. All records are also held in RAM, and queries are answered from there. A storage failure is logged once and never fatal. The record layout is in `src/history.h`.

## IPC

A Unix stream socket at `SOCKET_PATH`, for up to `MAX_CLIENTS` clients. Connections beyond that are accepted and closed at once. A stale socket file is unlinked at startup, but if another daemon is serving the path, the daemon exits 2.

**Daemon to client:** every second, one JSON line to every client, with `null` for missing values:

```
{"t":<unix s>,"co2":612,"temp_c":22.4,"rh":41.0,"voc":98,"light":530,"red":200,"green":150,"blue":90,"proximity":3,"motion":0.04,"steps":120,"db":41.3,"health":80,"state":"idle","task":null,"events":true,"event_min":10,"screen_sleep":true,"voice":true}
```

`task` is the running surprise (`red`, `green`, `blue`, `walk`, `music`, `talk`) or `null`.

**Client to daemon:** newline-terminated commands. Lines over 64 bytes and anything else are ignored.

| Command | Effect |
| --- | --- |
| `tap` | Hatches a new pet if the pet is dead |
| `set events 0\|1`, `set event_min 1..60`, `set screen_sleep 0\|1`, `set voice 0\|1` | Changes a setting; the next JSON line reflects it |
| `hold 0\|1` | While any client holds, no new surprise starts. Cleared when the client disconnects |
| `history <minutes>` (1–2880) | Answered to that client alone with one line: `{"hist":<minutes>,"co2":[...],"temp_c":[...],"voc":[...],"db":[...],"skip":[...]}`. Each metric has up to 188 per-bin averages (`null` = no data); `skip` lists the bins after a gap of more than 2 minutes between records (the device was off) |

Sends never block. A client whose send would block, or is short, is dropped.

For how the UI uses these commands, see [Daemon interface in `enkakumon ux.md`](enkakumon%20ux.md#daemon-interface).
