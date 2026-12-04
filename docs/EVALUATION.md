# Evaluation guide

This guide covers each part of the final evaluation. For each part it explains:

- **why it matters**;
- **what to run**;
- **where the result lands**;
- **how to read it**;
- **how to talk about it** at the defense, including when the numbers look bad.

Every command runs on the Pi from the repository folder. Every result is a plain text or Markdown file under `logs/`.

## 0. Before you start

Build everything once:

```
make && make test && make tools
```

Run the steps in this order. The soak goes last, because the other experiments stop or kill the daemon and would spoil it.

| # | Step | Takes | Service state |
| --- | --- | --- | --- |
| 1 | Fault injection (§4) | ~10 min | **stopped** |
| 2 | Latency, idle vs loaded (§1) | ~22 min | running |
| 3 | Mechanism D: write policies and crash rounds (§5) | ~5 min | either |
| 4 | Mechanism D: real power cuts (§5) | ~5 min per cut | either |
| 5 | Mechanism E: kill rounds (§6) | ~10 min | running |
| 6 | 48 h soak: resources and domain metric (§2, §3) | 48 h | running, untouched |
| 7 | Snapshot of stored data (§3) | seconds | running |

## Words you will need

| Word | Plain meaning |
| --- | --- |
| **Distribution** | All the measurements, not just their average. The average hides the rare slow case, and the rare slow case is what breaks a real-time system. |
| **p50 (median, "typical")** | Half the measurements were faster than this. |
| **p99 ("bad case")** | 99 % were faster than this, so 1 in 100 was slower. |
| **Worst** | The single slowest measurement. One unlucky event can set it, so report it but don't build arguments on it alone. |
| **µs / ms** | Microsecond (a millionth of a second) / millisecond (a thousandth). 1 000 µs = 1 ms; 100 000 µs = 100 ms = 0.1 s. |
| **CDF plot** | A curve that rises from 0 to 1. At any x it shows the fraction of measurements at or below x. A curve further left is faster; a long flat tail to the right means rare slow cases. |
| **Jitter** | How late the daemon wakes up compared with when its timer said it should. |
| **CPU %** | The share of one processor core a program used. 1 % means it was busy 1 % of the time. |
| **RSS** | The memory (RAM) a process is actually holding, in kB. If it keeps rising over hours, the program is leaking memory. |
| **fsync / fdatasync** | Telling the OS "put this on the SD card now, and don't return until it's there". Slow, but it is the only way to be sure data survives a power cut. |
| **Torn record** | A record that was half-written when the power went out. A checksum (CRC) catches it, so it is skipped instead of being read as garbage. |
| **Atomic rename** | Write a new file beside the old one, then swap the name over in one step. After a crash you have either the old file or the new one, never a mix. |
| **SIGKILL (kill -9)** | Ending a process instantly, with no chance to clean up. It is the closest software gets to a crash. |
| **systemd** | The Linux service manager. It starts the daemon at boot and restarts it if it dies. |
| **Heartbeat** | A file the daemon touches every second. If it stops being touched, the daemon is stuck even though the process still exists. |

## The daemon's own measurements: `logs/daemon/cycles.csv`

Once a second the daemon (`enkakumond`) wakes, reads the sensors, updates the pet, sends a line to clients and touches the heartbeat. That is one **cycle**. Every cycle adds one line to `logs/daemon/cycles.csv`:

| Column | Meaning |
| --- | --- |
| `unix_ms` | When the cycle ran (milliseconds since 1970). |
| `missed` | Seconds skipped just before this one because the daemon was too late (normally 0). |
| `jitter_us` | Timer said "now" → the daemon actually started. |
| `detect_us` | Timer said "now" → all sensors have been read. This is **event → detection**. |
| `total_us` | The whole cycle. The design's budget is 100 000 µs (0.1 s). |
| `store_us` | Time to write one history record to the SD card and sync it. This is **sample → storage**. Empty on most lines, because a record is written once a minute. |
| `co2_ok` … `db_ok` | 1 if that sensor gave a valid reading this second, 0 if not. |

The latency and soak scripts summarise this file for you, so you never need to read it by hand.

---

## 1. Latency: idle vs loaded CPU

**Why it matters.** The product's main promise (R1) is that it monitors several sensors *consistently*, once a second. If other programs can delay the sensor reading, the data is no longer evenly spaced, and the VOC algorithm, which expects exactly 1 Hz, gets less accurate. Measuring both with the CPU idle and with the CPU fully busy shows whether the design's choices (a separate process for the UI, an absolute timer) actually protect the timing.

**Run** (with the service running):

```
tools/exp_latency.sh          # 600 s idle, then 600 s with every core busy
```

**Result:** `logs/latency/<time>/report.md`, plus `cdf-detect.svg` and the raw rows `idle.csv` / `loaded.csv`.

