# enkakumon
Gideon Rank & Navin Mani

A tamagotchi-like digital pet on a Raspberry Pi Zero 2 W, which dies if its local environment is unhealthy and, otherwise, kind of just hangs around and stares at you. And sometimes makes weird demands. 

"enkakumon" is the Japanese word for "remote monitoring", and also honestly kind of sounds like something a knockoff tamagotchi would be called, so it ended up being the perfect name for this strange little project.

This is a term project for CS370 (Operating Systems), and per project requirements, all code was written using Claude Code. All art and UI elements were created by hand.

- General system design: [docs/DESIGN.md](docs/DESIGN.md)
- UX (Python): [docs/enkakumon ux.md](docs/enkakumon%20ux.md)
- Daemon (C): [docs/enkakumon daemon.md](docs/enkakumon%20daemon.md)


## Build (on the Pi)

Requires Raspberry Pi OS Lite 64-bit.

```
sudo apt install build-essential libasound2-dev valgrind
git clone <repo> ~/enkakumon && cd ~/enkakumon
make && make test && make memcheck
```

This builds `./enkakumond`. `make asan` also works, but not on the Pi, where AddressSanitizer fails at startup.

## Install (start at boot)

The systemd units assume user `enkakumon` and the repo at `/home/enkakumon/enkakumon`.

1. Enable I2C, SPI and audio in `/boot/firmware/config.txt`: `dtparam=i2c_arm=on`, `dtparam=spi=on`, `dtparam=audio=on`, `dtoverlay=googlevoicehat-soundcard`, `dtoverlay=audremap,pins_12_13`. Then reboot.
2. For the UI: `sudo apt install espeak-ng alsa-utils python3-pil`, then `python3 -m venv --system-site-packages ~/enkakumon-env` and `~/enkakumon-env/bin/pip install adafruit-blinka adafruit-circuitpython-tsc2007 adafruit-circuitpython-rgb-display`.
3. Run `sudo make install`.

To run by hand instead: `./enkakumond --print` and `~/enkakumon-env/bin/python src/ui/main.py`.
