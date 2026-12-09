"""
main.py — enkakumon touchscreen UI (docs/enkakumon ux.md): the Pet and Data
sides, fed by the daemon's JSON lines.

Usage: python src/ui/main.py [conf]   (run at boot by enkakumon-ui.service)

One loop, no threads: select() waits up to POLL_S for a line from the daemon
and touch is polled between waits. The bottom buttons switch Pet / Data. On
Data, the top-left button cycles the screen (four metrics, then "other") and
the top-right one the period. The 10-minute view is drawn from the live
lines; longer periods are asked of the daemon ("history <minutes>") and
refreshed each minute. On Pet, a tap is sent to the daemon (it hatches a new
pet if this one is dead), except on the settings button at the top right and
the status icon at the top left, which starts a random surprise now.
A tap on a setting sends "set <name> <value>"; the daemon stores the
settings and echoes them in every line. Any health change shows on the
health bar for HEALTH_FLASH_S. While the UI is off the Pet screen it sends
"hold 1", so no surprise starts; "hold 0" when it returns.

Surprises: when one starts, a random line is picked from its block of
assets/dialogue.txt (music, color, walk, then talk while the status icon is
green, else talk while unwell) and kept until it ends. If the voice setting
is on, espeak-ng speaks it through aplay on the speaker (SPEECH_* keys); while it speaks, the pet
alternates with its speaking frame every SPEAK_S. Speech stops when the
surprise ends or voice is turned off. Any health loss outside a surprise
shows and speaks a hurt line (the last block) for HEALTH_FLASH_S.

Screen sleep (if the screen_sleep setting is on): after SCREEN_SLEEP_S
without motion (SCREEN_MOTION_MIN, m/s^2 beyond 1 g) or a tap, the panel is turned
off and nothing is drawn or asked for. Motion or a tap wakes it; that tap
does nothing else.

Acceptance tests (on the Pi):
  the Pet side shows on start; buttons respond in under 1 s; tapping the
  status icon starts a surprise; the CO2 graph
  fills over time; the 1 h to 48 h periods show stored history, with a
  dashed grey line where the device was off; the settings button opens settings and each row
  changes within 1 s and survives a reboot; with voice on, a surprise is
  spoken through the speaker and the pet animates only while it speaks; with screen sleep on, 5 min of
  stillness turns the screen off and a shake or tap wakes it; restarting the daemon shows
  "daemon offline", then recovers with the outage drawn as a gap; SIGTERM
  blanks the screen and exits 0 (1 = config error, 2 = display init failed).
"""
import collections
import json
import os
import random
import re
import select
import signal
import socket
import subprocess
import sys
import time

import conf as confmod
import display as ui

# Graph screens: (title, JSON key, unit, config key of the warn level, name color)
METRICS = (
    ("CO₂", "co2", "ppm", "PET_CO2_MAX", ui.BLUE),
    ("Temperature", "temp_c", "C", "PET_TEMP_MAX", ui.DARK_RED),
    ("Air quality", "voc", "index", "PET_VOC_MAX", ui.GREEN),
    ("Noise", "db", "dB SPL", "PET_DB_MAX", ui.PURPLE),
)
OTHER = len(METRICS)  # the last Data screen
PERIODS = ((10, "10m"), (60, "1h"), (720, "12h"), (1440, "24h"), (2880, "48h"))
LIVE = 600          # 10 minutes of 1 Hz samples
RETRY_S = 2.0       # reconnect interval while the daemon is unreachable
POLL_S = 0.05       # select timeout = touch polling interval
GAP_S = 2.5         # a longer silence is recorded as missing samples
REFRESH_S = 60.0    # history gains one record a minute
ASK_AGAIN_S = 5.0   # re-ask if a history request got no answer
HEALTH_FLASH_S = 5.0
SCREEN_SLEEP_S = 300.0
EVENT_MINS = (1, 5, 10)  # the interval setting's choices
SPEAK_S = 0.25
DIALOGUE_PATH = os.path.join(ui.ASSETS, "dialogue.txt")
DIALOGUE = {"music": 0, "red": 1, "green": 1, "blue": 1, "walk": 2, "talk": 3}  # talk: 4 if unwell
HURT, DIALOGUE_BLOCKS = 5, 6


