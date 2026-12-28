<p align="center">
  <img src="docs/banner.jpg" alt="linux-carplay-ccpa banner" width="100%" />
</p>

<h1 align="center">linux-carplay-ccpa</h1>

<p align="center">
  <strong>Lightweight native Linux C11 client &amp; protocol lab for Carlinkit CPC200-CCPA / AutoKit USB dongles.</strong>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/language-C11-blue.svg" alt="C11" />
  <img src="https://img.shields.io/badge/platform-Linux-lightgrey.svg" alt="Linux" />
  <img src="https://img.shields.io/badge/USB-libusb--1.0-00bcd4.svg" alt="libusb-1.0" />
  <img src="https://img.shields.io/badge/media-SDL2%20%2B%20FFmpeg-2ecc71.svg" alt="SDL2 + FFmpeg" />
  <img src="https://img.shields.io/badge/license-MIT-green.svg" alt="MIT License" />
</p>

---

**`linux-carplay-ccpa`** runs live wireless/wired Apple CarPlay directly on your Linux desktop using a **Carlinkit CPC200-CCPA** (`0x1314:0x1520` / `0x1314:0x1521`) USB adapter.

Built in ~1,200 lines of dependency-light C (`~44 KB` compiled binary) with **zero Electron/Node/Python overhead**, it doubles as both a smooth desktop CarPlay viewer and an interactive **Carlinkit USB protocol inspector** for reverse-engineering and head-unit development.

---

## Screenshots

<table>
  <tr>
    <td align="center">
      <a href="docs/screenshot.png"><img src="docs/screenshot.png" alt="CarPlay Home Screen with custom OEM icon" width="100%" /></a><br />
      <sub><b>CarPlay Home &amp; Custom OEM Icon</b></sub>
    </td>
    <td align="center">
      <a href="docs/screenshot2.png"><img src="docs/screenshot2.png" alt="Spotify Now Playing over USB PipeWire audio" width="100%" /></a><br />
      <sub><b>Now Playing (USB PipeWire Audio)</b></sub>
    </td>
    <td align="center">
      <a href="docs/screenshot3.png"><img src="docs/screenshot3.png" alt="Google Maps Navigation in Night Mode" width="100%" /></a><br />
      <sub><b>Google Maps Navigation (Night Mode)</b></sub>
    </td>
  </tr>
</table>

---

## Features

- **Direct `libusb-1.0` Bulk Transport**: Auto-discovers bulk `IN`/`OUT` endpoints, handles USB hotplug/reconnect cleanly, and logs actionable permission errors.
- **Low-Latency H.264 Video (`FFmpeg` + `SDL2`)**: Hardware-friendly `AV_CODEC_FLAG_LOW_DELAY` decode to `YUV420P` uploaded straight into an `SDL_PIXELFORMAT_IYUV` texture with aspect-ratio preservation and accurate letterboxed mouse-to-touch mapping.
- **Native Desktop Audio (`SDL2` / PipeWire / PulseAudio)**: Supports both **USB PC Audio** (`cmd 23`, playback-only PCM `44.1/48 kHz`) and **Direct Bluetooth Audio** (`cmd 22`) toggling on the fly, with automatic queue-drift protection and audio event logging.
- **Live Display Controls**: Switch resolutions (`800x480`, `1024x600`, `1280x720`, `1600x900`), step CarPlay DPI (`120`–`240`), toggle Fullscreen, Aspect-Fit vs Stretch, or scale window size without reconnecting.
- **Wireless Auto-Connect & Car Controls**: Full `Open` handshake, `BoxSettings` JSON, `5 GHz` Wi-Fi enable + wireless auto-connect (`cmd 1000`/`1001`/`1002`), Day/Night theme (`cmd 17`/`16`), Siri (`cmd 5`), Home (`cmd 200`), and media keys.
- **Built-in Protocol Lab (`-v`)**: Decodes and prints dongle `BOX_INFO_JSON` (`0x19`, including live dongle CPU temp, firmware version, phone model, and Wi-Fi channels), live Now-Playing metadata (`0x2A`), Bluetooth/Wi-Fi strings, audio control events (`len == 13`), and includes a 1 Hz mock NMEA GNSS (`0x29`) injector for testing dongle GPS support.

---

## Architecture

<p align="center">
  <img src="docs/architecture.jpg" alt="linux-carplay-ccpa pipeline architecture" width="100%" />
</p>

| Module | Responsibility |
|---|---|
| [`src/usb_ccpa.c`](src/usb_ccpa.c) | `libusb-1.0` enumeration (`0x1314:0x1520` / `0x1521`), endpoint discovery, thread-safe `0x55AA55AA` packet framing |
| [`src/protocol.c`](src/protocol.c) | RX/heartbeat threads, `Open` handshake, `BoxSettings` (`0x19`), touch (`0x05`), commands (`0x08`), packet inspector, mock GNSS (`0x29`) |
| [`src/video_ff.c`](src/video_ff.c) | `libavcodec` H.264 low-delay decoder + thread-safe `I420` staging buffer for main-thread `SDL_UpdateYUVTexture` |
| [`src/audio_sdl.c`](src/audio_sdl.c) | `SDL2` playback-only PCM stream (`44.1`/`48` kHz) + `msg_type=7` control event parser |
| [`src/main.c`](src/main.c) | `SDL2` window/renderer, letterboxed mouse-to-touch coordinate mapping, live display & CarPlay hotkeys |

---

## Dependencies

Install `gcc`, `pkg-config`, `libusb-1.0`, `SDL2`, and `FFmpeg` dev libraries:

