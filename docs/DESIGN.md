# enkakumon — Design Document

CS370 term project - Gideon Rank & Navin Mani - rev 2 (final submission), Dec 6, 2026

Sources: [PROBLEM MEMO.md](PROBLEM%20MEMO.md) (requirements), [enkakumon daemon.md](enkakumon%20daemon.md) (the C daemon and its IPC protocol), [enkakumon ux.md](enkakumon%20ux.md) (pet rules and the Python UI), [CLAUDE.md](CLAUDE.md) (team rules), [EVALUATION.md](EVALUATION.md) (measurements)

---

## 1. Architecture

Two processes share one I2C bus and talk only over a local Unix socket:

- `enkakumond` (C) owns the environmental sensors, the health system and storage.
- `enkakumon-ui` (Python) owns the screen, touch and speaker, and holds no graded logic.

systemd starts both at boot and restarts them on failure.

```mermaid
flowchart LR
    subgraph HW["Hardware"]
        SENS["I2C sensors<br/>SCD40, SGP40, APDS9960, LSM6DSOX"]
        MIC["I2S mic"]
        TOUCH["Touch (I2C)"]
        OUT["Display (SPI) + speaker (PWM)"]
    end

    subgraph D["enkakumond (C)"]
        LOOP["Main loop, 1 s timerfd<br/>sensors → pet → history → publish"]
        MICT["Mic capture thread"]
    end

    subgraph U["enkakumon-ui (Python)"]
        UI["Main loop<br/>Pet and Data screens, voice"]
    end

    DISK[("microSD<br/>pet.state, history.bin")]
    SYSD["systemd + journald"]

    SENS <-->|"I2C, 1 Hz"| LOOP
    MIC -->|"48 kHz audio"| MICT
    MICT -->|"RMS ring (mutex)"| LOOP
    LOOP -->|"JSON line, 1 Hz"| UI
    UI -->|"tap, set, hold, history"| LOOP
    TOUCH -->|"I2C, 20 Hz"| UI
    UI --> OUT
    LOOP -->|"atomic saves, 1 record/min"| DISK
    SYSD -->|"start, SIGTERM, restart"| D
    SYSD --> U
    D -.->|"exit code, heartbeat, logs"| SYSD
```

**Threads.** The daemon has two threads. The main thread runs one `poll()` loop over every event (timer, signal, socket), so the sensor and IPC code needs no locks. A capture thread drains audio continuously so the loop never waits on it. The only state they share is a mutex-guarded RMS ring. The UI is single-threaded.

**Timing.** An absolute 1 s `timerfd` keeps the SGP40 fed at the exact 1 Hz its algorithm needs. Each cycle is budgeted at under 100 ms, and overruns are logged.

**Shared bus.** Each `I2C_RDWR` transaction is atomic under the kernel's adapter lock, and the two processes use different addresses, so they cannot corrupt each other's transactions.

---

## 2. Mechanism mapping

The problem memo chose **Mechanism D (custom storage layer)** and **Mechanism E (multi-process architecture)**. Its requirements:

- **R1:** monitor several sensors consistently and concurrently.
- **R2:** store past data and show patterns over time.
- **R3:** portable and always on.
- **R4:** survive the battery dying (or any loss of power).
- **R5:** an interactive pet whose state reflects the environment.

### Mechanism E: multi-process architecture

| Sub-mechanism | Where | Justification |
| --- | --- | --- |
| C daemon / Python UI process split | `src/main.c`, `src/ui/main.py` | R1, R3. Screen redraws (about 0.2 s) and Python pauses cannot delay a sensor cycle, and a UI crash leaves monitoring and the pet running. |
| Unix socket IPC: a JSON line out each second, commands in | `src/ipc.c` | R1, R5. Sends never block, and a slow client is dropped, so a client can never stall the daemon. |
| Audio capture thread | `src/mic.c` | R1. 48 kHz audio must be drained continuously, which a 1 Hz loop cannot do. |
| Event loop on `timerfd` and `signalfd` | `run()` in `src/main.c` | R1, R4. The 1 s schedule does not drift, and a signal is handled as an ordinary event, so it never interrupts a write. |
| Supervision: systemd, exit codes, heartbeat | `*.service`, `src/main.c` | R3. A crash restarts the process; a config error (exit 1) does not. The heartbeat shows when the daemon is alive but stuck. |
| Per-device fault isolation | `src/sensors.c`, `src/mic.c` | R1. A failing sensor reports `null` and is retried; the others keep working. |

