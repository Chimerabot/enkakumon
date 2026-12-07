# enkakumon - Evaluation

CS370 term project - Gideon Rank & Navin Mani - Dec 2026

All measurements were taken on the Pi Zero 2 W, running the installed services on USB power (from a Wii in Gideon's apartment's living room, which is kind of funny). Raw data is under `logs/` (submitted alongside the repo):

- `logs/soak/20261204-024554/`: the 48 h soak (Dec 4 02:45 to Dec 6 02:45), with CPU, RSS and heartbeat age sampled every 5 s.
- `logs/export/20261206-024605/`: the stored 48 h minute history (`history.csv`) and the services' journal since boot, which includes 10 daemon kill rounds run just before the soak.
- `logs/export/20261206-192224/`: a second history export, 17 h later.
- `logs/latency/20261204-021401/`, `logs/faults/20261204-020939/`, `logs/mechD/` and `logs/mechE/20261204-023542/`: the experiment reports, all run on Dec 4 before the soak.
- `logs/daemon/cycles.csv`: the daemon's timing line for every cycle, from Dec 4 to Dec 7.

The tools that produce these files are in `tools/`. The columns of `cycles.csv` are `unix_ms, missed, jitter_us, detect_us, total_us, store_us, co2_ok, voc_ok, light_ok, motion_ok, db_ok`. Here, *detect* is the time from the scheduled tick to all sensors read, and *store* is one history write plus `fdatasync`.

---

## 1. Latency: idle vs loaded CPU

**Claim (DESIGN §1):** each 1 s cycle finishes within 100 ms, and an absolute `timerfd` keeps the SGP40 fed at exactly 1 Hz, even when the CPU is busy. The process split keeps UI work off the sensing path.

**Method:** `tools/exp_latency.sh` runs 600 s idle, then 600 s with one busy loop per core at default priority. The daemon's own `cycles.csv` gives *event → detection* (`detect_us`), the timer jitter within it, *sample → storage* (`store_us`, one sample a minute) and the whole cycle (`total_us`).

All times are in ms.

| Phase (cycles) | event → detection p50 / p99 / max | timer jitter p50 / p99 / max | whole cycle p50 / p99 / max | sample → storage p50 / p99 / max | over 100 ms |
| --- | --- | --- | --- | --- | --- |
| Idle (600) | 40.0 / 45.7 / 46.7 | 0.06 / 0.12 / 0.15 | 40.1 / 47.5 / 54.1 | 1.3 / 4.4 / 4.4 (n = 10) | 0 |
| Loaded (600) | 36.8 / 43.3 / 45.2 | 0.05 / 0.06 / 0.10 | 36.9 / 48.3 / 54.9 | 1.2 / 4.4 / 4.4 (n = 10) | 0 |
| 48 h soak (172 797) | 36.7 / 43.2 / 48.4 | 0.04 / 0.12 / 6.1 | 36.8 / 47.6 / 87.1 | 1.2 / 5.5 / 15.9 (n = 2880) | 0 |

![event to detection CDF, idle vs loaded](../logs/latency/20261204-021401/cdf-detect.svg)

- Every cycle in all three runs finished within the 100 ms budget, with 0 skipped seconds. The worst cycle in 48 h took 87 ms.
- Detection time is almost entirely the I2C transactions (about 37–40 ms). Timer jitter is well under 1 ms, so the absolute `timerfd` schedule holds.
- CPU load did not slow detection: the loaded p50 was about 3 ms *faster* than idle.
- The idle and loaded storage rows have only 10 samples each. The soak's 2880 samples give a more trustworthy p99 (5.5 ms).

Load making cycles slightly faster is one item that remains somewhat confusing. One possibility is that the CPU frequency governor is holding the clock at maximum under load, so I2C sensor chain handling runs faster.

---

## 2. Resource footprint

**Method:** `tools/soak.sh 48` sampled each service's CPU (% of one core) and RSS every 5 s for 48 h. Steady state excludes the first 10 minutes.

| Process | CPU p50 / p99 / max | RSS p50 / p99 / max | RSS growth after warm-up |
| --- | --- | --- | --- |
| `enkakumond` (C) | 1.73 / 2.50 / 2.70 % | 3172 / 3172 / 3172 kB | +8 kB (3164 → 3172) |
| `enkakumon-ui` (Python) | 1.54 / 5.20 / 10.35 % | 38 912 / 41 420 / 41 436 kB | −4584 kB (41 304 → 36 720) |

| | |
| --- | --- |
| ![daemon CPU](../logs/soak/20261204-024554/daemon-cpu.svg) | ![daemon RSS](../logs/soak/20261204-024554/daemon-rss.svg) |
| ![UI CPU](../logs/soak/20261204-024554/ui-cpu.svg) | ![UI RSS](../logs/soak/20261204-024554/ui-rss.svg) |