- **Arch Linux**
  ```bash
  sudo pacman -S base-devel pkgconf libusb sdl2 ffmpeg
  ```
- **Debian / Ubuntu**
  ```bash
  sudo apt install build-essential pkg-config libusb-1.0-0-dev libsdl2-dev libavcodec-dev libavutil-dev libswscale-dev
  ```
- **Fedora**
  ```bash
  sudo dnf install gcc make pkgconf-pkg-config libusb1-devel SDL2-devel ffmpeg-free-devel
  ```

---

## Build & USB Setup

### 1. Compile

```bash
git clone https://github.com/MiliAxe/linux-carplay-ccpa.git
cd linux-carplay-ccpa
make
```

### 2. Install udev Rule (One-Time, Recommended)

Running as your regular user (without `sudo`) is strongly recommended so SDL2 connects cleanly to your desktop PipeWire / PulseAudio session.

```bash
sudo cp 99-carlinkit.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=usb
```

> **Note**: [`99-carlinkit.rules`](99-carlinkit.rules) uses `MODE="0666", TAG+="uaccess"` (no Debian-only `plugdev` group), so it works cleanly on Arch, Fedora, Debian, and Ubuntu.

### 3. Run

Plug in your Carlinkit CPC200-CCPA dongle and launch:

```bash
./carplay_pc -v
```

Example with higher resolution and custom DPI:

```bash
./carplay_pc --res 1280x720 --dpi 160 --fps 60
```

---

## CLI Options

| Flag | Default | Description |
|---|---|---|
| `--res WxH` | `800x480` | Display resolution (e.g. `800x480`, `1024x600`, `1280x720`, `1600x900`) |
| `--width N` / `--height N` | `800` / `480` | Explicit width and height |
| `--fps N` | `60` | Target CarPlay frame rate (`15`–`60`) |
| `--dpi N` | `160` | CarPlay UI scaling DPI (`80`–`480`) |
| `--scale F` | `1.0` | Initial desktop window scale multiplier (`0.5`–`4.0`) |
| `--fullscreen` | off | Start in desktop fullscreen mode |
| `--stretch` | off | Stretch video to window instead of aspect-fit letterboxing |
| `--delay N` | `300` | `mediaDelay` audio buffer hint in milliseconds |
| `--usb-audio` / `--bt-audio` | `--usb-audio` | Route audio over USB to PC (`cmd 23`) or Direct BT (`cmd 22`) |
| `--no-autoconnect` | off | Disable automatic wireless reconnect (`cmd 1001` / `1002`) |
| `--icon FILE` | none | Upload a PNG file as the CarPlay OEM home icon |
| `--label TEXT` | `CarPlayPC` | Label shown under the CarPlay OEM icon |
| `-v`, `--verbose` | off | Print all control, `BoxInfo` JSON, `MediaMeta`, and audio events |

---

## Live Hotkeys

| Key | Action |
|---|---|
| **Left Click / Drag** | CarPlay Touch (`0x05`, aspect-ratio accurate) |
| `F` | Toggle Fullscreen |
| `K` | Toggle Aspect-Fit (letterbox) vs Stretch |
| `-` / `=` | Scale desktop window down / up (`0.5x`–`3.0x`) without reconnecting |
| `[` / `]` | Step CarPlay DPI (`120`, `140`, `160`, `180`, `200`, `240`) and reconnect |
| `1` / `2` / `3` / `4` | Switch CarPlay resolution (`800x480`, `1024x600`, `1280x720`, `1600x900`) |
| `N` | Toggle Day / Night CarPlay theme (`cmd 17` / `cmd 16`) |
| `A` | Toggle USB PC Audio / Direct BT Audio (`cmd 23` / `cmd 22`) |
| `G` | Toggle 1 Hz mock GPS NMEA (`0x29`) passthrough test |
| `S` | Trigger Siri (`cmd 5`) |
| `H` | CarPlay Home (`cmd 200`) |
| `Space` | Play / Pause (`cmd 104`) |
| `Left` / `Right` | Previous / Next Track (`cmd 101` / `cmd 100`) |
| `I` | Request H.264 IDR keyframe (`cmd 12`) |
| `R` | Reconnect USB session |
| `V` | Toggle verbose protocol packet logging |
| `Esc` / `Q` | Quit cleanly |

---

## Protocol Inspector (`-v`)

Running with `-v` prints live decoded protocol packets from the dongle, including:

- **`0x19` (`BOX_INFO_JSON`)**: Hardware version, firmware date, supported link types, live dongle CPU temperature, connected iPhone model/iOS build, and available 5 GHz Wi-Fi channels.
- **`0x2A` (`MEDIA_META`)**: Live song title, artist, album, app name, duration, playback time, play state, and cover art JPEGs.
- **`0x08` (`Command`)**: Handshake, Wi-Fi state, and car control events.
- **`0x07` (`Audio`)**: Control events (`len == 13`) for stream start/stop, Siri, nav prompts, and ducking.

---

## Troubleshooting

- **`LIBUSB_ERROR_ACCESS` when opening `0x1314:0x1520`**: Install [`99-carlinkit.rules`](99-carlinkit.rules), reload udev, and unplug/replug the dongle once.
- **`ALSA: Couldn't open audio device: Host is down`**: Happens if you launch with `sudo`, because `root` lacks your user's `XDG_RUNTIME_DIR` PipeWire socket. Install the udev rule and run `./carplay_pc` as your normal user.
- **Dongle takes ~10 seconds to appear after plugging in**: The CPC200-CCPA boots an embedded Linux system internally before enumerating `0x1314:0x1520` on USB.

---

## License

Released under the [MIT License](LICENSE).