**How to read it.** There is one table per phase:

- **event → detection**: the main number. It is mostly the time the I2C sensors take to answer, so it sits close to a fixed value.
- **of which timer jitter**: the part caused by the OS waking the daemon late. This is the part that load should affect.
- **sample → storage**: the SD card write. There are only about 10 samples per phase (one a minute), so treat its p99 with caution.
- **whole cycle**: compare it with the 100 000 µs budget. The line underneath counts any cycles over budget and any skipped seconds.

In the CDF plot, the two curves sitting on top of each other means load made no difference. An orange (loaded) curve with a tail to the right means load caused occasional delays.

**How to discuss it.**

- *If loaded ≈ idle:* "Detection latency is dominated by the fixed I2C transaction time. CPU load adds only scheduling jitter, which stays well inside the 100 ms budget, so the 1 Hz cadence holds under load."
- *If loaded is clearly worse:* say how much the p99 grew, and that the daemon runs at default priority. Real-time priority (`SCHED_FIFO`) is the standard fix and was outside this project's chosen mechanisms. A slower p99 that is still under budget is still a pass; say so.
- Always mention that you report p50 and p99, not the mean, because the rare slow cycle is what matters.

## 2. Resource footprint: CPU and RSS per process

**Why it matters.** The Pi Zero 2 W is a very small computer, and the device is meant to run unattended for days (R3). Two things can quietly ruin that:

- a process that uses too much CPU, which drains a battery and slows everything else;
- a process whose memory grows forever (a leak), which eventually gets it killed.

Splitting the product into two processes (Mechanism E) also lets you show each process's cost separately.

**Run** (start it and leave the Pi alone for 48 h):

```
nohup tools/soak.sh 48 > /dev/null 2>&1 &
```

Every 5 s it records CPU and RSS for both services and the heartbeat's age. It writes the report when it finishes. You can also make a report part-way through with `tools/soak-report.sh logs/soak/<time>`.

**Result:** in `logs/soak/<time>/`:

- `summary.md`;
- four plots: `daemon-rss.svg`, `daemon-cpu.svg`, `ui-rss.svg`, `ui-cpu.svg`;
- the raw series `resources.csv`;
- `events.log`, which lists restarts and stale heartbeats (normally empty apart from the start and end lines).

**How to read it.**

- **CPU rows:** compare the p50 ("steady state") with the design targets: daemon < 5 % of one core, UI < 30 %. The first 10 minutes are left out as warm-up.
- **RSS rows and "Memory growth after warm-up":** a few kB of change is normal noise. Steady growth over the whole soak is a leak.
- **The RSS plots:** a flat line is healthy, and a line that keeps climbing is a leak.
- **Heartbeat age:** it should stay below 1 000–2 000 ms. Anything over 5 000 ms is logged as an event and means the daemon was stuck.

**How to discuss it.** Give the steady-state p50 CPU and RSS for each process, then the growth figure. For example: "the C daemon uses about X % of one core and Y kB; the Python UI costs about N times more, which is exactly why the time-critical work was kept out of it." If the UI's memory grows, say so honestly. The UI is Python and holds no graded mechanism, and the daemon is unaffected because it is a separate process. That is the point of Mechanism E.

## 3. Domain metric: sustained sample rate with drop accounting

**Why it matters.** This product lives or dies by **collecting a reading every second, from every sensor, for days**. A pet that reacts to the environment, and the 48-hour graphs, are only as good as that record. So the domain metric is: of all the seconds in the soak, how many produced a sample? And for each sensor, how many of those samples were valid?

**Run:** nothing extra. It comes from the soak (§2), which reads `cycles.csv` for the soak's time window. To also keep a readable copy of what the product *stored*, run this after the soak:

```
tools/collect.sh
```

**Result:**

- the **"Sample rate and drops"** table in the soak's `summary.md`;
- from `collect.sh`, in `logs/export/<time>/`:
  - `history.csv`: the stored 48 h minute history, one row per minute;
  - `history.txt`: a one-line summary of that history;
  - `journal.log`: both services' log lines.

**How to read it.**

- **Samples taken:** the percentage of seconds that produced a sample. Close to 100 % is the goal.
- **Skipped seconds:** the daemon was alive but too late. Each skip is also logged as `missed N timer ticks`.
- **Missing seconds:** the daemon was not running at all (a restart or a crash). Compare this with the restarts in `events.log`.
- **Valid … readings:** per-sensor reliability. VOC is always slightly below 100 %, because the sensor's algorithm reports nothing for its first 45 s after every start. That is expected; say so.
- **`history.txt`:**
  - *N valid records, 0 torn*: what was stored is intact.
  - *time skips*: the device was off.
  - *minutes with a full 60 samples*: storage-side proof of the same sample rate.