def log(msg):
    print(f"enkakumon-ui: {msg}", file=sys.stderr, flush=True)


def number(v):
    return v if isinstance(v, (int, float)) and not isinstance(v, bool) else None


class Voice:
    """espeak-ng piped to aplay on SPEECH_DEVICE, in the background, one line
    at a time; failures are logged once. speaking() lasts as long as playback."""

    def __init__(self, conf):
        self._speak = ["espeak-ng", "--stdout", "-v", str(conf.get("SPEECH_VOICE", "en+robosoft")),
                       "-p", str(conf.get("SPEECH_PITCH", 30)),
                       "-s", str(conf.get("SPEECH_RATE", 140)),
                       "-a", str(conf.get("SPEECH_VOLUME", 40))]
        self._play = ["aplay", "-q", "-D",
                      str(conf.get("SPEECH_DEVICE", "plughw:CARD=Headphones,DEV=0"))]
        self._procs = []  # [espeak-ng, aplay]
        self._logged = False

    def _fail(self, msg):
        if not self._logged:
            log(f"voice: {msg}")
            self._logged = True

    def say(self, text):
        self.stop()
        try:
            speak = subprocess.Popen(self._speak, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
            self._procs.append(speak)
            self._procs.append(subprocess.Popen(self._play, stdin=speak.stdout,
                                                stdout=subprocess.DEVNULL))
            speak.stdout.close()  # aplay holds the read end
            speak.stdin.write(text.encode())
            speak.stdin.close()
        except OSError as e:
            self._fail(e)
            self.stop()

    def speaking(self):
        if not self._procs:
            return False
        if self._procs[-1].poll() is None:
            return True
        for p in self._procs:
            try:
                rc = p.wait(1)
            except subprocess.TimeoutExpired:
                p.kill()
                rc = p.wait()
            if rc > 0:
                self._fail(f"{p.args[0]} exited {rc}")
        self._procs = []
        return False

    def stop(self):
        for p in self._procs:
            if p.poll() is None:
                p.terminate()
                try:
                    p.wait(1)
                except subprocess.TimeoutExpired:
                    p.kill()
                    p.wait()
        self._procs = []


class DaemonClient:
    """Non-blocking connection to the daemon's Unix socket."""

    def __init__(self, path):
        self.path, self.sock, self._buf = path, None, b""

    def connect(self):
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.setblocking(False)
        try:
            s.connect(self.path)
        except OSError:
            s.close()
            return False
        self.sock, self._buf = s, b""
        return True

    def close(self):
        if self.sock is not None:
            self.sock.close()
            self.sock = None

    def read_lines(self):
        """Complete lines received so far, or None if the daemon went away."""
        while True:
            try:
                chunk = self.sock.recv(16384)
            except (BlockingIOError, InterruptedError):
                break
            except OSError:
                return None
            if not chunk:
                return None
            self._buf += chunk
        *lines, self._buf = self._buf.split(b"\n")
        return lines

    def send(self, text):
        try:
            self.sock.send(text.encode())
        except OSError:
            pass  # a lost tap or request is harmless; read_lines notices a disconnect


def recent_steps(counts):
    """Steps in the live window; the counter can restart at 0 but never counts down."""
    total, last = 0, None
    for c in counts:
        if c is not None:
            if last is not None and c > last:
                total += c - last
            last = c
    return total


def pet_status(latest, conf):
    """Worst reading: 0 good, 1 above warn, 2 above 1.5x warn; None if none."""
    levels = [2 if v > 1.5 * conf[warn_key] else 1 if v > conf[warn_key] else 0
              for _, key, _, warn_key, _ in METRICS
              if (v := number(latest.get(key))) is not None]
    return max(levels) if levels else None


def load_dialogue(path):
    """The blocks of lines in path (blank-line separated), or None."""
    try:
        with open(path, encoding="utf-8") as f:
            text = f.read()
    except OSError as e:
        log(f"dialogue: {e}")
        return None
    blocks = [[s.strip() for s in b.splitlines() if s.strip()]
              for b in re.split(r"\n\s*\n", text.replace("\r", "").strip())]
    if len(blocks) != DIALOGUE_BLOCKS:
        log(f"dialogue: {path}: {len(blocks)} blocks, want {DIALOGUE_BLOCKS}")
        return None
    return blocks


def pick_line(dialogue, task, status):
    """A random line for this surprise, or None to use the built-in prompt."""
    if dialogue is None or task not in DIALOGUE:
        return None
    block = DIALOGUE[task] + (task == "talk" and status in (1, 2))
    return random.choice(dialogue[block]).replace("#color", task)


def setting_tap(row, latest):
    """The (JSON key, new value) for a tap on a settings row, or None."""
    if row == 0:
        return "events", latest.get("events") is False
    if row == 1:
        m = latest.get("event_min")
        return "event_min", EVENT_MINS[(EVENT_MINS.index(m) + 1) % len(EVENT_MINS)
                                      if m in EVENT_MINS else -1]
    if row == 2:
        return "screen_sleep", latest.get("screen_sleep") is False
    if row == 3:
        return "voice", latest.get("voice") is False
    return None


def main(argv):
    try:
        conf = confmod.load(argv[1] if len(argv) > 1 else confmod.DEFAULT_PATH)
    except confmod.ConfError as e:
        log(str(e))
        return 1

    stop = False

    def on_signal(signum, frame):
        nonlocal stop
        stop = True

    signal.signal(signal.SIGTERM, on_signal)
    signal.signal(signal.SIGINT, on_signal)

    try:
        disp = ui.Display(conf)
    except Exception as e:  # any driver/pin/SPI problem: nothing to show it on
        log(f"display init failed: {e}")
        return 2

    live = {key: collections.deque(maxlen=LIVE) for key in ("co2", "temp_c", "voc", "db", "steps")}
    latest = {}            # the newest live line
    hist = {}              # the newest history answer
    hist_at = asked_at = -1e9
    client = DaemonClient(conf["SOCKET_PATH"])
    side, screen, period = "pet", 0, 0
    connected = False      # a line has arrived on this connection
    offline_shown = False
    next_connect = 0.0
    last_line_at = None    # kept across reconnects, so outages become gaps
    change, change_until = 0, 0.0
    hurt, hurt_until = None, 0.0
    held = None            # the hold last sent on this connection
    motion_min = conf.get("SCREEN_MOTION_MIN", 0.5)
    screen_on, still_since = True, time.monotonic()
    dialogue = load_dialogue(DIALOGUE_PATH)
    event, event_line, speak_at, shown_speaking = None, None, 0.0, False
    voice = Voice(conf)

    while not stop:
        if client.sock is None and time.monotonic() >= next_connect and not client.connect():
            next_connect = time.monotonic() + RETRY_S
        if client.sock is None:
            if not offline_shown:
                if not screen_on:
                    disp.wake()
                    screen_on, still_since = True, time.monotonic()
                disp.show(ui.render_message("daemon offline"))
                offline_shown = True
            time.sleep(POLL_S)
            continue

        redraw = False
        if select.select([client.sock], [], [], POLL_S)[0]:
            lines = client.read_lines()
            if lines is None:
                if connected:  # a refusal (MAX_CLIENTS) before any data stays quiet
                    log("daemon disconnected")
                    offline_shown = False
                client.close()
                connected, held = False, None
                next_connect = time.monotonic() + RETRY_S
                continue
            for raw in lines:
                try:
                    data = json.loads(raw)
                except ValueError:
                    continue
                if not isinstance(data, dict):
                    continue
                now = time.monotonic()
                if "hist" in data:
                    hist, hist_at = data, now
                    redraw = True
                    continue
                if not connected:
                    log(f"connected to {client.path}")
                    connected = True
                if last_line_at is not None and now - last_line_at > GAP_S:
                    for _ in range(min(LIVE, round(now - last_line_at) - 1)):
                        for q in live.values():
                            q.append(None)
                last_line_at = now
                for key, q in live.items():
                    q.append(number(data.get(key)))
                motion = number(data.get("motion"))
                if motion is not None and motion >= motion_min:
                    still_since = now
                old, new = number(latest.get("health")), number(data.get("health"))
                latest = data
                if data.get("task") != event:
                    event = data.get("task")
                    event_line = pick_line(dialogue, event, pet_status(data, conf))
                    voice.stop()
                    if event is not None and data.get("voice") is not False:
                        voice.say(ui.event_text(event, event_line))
                        speak_at = now
                if old is not None and new is not None and new != old:
                    change = (change if now < change_until else 0) + new - old
                    change_until = now + HEALTH_FLASH_S
                    if new < old and event is None:
                        hurt = random.choice(dialogue[HURT]) if dialogue else "ouch"
                        hurt_until = change_until
                        if data.get("voice") is not False:
                            voice.say(hurt)
                            speak_at = now
                redraw = True

        now = time.monotonic()
        if change and now >= change_until:
            change, redraw = 0, True
        if hurt is not None and (now >= hurt_until or event is not None):
            hurt, redraw = None, True
        if latest.get("voice") is False:
            voice.stop()
        speaking = voice.speaking() and int((now - speak_at) / SPEAK_S) % 2 == 0
        if side == "pet" and speaking != shown_speaking:
            redraw = True

        tap = disp.get_tap()
        if tap is not None:
            still_since = now
            if not screen_on:
                tap = None  # this tap only wakes the screen
        want_on = latest.get("screen_sleep") is False or now - still_since < SCREEN_SLEEP_S
        if want_on and not screen_on:
            disp.wake()
            screen_on, redraw = True, True
        elif screen_on and not want_on:
            disp.sleep()
            screen_on = False

        if tap is not None:
            x, y = tap
            if y >= ui.NAV_Y:
                side = "pet" if x < ui.WIDTH // 2 else "data"
            elif side == "data" and y < ui.TOP_H:
                if x >= ui.PERIOD_X and screen != OTHER:
                    period = (period + 1) % len(PERIODS)
                else:
                    screen = (screen + 1) % (len(METRICS) + 1)
            elif side != "data" and y < ui.PET_TOP_H and x >= ui.STAR_X:
                side = "settings" if side == "pet" else "pet"
            elif side == "pet" and y < ui.PET_TOP_H and x < ui.STATUS_X \
                    and latest.get("state") != "dead":
                client.send("surprise\n")
            elif side == "settings":
                change = setting_tap((y - ui.PET_TOP_H) // ui.ROW_H, latest)
                if change is not None:
                    key, value = change
                    client.send(f"set {key} {int(value)}\n")
                    latest = {**latest, key: value}  # shown now; the daemon's next line confirms
            elif side == "pet":
                client.send("tap\n")
            redraw = True

        if connected and held != (side != "pet"):
            held = side != "pet"
            client.send(f"hold {int(held)}\n")

        if not screen_on:
            continue
        minutes, label = PERIODS[period]
        wants_history = side == "data" and screen != OTHER and minutes > PERIODS[0][0]
        if wants_history and (hist.get("hist") != minutes or now - hist_at >= REFRESH_S) \
                and now - asked_at >= ASK_AGAIN_S:
            client.send(f"history {minutes}\n")
            asked_at = now

        if not (redraw and connected):
            continue
        if side == "pet":
            img = ui.render_pet(number(latest.get("health")), latest.get("state"), latest.get("task"),
                                pet_status(latest, conf), event_line if event else hurt,
                                speaking, change)
            shown_speaking = speaking
        elif side == "settings":
            img = ui.render_settings(latest.get("events"), number(latest.get("event_min")),
                                     latest.get("screen_sleep"), latest.get("voice"))
        elif screen == OTHER:
            rgb = tuple(number(latest.get(k)) for k in ("red", "green", "blue"))
            img = ui.render_other(rgb, number(latest.get("proximity")),
                                  recent_steps(live["steps"]), number(latest.get("light")))
        else:
            title, key, unit, warn_key, color = METRICS[screen]
            current = live[key][-1] if live[key] else None
            if minutes == PERIODS[0][0]:
                values, slots, skips = list(live[key]), LIVE, ()
            elif hist.get("hist") == minutes:
                values = [number(v) for v in hist.get(key, [])]
                slots, skips = len(values), hist.get("skip", ())
            else:
                values, slots, skips = [], 1, ()  # waiting for the daemon's answer
            img = ui.render_graph(title, color, unit, values, slots, current,
                                  conf[warn_key], label, skips)
        disp.show(img)

    voice.stop()
    client.close()
    disp.blank()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
