"""
display.py — ILI9341 screen (portrait 240x320), TSC2007 touch, and the
screens of docs/enkakumon ux.md, drawn black on white in the Pirkkala font.

Frames are drawn off-screen with Pillow and pushed in one call (no flicker).
The render_* functions need no hardware.
Run on its own to calibrate touch: python src/ui/display.py.

Acceptance tests (on the Pi):
  Every screen has "pet" and "data" buttons at the bottom; the current one is
  filled black. Pet: the sprite frame for the state, a black health bar,
  a status icon at the top left (good, warn or bad readings), a
  settings icon at the top right and, during a surprise, the event icon in
  place of the status icon, its dialogue (up to three lines, ending in a
  swatch for color tasks) and, while it is spoken, the speaking frame every
  other quarter-second. Settings: the open settings icon; rows for events
  (on/off), interval (1m/5m/10m), screen sleep (on/off) and voice (on/off);
  "on" is filled black.
  Data: the metric's name in its color (tap for the next screen) and the time
  period (tap for the next period) at the top; the current value (orange
  above warn, red above 1.5x warn); a line graph with a dashed orange warn
  line, gaps for missing data and dashed grey lines at time skips. "other"
  shows color (with a swatch), proximity, recent steps and light in four
  quadrants. For HEALTH_FLASH_S after a health change, the Pet health bar
  shows the change as a green (gain) or red (loss) segment, the rest black.
  get_tap returns one (x, y) in screen pixels per press.
"""
import os
import sys
import time

from PIL import Image, ImageDraw, ImageFont

WIDTH, HEIGHT = 240, 320
TOP_H = 32       # Data: the screen and period buttons
PET_TOP_H = 40   # Pet and Settings: the icon bar
PERIOD_X = 176   # Data: taps right of this change the period
STAR_X = 200     # Pet: taps right of this (in the icon bar) open or close settings
STATUS_X = 40    # Pet: taps left of this (in the icon bar) start a surprise
ROW_H = 62       # Settings: one row per setting, from PET_TOP_H down
NAV_Y = 288      # all: the pet / data buttons

BLACK, WHITE, GREY = (0, 0, 0), (255, 255, 255), (110, 110, 110)
ORANGE, RED, GREEN = (215, 110, 0), (200, 0, 0), (0, 150, 0)  # dark enough to read on white
BLUE, DARK_RED, PURPLE = (0, 70, 200), (140, 0, 0), (120, 0, 160)
TASK_COLORS = {"red": (220, 0, 0), "green": (0, 170, 0), "blue": (0, 60, 220)}
TASK_TEXT = {"walk": "take me for a walk!", "music": "play me some music!", "talk": "hello!"}

ASSETS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "assets")
STATE_FRAMES = {"idle": 0, "unhealthy": 2, "sleeping": 4, "dead": 5}
SPEAK_FRAMES = {"idle": 1, "unhealthy": 3}
SPRITE_SIZE, SPRITE_SCALE, SPRITE_COUNT = 100, 2, 6
SPRITE_Y = 60
TEXT_Y, LINE_H, MAX_LINES = 8, 16, 3  # ends at y 56, above SPRITE_Y
ICON_SIZE, ICON_PAD = 16, 4  # ICON_SIZE: in the sheet and the color swatch
ICON_PX = 32                 # icons are drawn at 2x
ICON_SETTINGS, ICON_SETTINGS_OPEN, ICON_STATUS, ICON_EVENT = 0, 1, 2, 5  # status: ICON_STATUS + 0..2

GX0, GX1, GY0, GY1 = 44, 232, 104, 252  # graph area
RELEASE_READS = 3  # consecutive unpressed reads (~150 ms) that end a press

_fonts = {}
_frames = []
_icons = []


def _font(size=16):
    """Pirkkala is a pixel font: crisp only at 16, 32 and 48 px."""
    if size not in _fonts:
        try:
            _fonts[size] = ImageFont.truetype(os.path.join(ASSETS, "pirkkala.ttf"), size)
        except OSError:
            _fonts[size] = ImageFont.load_default()
    return _fonts[size]