### Mechanism D: custom storage layer

| Sub-mechanism | Where | Justification |
| --- | --- | --- |
| Crash-consistent pet state: write temp, `fsync`, `rename`, `fsync` the directory | `src/analysis/pet.c` | R4, R5. A shutdown freezes the pet rather than resetting it, and the file is always the old version or the new one, never a mix. |
| Clean-exit marker | `src/analysis/pet.c` | R4. The next start can tell a clean stop from a crash or power cut. |
| 48-hour minute-history ring: fixed records with a sequence number and CRC | `src/history.c` | R2. Fixed disk use, constant-time appends, and torn-write detection (§4). |
| History query over IPC | `src/history.c`, `src/ipc.c` | R2. The UI graphs 1 to 48 hours of history without reading the file, so the file format stays in C. |

---

## 3. Failure modes

A fault logs one line when it starts and one `recovered` line when it ends. The daemon logs to `journalctl -u enkakumon` and the UI to `journalctl -u enkakumon-ui`.

| Component | Failure | System response |
| --- | --- | --- |
| Any I2C sensor | Absent, NACK, wrong ID, CRC mismatch | Its readings become `null`, and its init is retried every `RETRY_S` (30 s). Without SCD40 data, the SGP40 compensates with `DEFAULT_TEMP_C`/`DEFAULT_RH`. A pedometer re-init restarts `steps` at 0, which the pet counts as no new steps. |
| SGP40 | Warm-up | `voc` is `null` for the first 45 s (expected). |
| I2C bus | `/dev/i2c-1` missing, or bus hung | Every I2C reading is `null`, and the mic and IPC carry on. A hung bus is fixed only by a power cycle. |
| Mic | Card missing, xrun, capture thread fails | An xrun is recovered inside the thread. Otherwise `db` is `null` after 2 s, and the device is reopened after 30 s. |
| Main loop | Cycle over 100 ms, missed ticks | The loop logs it and stays on its absolute schedule. |
| Main loop | Stuck | The heartbeat goes stale, which `make soakcheck` detects. |
| Config | Missing or bad | Exit 1, and systemd does not restart the daemon. |
| Socket path | Another daemon is serving it | Exit 2. A stale socket file is unlinked instead. |
| IPC client | Slow or broken, or over `MAX_CLIENTS` | The client is dropped or refused, and the daemon never waits. |
| Daemon | Crash or kill | systemd restarts it after 2 s. Up to 60 s of pet changes, one history record, the step count and the VOC baseline are lost. The next start logs `previous run ended uncleanly`. |
| UI | Daemon unreachable | The screen shows "daemon offline" and the UI reconnects every 2 s. The outage is drawn as a gap in the graphs. |
| UI | Touch missing | Taps are disabled, the screen keeps updating, and touch is retried every 30 s. |
| UI | Display init fails, or the UI crashes | Exit 2 or a crash, and systemd restarts it after 2 s. |
| Pet state | Missing or corrupt | The daemon starts a new pet with default settings. |
| Pet state | Save fails | The pet carries on in RAM, and the save is retried at the next interval. |
| History | Torn record | It fails its CRC and is skipped, and appends resume after the highest valid sequence number. |
| History | Wrong size, or storage unusable | The file is recreated, or history is kept in RAM only. Storage is never fatal. |
| Power | Cut | On the next boot: the pet is at most 60 s old, at most one history record is lost, and the unclean exit is logged. |

---

## 4. Storage and data