**How to discuss it.** "Over 48 h the daemon took X % of the expected samples. The Y missing seconds are all explained by Z (restarts / test kills), and no sensor was invalid for longer than its retry period." Every drop is *accounted for*, which is the point: you can say why each one happened. Unexplained drops belong in the limitations section.

## 4. Fault injection

**Why it matters.** The design document (§3) promises what happens when each part fails: a sensor unplugged, a corrupt file, a stuck client, a crash. This step proves each promise by causing the failure on purpose and keeping the log line that shows the system noticed it and coped. Examiners want *evidence*, not claims.

**Run:**

```
sudo systemctl stop enkakumon        # the test daemon needs the microphone
tools/faultinject.sh
sudo systemctl start enkakumon
```

Leave out `--manual`. It adds two cases, M1 and M2, that have you pull and reconnect the sensor cable and the microphone wiring while the Pi is on. On the bare board this once took the SD card offline (I/O errors until a power cycle; a supply dip is suspected). The report lists both cases under "Not injected" with that reason.

**Result:** `logs/faults/<time>/report.md`, with each case's full log in `cases/<ID>.log`.

**How to read it.**

- The top line gives "N of M cases passed".
- The table maps each case to a row of the design's failure table.
- Each case then has its own section with four parts: **Injected** (what was done), **Expected** (what the design doc promised), **Observed** (what actually happened) and the log excerpt.
- Lines with `# harness:` are the test script's own actions. Every other line is the daemon's own output, timestamped.
- The "Not injected" list says honestly which failures were not tested, and why.

**How to discuss it.** Pick three or four cases that matter most and paste their excerpts:

- **A6** (crash, then restart detects it);
- **A12** (a stuck client is dropped without delaying anyone else);
- **A16** (a torn record is skipped);
- **A11** (a wedged daemon is caught by the heartbeat, even though its process still exists).

For each, say what you injected, what the system did, and point at the log line. If a case FAILs, don't hide it. Say what was expected, what happened instead, and whether it is a bug or a wrong expectation. Then list it under limitations.

## 5. Mechanism D: custom storage layer

**Why it matters.** The memo's biggest risk (R4) is *the battery dying*. Power can vanish in the middle of a write. The storage layer makes two choices to survive that:

- **History:** each minute's record is written and immediately synced to the SD card, with a checksum so a half-written record is detected.
- **Pet state:** saved by writing a new file and atomically renaming it over the old one.

These experiments show that the choices are *worth their cost* (comparison) and that they *actually work* (crash and power cut).

### 5a. Write batching and fsync discipline (comparison)

```
tools/exp_d.sh policies
```

**Result:** `logs/mechD/<time>-policies/policies.md`. It compares five ways of writing the same data on this SD card:

| Policy | What it is |
| --- | --- |
| history: sync every record **(built)** | write, then wait for the SD card, each minute |
| history: sync every 60 records | batch: wait for the card only once an hour |
| history: never sync | leave it to the OS, which writes out within about 30 s |
| pet: temp + fsync + rename **(built)** | atomic save |
| pet: overwrite in place | just rewrite the file |

**How to read it.** The p50/p99/worst columns give how long one write takes. The last column, "A power cut can lose", gives the price of each policy:

- Syncing every record is slower per write, but a cut loses at most the record being written.
- Batching can lose up to an hour; never syncing, about the last 30 s.
- Overwriting the pet file can leave it empty or stale.

**How to discuss it.** "Syncing every record costs about X ms once a minute. That is a tiny fraction of a minute, so the speed gained by batching buys nothing this product needs, while it would put up to an hour of history at risk. At one write a minute, durability is almost free." For the pet: overwriting in place is faster, but a cut mid-write can leave a corrupt file and the pet would be reset, which is exactly the experience the UX doc forbids.

### 5b. Recovery after a crash mid-write

```
tools/exp_d.sh crash          # 50 rounds
```

**Result:** `logs/mechD/<time>-crash/crash.md`. A writer is killed instantly at random moments, then the files are checked. The line "**N of M rounds passed; T torn record(s)**" is the headline, followed by one row per round.

### 5c. Recovery after a real power cut

From **another computer**, start a writer on the Pi and watch its acknowledgements ("ack N" = record N is safely on the card):

```
ssh pi 'cd ~/enkakumon && tools/exp_d.sh powercut-write' | tee acks.txt
```

Pull the Pi's power cable while it is printing. Plug it back in, then on the Pi:

```
tools/exp_d.sh powercut-verify $(tail -n 1 acks.txt | awk '{ print $2 }')
```

Repeat about 20 times. Each cut adds a row to `logs/mechD/powercut.csv`, with columns `last_ack, highest_on_disk, torn, missing, pet_ok, verdict`.

**How to read it.**