- Both processes stayed far below their targets (daemon < 5 %, UI < 30 %).
- The daemon's memory was flat: one 8 kB page was added early on, and nothing after that. Its 3 MB RSS holds the whole 48 h history in RAM (2880 × 64 B).
- The UI uses about 12× the daemon's memory. Its RSS wanders by a few MB, which looks like Python allocator noise rather than a leak, since it ended lower than it started.
- The soak's `events.log` recorded **no restarts and no stale heartbeat**.

Note: some heartbeat-age samples are slightly negative (as low as −21 ms). The file's mtime and the sampler's clock reading are not taken atomically, so these are an artifact of measurement, not a fault.

The CPU spikes visible on the above `enkakumon-ui` graph were times when Gideon turned on the device and checked its data collection, usually only for about a minute at a time. In sleep mode, nothing is drawn, so the UI's CPU usage is minimal and remains fairly constant. When actively using the device it has to animate many different UI features, spiking CPU usage.

Though the device does not yet run on battery power, this could potentially be a concern if it were. It is possible that reaching a 48-hour runtime would not be possible with the high CPU usage that active interaction incurs.

---

## 3. Domain metric: sustained sample rate with drop accounting

The product lives or dies by taking **a reading every second, from every sensor, for days**. Both the pet's health and the 48 h graphs depend on that record.

| Measure (48 h soak) | Value |
| --- | ---: |
| Seconds in the soak | 172 797 |
| Samples taken | 172 797 (**100 %**) |
| Skipped seconds (daemon alive but late) | 0 |
| Missing seconds (no sample) | 0 |
| Valid CO2 / VOC / light / motion / sound readings | 100.00 % each |

**What was stored:** `histdump` on the exported `history.bin` reported 2880 valid records, 0 torn, 0 empty slots, and 0 time skips. All **2880 of 2880 minutes had a full 60 samples**, and the second export 17 h later reported the same. The stored record therefore matches the live one.

**What was measured:** over the soak, CO2 ranged 406–1429 ppm (median 522), temperature 23.9–28.1 °C, VOC index 52–499 (median 116), and sound 48.6–70.0 dB. Health fell as low as 8 (Dec 5 03:52) and recovered to 100. It changed only in ±1 steps (160 down, 160 up), so no surprise was completed or failed during the soak. The light level never fell below the sleep threshold, so the pet never slept.

The soak's own `summary.md` reports 172 788 samples (99.995 %) and 9 missing seconds. Those 9 seconds are a reporting artifact. The daemon flushes `cycles.csv` once a minute, and the report was written the moment the soak ended, before the final seconds had been flushed. The complete `cycles.csv` copied afterwards has every second of the window, with no gaps in `unix_ms`.