def _frame(i):
    if not _frames:
        sheet = Image.open(os.path.join(ASSETS, "enkakumon-sprite.png")).convert("RGBA")
        size = SPRITE_SIZE * SPRITE_SCALE
        _frames.extend(
            sheet.crop((i * SPRITE_SIZE, 0, (i + 1) * SPRITE_SIZE, SPRITE_SIZE))
            .resize((size, size), Image.NEAREST)
            for i in range(SPRITE_COUNT))
    return _frames[i]


def _icon(img, i, x):
    if not _icons:
        sheet = Image.open(os.path.join(ASSETS, "enkakumon-icons.png")).convert("RGBA")
        _icons.extend(sheet.crop((j * ICON_SIZE, 0, (j + 1) * ICON_SIZE, ICON_SIZE))
                      .resize((ICON_PX, ICON_PX), Image.NEAREST)
                      for j in range(sheet.width // ICON_SIZE))
    img.paste(_icons[i], (x, ICON_PAD), _icons[i])


def _canvas():
    img = Image.new("RGB", (WIDTH, HEIGHT), WHITE)
    return img, ImageDraw.Draw(img)


def _center(d, y, text, fill=BLACK, x0=0, x1=WIDTH):
    d.text(((x0 + x1 - d.textlength(text, font=_font())) / 2, y), text, font=_font(), fill=fill)


def _fmt(v):
    return f"{v:.0f}" if abs(v) >= 100 or float(v).is_integer() else f"{v:.1f}"


def _nav(d, active):
    for i, name in enumerate(("pet", "data")):
        x0, x1 = i * WIDTH // 2, (i + 1) * WIDTH // 2 - 1
        on = name == active
        d.rectangle([x0, NAV_Y, x1, HEIGHT - 1], fill=BLACK if on else WHITE, outline=BLACK)
        _center(d, NAV_Y + 8, name, WHITE if on else BLACK, x0, x1)


def _top(d, title, color, period=None):
    d.text((8, 8), title.replace("₂", "2") + " >", font=_font(), fill=color)  # no subscripts in Pirkkala
    if period is not None:
        label = period + " >"
        d.text((WIDTH - 8 - d.textlength(label, font=_font()), 8), label, font=_font(), fill=BLACK)
    d.line([(0, TOP_H - 1), (WIDTH, TOP_H - 1)], fill=GREY)


def _star(img, on):
    _icon(img, ICON_SETTINGS_OPEN if on else ICON_SETTINGS, WIDTH - ICON_PAD - ICON_PX)


def event_text(task, line):
    """What the pet says for a surprise: its dialogue line, else a built-in prompt."""
    return line or ("show me" if task in TASK_COLORS else TASK_TEXT.get(task, ""))


def _prompt(d, text, swatch=None):
    """Centered, word-wrapped to MAX_LINES; lines level with the icons fit
    between them. swatch: a color drawn as a 16x16 square after the last word."""
    font, words = _font(), text.split() + ([None] if swatch else [])
    gap = d.textlength(" ", font=font)

    def width(ws):
        return sum(ICON_SIZE if w is None else d.textlength(w, font=font) for w in ws) + gap * (len(ws) - 1)

    def span(i):
        inset = ICON_PAD + ICON_PX + 4 if TEXT_Y + i * LINE_H < ICON_PAD + ICON_PX else 8
        return inset, WIDTH - inset

    lines = [[]]
    for w in words:
        x0, x1 = span(len(lines) - 1)
        if lines[-1] and width(lines[-1] + [w]) > x1 - x0:
            lines.append([])
        lines[-1].append(w)
    for i, ws in enumerate(lines[:MAX_LINES]):
        x0, x1 = span(i)
        x, y = (x0 + x1 - width(ws)) / 2, TEXT_Y + i * LINE_H
        for w in ws:
            if w is None:
                d.rectangle([x, y, x + ICON_SIZE - 1, y + ICON_SIZE - 1], fill=swatch)
                x += ICON_SIZE + gap
            else:
                d.text((x, y), w, font=font, fill=BLACK)
                x += d.textlength(w, font=font) + gap


def render_pet(health, state, task, status=None, line=None, speaking=False, change=0):
    """status: 0 all readings good, 1 one above warn, 2 one above 1.5x warn;
    None = no data. line: the dialogue (with no task: shown as is; with one,
    None = the built-in prompt). speaking: show the speaking frame. change: a
    recent health change, drawn on the bar."""
    if state not in STATE_FRAMES or not isinstance(health, int):
        return render_message("no pet data")
    img, d = _canvas()
    _star(img, False)
    if task is not None:
        _icon(img, ICON_EVENT, ICON_PAD)
    elif status in (0, 1, 2):
        _icon(img, ICON_STATUS + status, ICON_PAD)
    if state == "dead":
        _prompt(d, "tap to reincarnate")
    elif task is not None:
        _prompt(d, event_text(task, line), TASK_COLORS.get(task))
    elif line:
        _prompt(d, line)
    frame = _frame(SPEAK_FRAMES[state] if speaking and state in SPEAK_FRAMES else STATE_FRAMES[state])
    img.paste(frame, ((WIDTH - frame.width) // 2, SPRITE_Y), frame)

    x0, x1, y0, y1 = 20, WIDTH - 20, 252, 268
    d.rectangle([x0, y0, x1, y1], outline=BLACK)
    def bar_x(h):
        return x0 + 2 + (x1 - x0 - 4) * max(0, min(h, 100)) // 100

    if change:
        kept = min(health, health - change)
        if kept > 0:
            d.rectangle([x0 + 2, y0 + 2, bar_x(kept), y1 - 2], fill=BLACK)
        d.rectangle([bar_x(kept), y0 + 2, bar_x(max(health, health - change)), y1 - 2],
                    fill=GREEN if change > 0 else RED)
    elif health > 0:
        d.rectangle([x0 + 2, y0 + 2, bar_x(health), y1 - 2],
                    fill=BLACK)
    _nav(d, "pet")
    return img


def render_graph(title, color, unit, values, slots, latest, warn, period, skips=()):
    """values: up to `slots` samples (None = missing), evenly spaced over the
    period and right-aligned at "now"; skips: indices into values where the
    device was off; latest: the current reading shown in large text."""
    img, d = _canvas()
    small, big = _font(16), _font(48)
    _top(d, title, color, period)
    if latest is None:
        d.text((8, 52), "no data", font=small, fill=GREY)
    else:
        text = _fmt(latest)
        value_color = RED if latest > 1.5 * warn else ORANGE if latest > warn else BLACK
        d.text((8, 36), text, font=big, fill=value_color)
        d.text((14 + d.textlength(text, font=big), 66), unit, font=small, fill=GREY)

    # The y range covers the data and the warn level, so the warn line always shows.
    nums = [v for v in values if v is not None]
    lo, hi = min(nums + [warn]) if nums else 0, max(nums + [warn])
    if hi == lo:
        lo, hi = lo - 1, hi + 1
    pad = (hi - lo) * 0.05
    lo, hi = max(0, lo - pad) if lo >= 0 else lo - pad, hi + pad

    def x(i):
        return GX0 + (slots - len(values) + i) * (GX1 - GX0) / max(slots - 1, 1)

    def y(v):
        return GY1 - (v - lo) / (hi - lo) * (GY1 - GY0)

    d.line([(GX0, GY0), (GX0, GY1), (GX1, GY1)], fill=GREY)
    fmt = ".0f" if hi - lo >= 10 else ".1f"
    for label, ly in ((format(hi, fmt), GY0), (format(lo, fmt), GY1)):
        d.text((GX0 - 4 - d.textlength(label, font=small), ly - 8), label, font=small, fill=GREY)
    d.text((GX0, GY1 + 6), "-" + period, font=small, fill=GREY)
    d.text((GX1 - d.textlength("now", font=small), GY1 + 6), "now", font=small, fill=GREY)

    yw = y(warn)
    for px in range(GX0 + 2, GX1, 8):
        d.line([(px, yw), (min(px + 4, GX1), yw)], fill=ORANGE)
    for i in skips:  # the device was off just before this sample
        if 0 <= i < len(values):
            for py in range(GY0, GY1, 8):
                d.line([(x(i), py), (x(i), min(py + 4, GY1))], fill=GREY)

    run = []  # consecutive samples form one line; None breaks it
    for i, v in enumerate(list(values) + [None]):
        if v is not None:
            run.append((x(i), y(v)))
        elif run:
            d.line(run, fill=BLACK) if len(run) > 1 else d.point(run, fill=BLACK)
            run = []
    _nav(d, "data")
    return img


def render_other(rgb, proximity, steps, light):
    """Four quadrants: color (with a swatch), proximity, recent steps, light."""
    img, d = _canvas()
    _top(d, "other", BLACK)
    mid_x, mid_y = WIDTH // 2, (TOP_H + NAV_Y) // 2
    d.line([(mid_x, TOP_H), (mid_x, NAV_Y)], fill=GREY)
    d.line([(0, mid_y), (WIDTH, mid_y)], fill=GREY)
    quads = (("color", (0, TOP_H)), ("proximity", (mid_x, TOP_H)),
             ("steps 10m", (0, mid_y)), ("light", (mid_x, mid_y)))
    values = (None, proximity, steps, light)
    for (label, (qx, qy)), v in zip(quads, values):
        d.text((qx + 8, qy + 8), label, font=_font(), fill=GREY)
        if label == "color":
            continue
        d.text((qx + 8, qy + 48), "--" if v is None else _fmt(v), font=_font(32), fill=BLACK)

    qx, qy = 0, TOP_H
    if None in rgb:
        d.text((qx + 8, qy + 56), "--", font=_font(32), fill=BLACK)
    else:
        m = max(rgb) or 1  # the swatch shows the hue at full brightness
        d.rectangle([qx + 8, qy + 36, qx + 48, qy + 76],
                    fill=tuple(round(c * 255 / m) for c in rgb), outline=BLACK)
        for i, (name, c) in enumerate(zip("rgb", rgb)):
            d.text((qx + 56, qy + 32 + 16 * i), f"{name} {c:.0f}", font=_font(), fill=BLACK)
    _nav(d, "data")
    return img


def render_settings(events, event_min, screen_sleep, voice):
    """Pet side: one row per setting (events, interval, screen sleep, voice); a tap
    on a row changes it. None = unknown."""
    img, d = _canvas()
    d.text((8, (PET_TOP_H - 16) // 2), "settings", font=_font(), fill=BLACK)
    _star(img, True)
    d.line([(0, PET_TOP_H - 1), (WIDTH, PET_TOP_H - 1)], fill=GREY)

    def onoff(v):
        return "--" if v is None else "on" if v else "off"

    rows = (("events", onoff(events), events is True),
            ("interval", "--" if event_min is None else f"{event_min}m", False),
            ("screen sleep", onoff(screen_sleep), screen_sleep is True),
            ("voice", onoff(voice), voice is True))
    for i, (label, value, on) in enumerate(rows):
        y = PET_TOP_H + i * ROW_H
        ty, by = y + (ROW_H - 16) // 2, y + (ROW_H - 32) // 2
        d.text((8, ty), label, font=_font(), fill=GREY if i == 1 and events is False else BLACK)
        d.rectangle([160, by, 232, by + 31], fill=BLACK if on else WHITE, outline=BLACK)
        _center(d, ty, value, WHITE if on else BLACK, 160, 232)
        d.line([(0, y + ROW_H - 1), (WIDTH, y + ROW_H - 1)], fill=GREY)
    _nav(d, "pet")
    return img


def render_message(text):
    img, d = _canvas()
    _center(d, HEIGHT // 2 - 8, text)
    return img


def map_touch(raw_x, raw_y, conf):
    """Map raw 12-bit touch readings to screen pixels using the TOUCH_* keys."""
    if conf.get("TOUCH_SWAP_XY", 0):
        raw_x, raw_y = raw_y, raw_x

    def scale(raw, lo, hi, size):
        return 0 if hi == lo else max(0, min(size - 1, round((raw - lo) * (size - 1) / (hi - lo))))

    return (scale(raw_x, conf["TOUCH_X_MIN"], conf["TOUCH_X_MAX"], WIDTH),
            scale(raw_y, conf["TOUCH_Y_MIN"], conf["TOUCH_Y_MAX"], HEIGHT))


class Display:
    def __init__(self, conf):
        import board
        import digitalio
        from adafruit_rgb_display import ili9341

        self._conf = conf
        self._retry_s = conf.get("RETRY_S", 30)
        self._disp = ili9341.ILI9341(
            board.SPI(),
            cs=digitalio.DigitalInOut(board.CE0),
            dc=digitalio.DigitalInOut(getattr(board, f"D{conf['DC_PIN']}")),
            rst=digitalio.DigitalInOut(getattr(board, f"D{conf['RST_PIN']}")),
            baudrate=conf.get("SPI_BAUD", 24000000),
            width=WIDTH, height=HEIGHT, rotation=0)
        self._i2c = board.I2C()
        self._touch = None
        self._touch_retry_at = 0.0
        self._touch_logged = False
        self._pressed = False
        self._release_reads = 0

    def show(self, img):
        self._disp.image(img)

    def blank(self):
        self.show(Image.new("RGB", (WIDTH, HEIGHT), BLACK))  # screen off

    def sleep(self):
        """Panel off (ILI9341 DISPOFF, then SLPIN). The backlight is not
        switchable on this wiring, so it stays lit."""
        self._disp.write(0x28)
        self._disp.write(0x10)

    def wake(self):
        self._disp.write(0x11)  # SLPOUT: 120 ms before the next command
        time.sleep(0.12)
        self._disp.write(0x29)  # DISPON

    def get_tap(self):
        """One (x, y) per press, or None. A press ends after RELEASE_READS
        unpressed reads, so a wobbly finger is not two taps. A missing touch
        controller is logged once and retried every RETRY_S."""
        try:
            if self._touch is None:
                if time.monotonic() < self._touch_retry_at:
                    return None
                import adafruit_tsc2007
                self._touch = adafruit_tsc2007.TSC2007(self._i2c)
                if self._touch_logged:
                    print("enkakumon-ui: touch: recovered", file=sys.stderr, flush=True)
                    self._touch_logged = False
            p = self._touch.touch
        except (OSError, ValueError) as e:
            if not self._touch_logged:
                print(f"enkakumon-ui: touch: {e} (retrying every {self._retry_s} s)",
                      file=sys.stderr, flush=True)
                self._touch_logged = True
            self._touch, self._pressed = None, False
            self._touch_retry_at = time.monotonic() + self._retry_s
            return None

        if p["pressure"] > self._conf.get("TOUCH_PRESSURE_MIN", 100):
            self._release_reads = 0
            if not self._pressed:
                self._pressed = True
                return map_touch(p["x"], p["y"], self._conf)
        elif self._pressed:
            self._release_reads += 1
            self._pressed = self._release_reads < RELEASE_READS
        return None


def _calibrate():
    import board
    import adafruit_tsc2007

    import conf as confmod

    c = confmod.load(sys.argv[1] if len(sys.argv) > 1 else confmod.DEFAULT_PATH)
    touch = adafruit_tsc2007.TSC2007(board.I2C())
    seen = None
    print("Drag a fingertip into each corner and along the edges. Ctrl-C to stop.")
    try:
        while True:
            p = touch.touch
            if p["pressure"] > c.get("TOUCH_PRESSURE_MIN", 100):
                x, y = p["x"], p["y"]
                seen = (x, x, y, y) if seen is None else (
                    min(seen[0], x), max(seen[1], x), min(seen[2], y), max(seen[3], y))
                print(f"raw x={x:4d} y={y:4d} -> pixel {map_touch(x, y, c)}  "
                      f"seen x {seen[0]}..{seen[1]} y {seen[2]}..{seen[3]}")
            time.sleep(0.1)
    except KeyboardInterrupt:
        pass
    if seen:
        print("\nTop-left raw values go in TOUCH_X_MIN / TOUCH_Y_MIN, bottom-right in "
              "TOUCH_X_MAX / TOUCH_Y_MAX. If left-right movement changed y, set TOUCH_SWAP_XY = 1.")


if __name__ == "__main__":
    _calibrate()
