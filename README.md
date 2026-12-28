# CarPlay PC (Linux Carlinkit CCPA Client & Protocol Lab)

Standalone Linux client for **Carlinkit CPC200-CCPA / AutoKit** USB dongles (`0x1314:0x1520`, `0x1314:0x1521`) built with `libusb-1.0`, `SDL2`, and `FFmpeg` (`libavcodec`).

Designed for running live iPhone CarPlay on a Linux desktop and testing Carlinkit protocol features (wireless auto-connect, `BoxSettings`, Day/Night, audio routing, and `0x29` GPS NMEA passthrough) without walking out to the car.

## Build

Requires `gcc`, `pkg-config`, `libusb-1.0`, `sdl2`, `libavcodec`, `libavutil`, and `libswscale`.

```bash
make
```

## USB Permissions (One-Time Setup)

Install the udev rule so you do not need `sudo`:

```bash
sudo cp 99-carlinkit.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
```

Then unplug and re-plug the CCPA dongle.

## Run

```bash
./carplay_pc
```

Optional flags:

```text
--width N        Display width  (default: 800)
--height N       Display height (default: 480)
--fps N          Target FPS     (default: 60)
--dpi N          CarPlay DPI    (default: 160)
--bt-audio       Start in Direct BT Audio mode (cmd 22)
--usb-audio      Start in USB PC Audio mode (cmd 23, default on PC)
--delay N        mediaDelay ms  (default: 300)
--no-autoconnect Disable automatic wireless connect (cmd 1001/1002)
--icon FILE      PNG file to upload as CarPlay OEM car icon
--label TEXT     CarPlay OEM icon label (default: CarPlayPC)
-v, --verbose    Log all control/audio/unknown protocol packets
```

## Hotkeys

| Key | Action |
|---|---|
| Mouse Click / Drag | CarPlay Touch (`0x05`) |
| `N` | Toggle Day / Night (`cmd 17` / `cmd 16`) |
| `A` | Toggle USB PC Audio / Direct BT Audio (`cmd 23` / `cmd 22`) |
| `G` | Toggle 1 Hz Mock GPS NMEA (`0x29`) passthrough test |
| `S` | Trigger Siri (`cmd 5`) |
| `H` | CarPlay Home (`cmd 200`) |
| `Space` | Play / Pause (`cmd 104`) |
| `Left` / `Right` | Previous / Next Track (`cmd 101` / `cmd 100`) |
| `I` | Request IDR keyframe (`cmd 12`) |
| `R` | Reconnect USB session |
| `V` | Toggle verbose packet logging |
| `Esc` / `Q` | Quit cleanly |