Events were turned off for this run, since they're mostly an extra feature for user interaction and not integral to the actually useful environmental data collection. Pet health fell quite low, however, and this is mostly due to unusually high VOC on one day of the soak, likely caused by some activity in Gideon's apartment (though he's honestly not quite sure what that might have been).

---

## 4. Fault injection

`tools/faultinject.sh` runs each failure from DESIGN §3 against a test daemon and records what was injected, what was expected, what was observed, and the log excerpt.

**Result: 19 of 19 cases passed** (`logs/faults/20261204-020939/report.md`; each case's full log is in `cases/`). The daemon was stopped for this run, which is the clean stop at 02:09:38 in the journal.

| Case | DESIGN §3 row | Injected | Observed | Verdict |
| --- | --- | --- | --- | --- |
| A1, A2 | Config | Bad value; missing file | Exit 1 with file, line and key (`test.conf:68: bad value for RETRY_S: 'x'`); `cannot open` | PASS |
| A3 | Heartbeat | Heartbeat path not writable | Exit 2 with a heartbeat log line | PASS |
| A4, A5 | Socket path | Second daemon; path is a regular file | Second daemon exits 2, first keeps running; exit 2 and the file is left intact | PASS |
| A6 | Daemon crash | SIGKILL, then restart | `previous run ended uncleanly`; client receives lines again | PASS |
| A7 | Clean stop | SIGTERM | Exit 0, `clean_exit=1`, socket removed | PASS |
| A8 | I2C bus missing | `I2C_DEV = /dev/i2c-99` | Keeps running; I2C values `--`; one log line in 2 retries; `db` still read | PASS |
| A9 | Mic missing | `MIC_NAME = no-such-card` | Keeps running; `db` `--`; one log line; I2C values unaffected | PASS |
| A10 | Cycle overrun | SIGSTOP 3 s | `missed 2 timer ticks`; still running | PASS |
| A11 | Stuck main loop | SIGSTOP 8 s | Heartbeat 7.6 s old while stopped; 0.6 s old 2 s after resuming | PASS |
| A12 | Slow IPC client | A client that floods history requests and never reads | Dropped (`send would block`); the healthy client's largest gap was 1003 ms | PASS |
| A13 | Too many clients | `MAX_CLIENTS = 1` | Refusal logged; first client 8 lines, second 0 | PASS |
| A14, A15 | Pet state | Corrupt file; save into a missing directory | `corrupt, starting a new pet`, file rewritten; keeps running, save failure logged | PASS |
| A16–A18 | History | Torn record; truncated file; missing directory | `skipped 1 torn record(s)`; recreated at 184 320 B; `history kept in RAM` | PASS |
| A20 | SGP40 warm-up | Cold start | First `voc` after 47 s | PASS |

**Excerpts** (`# harness:` lines are the test script's actions; all other lines are the daemon's):

```
A11  wedged daemon caught by the heartbeat
02:11:40.680 # harness: SIGSTOP
02:11:48.209 # harness: heartbeat age while stopped: 7602 ms
02:11:48.217 # harness: SIGCONT
02:11:48.225 enkakumond: missed 6 timer ticks
02:11:50.246 # harness: heartbeat age 2 s after SIGCONT: 635 ms

A12  stalled client dropped without delaying the healthy one
02:12:29.244 enkakumond: ipc: dropped client in slot 1: send would block (slow reader)
02:12:29.244 # harness: probe stall: dropped by the daemon after 35916 ms
02:12:32.280 # harness: healthy client: 41 lines, largest gap 1003 ms

A16  torn history record detected and skipped
02:12:55.403 # harness: flipped byte 20 of slot 0
02:12:55.419 # harness: start enkakumond  test.conf
02:12:55.439 enkakumond: history: skipped 1 torn record(s) (power loss?)
02:12:55.447 enkakumond: running (conf .../test.conf, socket .../sock)
```

In A12, the stalled client was dropped only after 36 s. A send blocks only once the socket's kernel buffer is full, and that takes a while to fill. Meanwhile the healthy client never waited more than 1003 ms for a line, so the delay cost the daemon nothing.

**Not injected:** SCD40 CRC errors, a hung I2C bus, mic overruns, SD corruption, and UI-side faults. An earlier run (`logs/faults/20261204-015459/`) included the manual case M1, pulling and reconnecting the I2C cable mid-run. It ended with the SD card offline: `cases/M1.log` shows the I2C values as `--`, then ends in null bytes where the card stopped accepting writes (see §6).

---

## 5. Mechanism experiments

### Mechanism E: multi-process architecture (kill recovery)

**Method:** `tools/exp_e.sh` sent SIGKILL to the installed daemon (`systemctl kill -s KILL`) 10 times, 20–70 s apart (Dec 4 02:36–02:44). A C test client and the UI stayed connected throughout. The report is in `logs/mechE/20261204-023542/`; the UI's reconnect times come from the journal.

| kill → … (10 rounds) | p50 | worst |
| --- | --- | --- |
| systemd restarted the daemon | 2.24 s | 2.26 s |
| test client receives data again | 3.27 s | 3.31 s |
| UI reconnected (journal) | 4.15 s | 4.18 s |
| seconds of data missed | 3 | 3 |
| pet health before → after | 100 → 100 in all 10 rounds | |

The restart logged `previous run ended uncleanly` 10 times out of 10, and the UI process (PID 562) stayed up through all 10 kills. One round from the journal:

```
02:36:16.504 systemd: enkakumon.service: Sent signal SIGKILL to main process 4643 (enkakumond)
02:36:16.506 python[562]: enkakumon-ui: daemon disconnected
02:36:16.511 systemd: enkakumon.service: Main process exited, code=killed, status=9/KILL
02:36:18.554 systemd: enkakumon.service: Scheduled restart job, restart counter is at 1.
02:36:18.612 enkakumond[4999]: enkakumond: previous run ended uncleanly (crash, kill or power loss)
02:36:18.630 enkakumond[4999]: enkakumond: running (conf ..., socket /tmp/enkakumon.sock)
02:36:20.647 python[562]: enkakumon-ui: connected to /tmp/enkakumon.sock
```

**Conclusion:** the restart time is almost entirely systemd's deliberate `RestartSec=2`, and the daemon itself is ready about 70 ms after exec. A client that reconnects promptly loses 3 s of data. The UI waits up to its 2 s reconnect interval, so a crash costs it about 4 s, while the display stays up and shows "daemon offline". The pet's state came back from disk intact every time. In a single-process design, the same crash would have taken the screen down with it.

Though it might be arguable that `RestartSec` or the UI's retry interval should be shorter, nothing is meaningfully lost in terms of timing. The minute being averaged, the step count, the VOC warm-up, etc. do not create concerns in terms of timing either. Especially from the user's perspective, the device is always quick to respond to input, and data collection remains constant and up-to-date.

### Mechanism D: custom storage layer

**5a. Write policy comparison** (`tools/exp_d.sh policies`, `logs/mechD/20261204-023512-policies/`). Each policy made 600 saves of the same data on this SD card.

| Policy | Time per save p50 / p99 / max | A power cut can lose |
| --- | --- | --- |
| History: `fdatasync` every record **(built)** | 0.73 / 4.1 / 46.2 ms | The record being written |
| History: sync every 60 records | 0.006 / 3.3 / 6.5 ms | Up to 60 records (1 h) |
| History: never sync | 0.006 / 0.016 / 0.063 ms | About 30 s (kernel writeback) |
| Pet: temp + `fsync` + `rename` **(built)** | 9.8 / 12.7 / 39.5 ms | Nothing; the old file survives |
| Pet: overwrite in place, no sync | 0.83 / 4.2 / 4.4 ms | The whole pet (file empty or stale) |

The built policies are 100–1000× slower per save than the unsafe ones. That still comes to about 1 ms a minute for history and about 10 ms a minute for the pet, so the absolute cost is negligible. The 46 ms worst case still fits inside the 100 ms cycle budget, and the 48 h soak's worst real history write was 15.9 ms (§1).

**5b. Crash mid-write** (`exp_d.sh crash`, `logs/mechD/20261204-023519-crash/`): a writer using the daemon's save code was SIGKILLed at a random moment, 29–990 ms into each round. **50 of 50 rounds passed, with 0 torn records.** Every confirmed save was on disk, and `pet.state` loaded every time.

**5c. Real power cuts** (`exp_d.sh powercut-*`): not run; there is no `powercut.csv` (see §6).

**Supporting evidence from the soak:** across 2880 records, each written and synced once a minute for 48 h, the history had 0 torn records and 0 lost minutes. The 10 SIGKILLs of the live daemon left `pet.state` loadable every time, with health unchanged (Mechanism E above).

Per-record sync cost is negligible at one per minute. Additionally, in the final version, no logs were lost when powering off (though issues with this existed at times during implementation).

---

## 6. Limitations

**From the build (DESIGN §5):**

- **No battery.** The device ran on USB power, so battery life and portability (R3) are not measured. Battery death was approximated by crash tests rather than recorded power cuts (§5, Mechanism D), and the 48 h battery target is unverified. This could probably be solved by using a USB fuel gauge to select a suitable battery, though some initial research showed that a battery pack suitable for powering the Pi may be rather too large.
- **Consumer microSD.** The CRC and atomic rename protect the app's files, but not the filesystem or the card's controller. Manual fault injection (unplugging the I2C chain, for example) caused a power surge that briefly killed the microSD, something that is impossible to solve with software alone.
- **No RTC.** The clock can jump after an offline power cut, so history is ordered by sequence number and its timestamps are approximate. Sometimes, gaps show up in the graphs in UI.
- **Uncalibrated sensors.** `db` is relative loudness (`DB_OFFSET` comes from the datasheet), and light is a raw count. Sensor accuracy against ground truth was not measured, so the pet's thresholds are not validated against real hazard levels. Sometimes the pet measures hazardous levels of VOC or CO2 and it's hard to figure out exactly why, even if it can be fun to guess.
- **Bare boards.** Pi heat can bias temperature and RH. Temperature read 24–28 °C indoors, and `TEMP_OFFSET_C` is 0. Despite this, general trends in local temperature changes are still visible.

**From the measurements:**

- **Latency is measured inside the daemon.** It runs from the scheduled tick to the sensors being read, not from a physical event to the screen. The UI's own delay is not measured (though it is negligible).
- **Storage timing has few samples**, one a minute.
- **Load was CPU-only, at default priority.** I/O-bound load and real-time scheduling were not tried.
- **The soak samples every 5 s**, so shorter CPU spikes are missed.
- **The soak saw a narrow range of conditions:** one room, the device never moved (0 steps), and it was never dark enough to sleep. The walk task and sleep were not exercised over the long run.
- **Logs can lose their tail on a power cut:** up to 1 min of `cycles.csv` and 5 min of journal. This is why unclean exits are detected from `pet.state`.
- **Faults not injected:** SCD40 CRC errors, a hung I2C bus, mic overruns, SD corruption, and UI-side faults. 
- **Hot-plugging is unsafe:** pulling the sensor cable while the Pi was on took the SD card offline until a power cycle, so recovery from losing a sensor mid-run is untested. Only a sensor missing at startup is covered (A8, A9).
- **No recorded power-cut experiment.** Durability is shown by SIGKILL (50 writer rounds and 10 kills of the live daemon) and by the soak, not by measured power cuts. A kill leaves the kernel's page cache intact, while a power cut does not. The crash writer is also a test program that uses the daemon's save code, not the running daemon itself.