- **PASS** means nothing the writer *acknowledged* was lost, and the pet file still loads.
- **`torn`** may be 1. The record being written at the moment of the cut is allowed to be torn, as long as it is detected and skipped.
- **`missing`** must be 0.

**How to discuss 5b and 5c together.** "In N crashes and M real power cuts, no acknowledged record was ever lost and the pet file always loaded. At most one record per cut was torn, and the checksum caught it every time." That sentence closes the loop on R4. If a round failed, show its row and explain it. A failure here is a real finding about the SD card or the code, and it is worth more than a perfect table.

## 6. Mechanism E: multi-process architecture

**Why it matters.** The product is split into separate processes: the C daemon does the sensing, the Python UI draws, and systemd supervises both. The claim is that when one part dies, the rest *degrades* (shows an outage) instead of collapsing, the failure is *logged*, and the system *recovers* by itself. This experiment kills the daemon at random moments to test that claim.

**Run** (service running; asks for your sudo password once):

```
tools/exp_e.sh            # 10 kills, 20-60 s apart
```

**Result:** `logs/mechE/<time>/report.md` and `rounds.csv`, plus the journal around each kill in `journal/round-N.log`.

**How to read it.**

- **kill → systemd restarted it:** how fast supervision brought the daemon back. The target is under 3 s; systemd waits 2 s on purpose.
- **kill → client gets data again:** the outage as seen by a program using the daemon. This is what the UI experiences.
- **seconds of data missed:** the gap in the 1 Hz record.
- **Pet health before → after:** whether the pet's state survived. It should be equal, or differ by at most one step.
- **Unclean exit logged:** whether the restarted daemon noticed and logged that the last run did not end cleanly. It should say *yes* every time.
- **The journal excerpt:** the full story in the system's own words. `Main process exited, code=killed`, then `Scheduled restart job`, then `previous run ended uncleanly`.

**How to discuss it.** "Killing the sensing process at random cost about X s of data each time. The UI stayed up and showed 'daemon offline', systemd restarted the daemon in Y ms, the restart logged the crash, and the pet's state was preserved from disk." Mention what is lost by design: up to one minute of history being averaged, the step counter, and the VOC warm-up. Then contrast with a single-process design, where the same crash would also have taken down the screen. Fault cases A12 and A13 (§4) are the second half of the isolation story. A stuck or extra client cannot delay the daemon or other clients.

## 7. Limitations

State these plainly. They come from the design's constraints (DESIGN §5) and from how the measurements were taken.

**From the build (DESIGN §5)**

- **No battery.** The device runs on USB power. Battery life and portability (R3) are not measured. Battery death was *simulated* by pulling the plug (§5c).
- **Consumer microSD.** There is no power-loss protection. The checksum and atomic rename protect the app's files, but not the filesystem or the card's own controller.
- **No real-time clock.** After an offline power cut the clock can jump. History is ordered by sequence number for this reason, and its timestamps are approximate.
- **Uncalibrated sensors.** Sound (`db`) is relative loudness until calibrated against a meter. Light is a raw count, not lux. UV and pressure sensors are not in the build.
- **Bare boards.** There is no enclosure yet. Pi heat can bias the CO₂ sensor's temperature and humidity readings.

**From the measurements**

- **Latency is measured inside the daemon.** "Event → detection" runs from the scheduled tick to the sensors being read, measured on the daemon's own clock. It is not from a physical event (like a clap) to the screen. The Python UI's own delay is not measured.
- **Few storage samples.** "Sample → storage" has only one sample per minute. Its p99 rests on few points.
- **Default scheduling only.** Load was one busy loop per core at the daemon's priority. Heavier or I/O-bound load, and real-time priority, were not tried.
- **Coarse soak sampling.** CPU and RSS are sampled every 5 s. Short spikes between samples are not seen.
- **Logs can lose their tail.** `cycles.csv` is flushed once a minute and the system journal every 5 min. A power cut can lose that much of the *logs*, which is why unclean shutdowns are detected from `pet.state` instead.
- **Faults not injected:** SCD40 checksum errors, a hung I2C bus, microphone overruns, SD card corruption, and every UI-side fault (listed in each fault report with the reason).
- **Hot-plugging is unsafe, so mid-run recovery is untested.** Pulling and reconnecting the sensor cable while the Pi was on took the SD card offline until a power cycle (a supply dip is suspected). The unplug cases (M1, M2) were therefore not run. A8 and A9 show that the daemon keeps running when the I2C bus or the microphone is missing at startup. They do not show that it picks a sensor up again after losing it mid-run.
- **The power-cut writer is a test program.** It uses the daemon's exact record format and save code, but it is not the running daemon itself.

**How to discuss it.** For each limitation, say what it would take to remove it: a battery and fuel gauge, an industrial SD card, an RTC module, a calibrated reference meter, or an external timing capture. Naming the fix shows you understand the gap rather than hiding it.