| Data | Where | Rate | Retention | If power dies mid-write |
| --- | --- | --- | --- | --- |
| Live readings and JSON stream | RAM and socket | 1 Hz | One cycle | Lost; the UI draws a gap. |
| UI graph buffer | UI RAM, 600 samples per metric | 1 Hz | 10 min | Lost. |
| Heartbeat | `/dev/shm` (tmpfs) | mtime touched at 1 Hz | Until reboot | Recreated at start. |
| Pet state | `pet.state` (text: `health=`, the settings, `clean_exit=`) | Every 60 s, on a setting change, on exit | One file | The old file or the new one; at most 60 s of changes lost. |
| Minute history | `history.bin`, a preallocated ring | One 64 B record a minute, `fdatasync`ed | 48 h (2880 records, 184 KB) | A torn record fails its CRC and is skipped; at most one minute lost. |
| Cycle timings | `logs/daemon/cycles.csv` | 1 line/s, flushed each minute | Rotated at 64 MB | Up to a minute lost (evaluation data only). |
| Logs | journald | A few lines per fault | journald defaults | Up to 5 min lost; unclean exits are therefore detected from `pet.state`. |

**History record (64 B, little-endian).**

| Offset | Field |
| --- | --- |
| 0 | magic `"EKH1"` |
| 4 | `seq` u32 (monotonic across restarts) |
| 8 | `t` i64 (start of the minute, unix s) |
| 16 | means of `co2, temp_c, rh, voc, light, proximity, motion, db` (8 × f32, NaN = none) |
| 48 | `steps` u16, `health` u8, `state` u8, valid-sample count u8 |
| 53 | reserved |
| 60 | CRC-32 of bytes 0–59 |

Records are ordered by `seq`, not `t`, because the Pi has no RTC and its clock can jump back after an offline power cut. A jump of more than 2 minutes in `t` between records marks a power-off, which the Data screens draw as a dashed line.

---

## 5. Constraints and substitutions

| Area | Ideal | Actual | Cost |
| --- | --- | --- | --- |
| Power | Battery, fuel gauge, clean low-battery shutdown | USB supply | No portability or battery-life claims (R3). Every power loss is an unplanned cut, so correctness rests on §4. |
| Sound | Calibrated mic | SPH0645, `DB_OFFSET` from the datasheet | `db` is relative loudness. |
| Light | Lux sensor | APDS9960 raw count | Relative brightness only. |
| UV, pressure | UV sensor, BME680 | Not in the build | No UV or pressure features. |
| Time | RTC | `fake-hwclock`, no network | Timestamps are approximate, so history is ordered by `seq`. |
| Storage | Power-loss-protected SD | Consumer microSD | The checksums and atomic rename protect the app's files, but not the filesystem or the card. |
| Enclosure | Ventilated case | Bare boards | Pi heat can bias temperature and RH. Proximity and light depend on board placement. |

---

## 6. Evaluation

The method and results are in [EVALUATION.md](EVALUATION.md): latency under load, resource footprint, sample rate with drop accounting, fault injection, storage crash and power-cut recovery (D), and process kill recovery (E).

---

## 7. Ownership map

| Component | Owner |
| --- | --- |
| Daemon code | Navin |
| Hardware / UI & UX / Daemon fixes | Gideon |

---

## 8. AI-use plan

AI may be used for code and documentation, but not for any art shown on the device's screen. Thus, all UX/UI must be carefully vetted by my (Gideon's) testing. Transcripts must be submitted and logged. Agents are guided by comprehensive documentation and constrained by `CLAUDE.md`. 

---

## 9. Not implemented or not working (from rev 1)

- **Battery:** not fitted, so there is no low-battery shutdown and no 48-hour battery runtime test.
- **I2C bus recovery:** there is no clock-pulse recovery for a hung bus.
- **systemd watchdog:** `WatchdogSec=` with an `sd_notify` ping was not added. Stuck-loop detection relies on the heartbeat file and `make soakcheck`.
- **journald size cap:** the planned `SystemMaxUse=16M` drop-in was not added.
- **UI messages:** the "warming up" text for VOC, the malformed-line counter, and the "MAX_CLIENTS reached" log were dropped. The UI shows "no data" and skips malformed lines silently.
- **Faults not injected:** SCD40 CRC errors, a hung bus, mic overruns, SD corruption, UI-side faults, and mid-run sensor unplugging. Hot-plugging took the SD card offline, so recovery from losing a sensor mid-run is untested.
- **Hardware:** the UV and pressure sensors mentioned in `PROBLEM MEMO.md` were never added.
