# SwitchStream

<p align="center">
  <img src="icon.jpg" width="128" height="128" alt="SwitchStream Icon" />
</p>

<h3 align="center">A Modern, High-Performance Stremio Media Center for Nintendo Switch</h3>

<p align="center">
  <a href="https://github.com/senkuObito/switchStream/releases/latest"><img src="https://img.shields.io/badge/Release-v2.0.0-00d4ff?style=flat-square" alt="Release v2.0.0" /></a>
  <img src="https://img.shields.io/badge/Platform-Nintendo%20Switch-e60012?style=flat-square" alt="Platform: Nintendo Switch" />
  <img src="https://img.shields.io/badge/License-MIT-green?style=flat-square" alt="License: MIT" />
  <img src="https://img.shields.io/badge/Engine-SDL2%20%2B%20mpv-8a2be2?style=flat-square" alt="Engine: SDL2 + mpv" />
</p>

---

**SwitchStream** brings the complete [Stremio](https://www.strem.io/) streaming ecosystem directly to the **Nintendo Switch**. Built natively with raw SDL2 and `libmpv`, SwitchStream delivers lightning-fast catalog navigation, RAM-buffered BitTorrent streaming, direct HTTP/HLS video playback, local video viewing, and universal multi-addon search—all tailored for both handheld and docked play.

---

## 📸 Screenshots (Linux simulator with sample data)

| Board | Discover with filters |
|:---:|:---:|
| <img src="screenshots/ui_board.jpg" alt="Board" width="100%" /> | <img src="screenshots/ui_discover.jpg" alt="Discover filtered by genre" width="100%" /> |

| Title details | Addons |
|:---:|:---:|
| <img src="screenshots/ui_detail.jpg" alt="Title details and episodes" width="100%" /> | <img src="screenshots/ui_addons.jpg" alt="Installed addons" width="100%" /> |

---

## 🧭 Finding things to watch

- **Board**: Continue Watching, local videos and one row per addon catalog. Filter it by type with `[ZL]` / `[ZR]`; *See all* opens a row in Discover.
- **Discover**: browse any catalog by **type**, **catalog** and **genre**. More titles load as you scroll.
- **Search** (`[Y]`): asks every enabled addon at once and shows results as they arrive. Filter by type, sort by relevance, year, rating or name, and reopen recent searches.
- **Library**: titles you added with `[X]` and everything you watched, filtered by type.

## 🧩 Adding your own addons

Any Stremio addon served over HTTP(S) can be installed, not only the ones in *Community*:

- **By URL**: open **Addons**, press `[Y]` and type the link. `https://.../manifest.json`, `stremio://...` and a plain address such as `192.168.1.20:7000` all work.
- **From the SD card**, easier for long links: put one URL per line in `sdmc:/switch/switchstream/custom_addons.txt`. The file is read at launch, or when you choose **Import from SD card** in Addons. Imported lines are commented out so an addon you uninstall stays uninstalled.

Addons that need configuring (debrid keys and so on) must be configured in a browser first; use the link their `/configure` page gives you.

---

## ▶️ YouTube

The **YouTube** section shows popular videos and searches YouTube, with filters for sort order, date and length. Press `[Y]` to search or to enter a video link. In the player, `[ZL]` changes the quality (up to 1080p). Watched videos appear in Continue Watching and can be added to the library.

**Following channels** works on the console, without an account:

- Press `[-]` on any video (or tap the channel name under it) to open its channel, then `[-]` again to follow it. To find a channel by name, search and change the *Videos* filter to *Channels*; `[X]` follows the selected one.
- The section then opens on **My channels**. Pick one to see its videos, or use `[ZL]` / `[ZR]` to switch to **New videos**, the latest from every channel you follow.
- The list is kept in `sdmc:/switch/switchstream/youtube_channels.txt`.

It needs no Google account, but it does need an [Invidious](https://invidious.io) server, a free YouTube front end that finds the video links for the console:

1. Run Invidious on a computer on your network, following its [installation guide](https://docs.invidious.io/installation/). Set up *Invidious companion* too, because videos don't play without it.
2. The guide's setup only accepts connections from the same computer. To reach it from the Switch, change `127.0.0.1:3000:3000` to `3000:3000` under `ports`.
3. In SwitchStream open **YouTube**, press `[Y]` and enter the computer's address, for example `192.168.1.20:3000`.

Public Invidious servers rarely work, because almost all of them refuse apps. If you find one that accepts them, that owner can see what you search and watch. YouTube sometimes blocks these servers; when a video won't open, the app shows the server's own error message.

---

## ✨ Main Features in v2.0.0

### ⚡ Direct Torrent Streaming (In-Memory RAM Buffer)
- **Native BitTorrent Engine**: Stream torrents directly on your Nintendo Switch into an in-memory circular RAM buffer (`torrentfs`) with intelligent piece prioritization (head and tail pieces first).
- **Zero SD Card Wear**: Video blocks are buffered dynamically in RAM, preserving the lifespan of your Switch micro-SD card.
- **Enable via Settings**: Open **Settings** and turn on **Torrent streams**.
- **TorrServer Integration**: Seamlessly switch between native on-device torrent streaming and an internal/external TorrServer instance (`http://127.0.0.1:8090`).

### 🎮 Enhanced Video Player Experience
- **5-Second Joy-Con Skips**: Tap Left / Right on the D-Pad or Joy-Cons to skip 5 seconds backward or forward.
- **Dynamic Seek Delta Badge**: Displays cumulative jump time (`+5s`, `+10s`, `-15s`) that automatically aggregates on rapid button taps.
- **Long Press `[R]` for 2x Fast-Forward**: Hold down the **`[R]`** bumper/trigger during video playback to fast-forward at smooth 2x speed.
- **Dual-Side Touch Gestures**:
  - **Swipe Up/Down on Right Side**: Adjust audio volume smoothly.
  - **Swipe Up/Down on Left Side**: Adjust screen brightness smoothly.
  - **Timeline Scrub**: Touch and drag along the player progress bar to seek with real-time delta indicators.
- **Subtitles & Audio Track Picker**: Switch subtitle languages (embedded and OpenSubtitles v3) and cycle audio tracks on the fly with `[Y]` and `[X]`.

### 📌 Continue Watching Pinned at the Top
- **Prominent Top Placement**: The "Recently Watched" row is pinned directly at the top of the Home feed for instant access to your active shows and movies.
- **Visual Progress & Time Remaining**: Displays colored progress bars and exact runtime left (e.g. `Movie • 75m left`).
- **Remove a Title**: Select it and press `[-]` (or hold it on the touch screen). In the Library, `[-]` does the same for any watched title. Titles you added to your library stay there.
- **One-Click Resume**: Click `[A]` on any recently watched item to resume playback exactly where you left off.

### 🌏 C-Drama & K-Drama Addon Support
- **Asian Streaming Providers**: Built-in compatibility and discovery for popular C-Drama and K-Drama addons (Dramayo, K-Drama Crush, KissKH, Asian stream scrapers).
- **Dedicated Category Filters**: Quick category filtering for Asian Dramas and regional content.

### 📁 Local Video Viewing
- **Offline SD Card Playback**: Drop personal video files (`.mp4`, `.mkv`, `.avi`, `.mov`) into:
  ```
  sdmc:/switch/switchstream/videos/
  ```
- **Unified Catalog & Search**: Local files are automatically scanned with thumbnail generation, watch history tracking, and global search inclusion.

### 🔍 Universal Multi-Addon Search & Bug Fixes
- **Multi-Threaded Parallel Search**: Press `[Y]` anywhere to open the native on-screen keyboard and search across all installed addons concurrently.
- **Client-Side Token Matching**: Intelligent multi-token matching catches titles from catalog providers that lack server-side search endpoints.
- **Provider Deduplication**: Combines identical movies and series across multiple addons into a single unified card showing all available stream sources.
- **Fixed Stream Resolvers**: Resolved stream aggregation fallback so addons like Streaming Catalogs properly query all installed stream scrapers (Torrentio, WebStream, FilTorrent, TorrentsDB, etc.).

### 🎨 Enhanced Catalog Loading Logic & 3D Pill Spinner
- **3D Pill Breathing Indicator**: Smooth, GPU-composited 3D pill loading animation with pulsing breathing effect.
- **Asynchronous Lazy Loading**: Multi-threaded non-blocking catalog fetching prevents UI hitching and memory bottlenecks when browsing extensive media libraries.

### 📺 Indian Live TV (250+ Channels)
- **24/7 Verified Live TV**: Direct HLS streaming for 250+ Indian Live TV channels from Zee5, SonyLIV, and MX Player with instantaneous start times and zero buffering.

### 📊 Real-Time Performance HUD & Cache Storage Cleaner
- **Live Diagnostics Overlay**: Real-time HUD displaying physical RAM consumption, poster cache size, CPU utilization, and network data throughput.
- **Granular Storage Cleaner**: View exact disk consumption of cached posters, logs, and home metadata in Settings, with one-touch cache clearing.
- **Title Takeover Protection**: Warns if launched under Album/Applet Mode (restricted to 400MB) to ensure full 3.5GB RAM access for high-definition playback.

---

## 🕹️ Controls Reference

### Navigation & Discovery
| Button | Screen | Action |
|:---:|:---:|:---|
| **D-Pad / Left Stick** | All | Navigate cards, items, and menus |
| **[A]** | All | Select / Open detail / Play stream |
| **[B]** | All | Back / Cancel / Return to Home |
| **[Y]** | All / Addons | Search / Add an addon by URL |
| **[X]** | Posters, Detail / Addons | Add to or remove from the library / Uninstall |
| **[L] / [R]** | All / Detail | Previous or next section / Previous or next season |
| **[ZL] / [ZR]** | All / Detail | Change the first filter / Filter streams by addon |
| **Up** from the first row | All | Move to the filter bar |
| **Left** from the first column | All | Move to the side menu |
| **[-]** | Board / YouTube | Reload the board / Open the channel, then follow it |
| **[+]** | All | Safely exit SwitchStream |

### In-Player Playback Controls
| Control | Action |
|:---:|:---|
| **[A]** | Play / Pause video |
| **Left / Right (D-Pad or Joy-Con)** | Skip backward / forward 5 seconds |
| **Hold [R] (Long Press)** | Fast-forward at **2x speed** |
| **Up / Down (D-Pad)** | Adjust audio volume ±5% |
| **[Y]** | Open Subtitles selector (Embedded & OpenSubtitles) |
| **[X]** | Open Audio Tracks selector |
| **[B]** | Stop playback and return to media details |

### Touchscreen Gestures
- **Tap Element**: Select or activate any poster, episode, or button directly.
- **Horizontal Swipe**: Scroll through catalog rows and category feeds smoothly.
- **Swipe Up / Down (Left Half)**: Adjust display brightness.
- **Swipe Up / Down (Right Half)**: Adjust audio volume.
- **Timeline Scrubbing**: Drag along the player progress bar to jump to any timestamp.
- **Long press**: Add a poster to the library, or uninstall an addon.

---

## 📦 Installation

### Requirements
- A Nintendo Switch running custom firmware (**Atmosphère**).
- **Application Mode (Title Takeover)**: Hold **[R]** while launching any installed game from the Switch home menu to launch the Homebrew Menu.  
  *(Do NOT launch from the Album applet to ensure full 3.5GB RAM access for video decoding).*

### Quick Install
1. Download **`switchstream.nro`** from the [GitHub Releases](https://github.com/senkuObito/switchStream/releases/latest) page.
2. Copy `switchstream.nro` to your SD card at:
   ```
   sdmc:/switch/switchstream/switchstream.nro
   ```
3. *(Optional)* Place personal offline videos into:
   ```
   sdmc:/switch/switchstream/videos/
   ```
4. *(Optional for Torrents)* Open **Settings** and turn on **Torrent streams**.
5. Launch **SwitchStream** through the Homebrew Menu and enjoy!

---

## 🛠️ Building from Source

### Prerequisites
Install [devkitPro](https://devkitpro.org/) with the required Nintendo Switch homebrew packages:

```bash
sudo dkp-pacman -S switch-dev switch-sdl2 switch-sdl2_ttf \
    switch-sdl2_image switch-freetype switch-curl \
    switch-mbedtls switch-zlib switch-libpng switch-libjpeg-turbo
```

### Compile
Clone the repository and compile with `make`:

```bash
git clone https://github.com/senkuObito/switchStream.git
cd switchStream

# Build switchstream.nro with multi-core compilation
make -j$(nproc)
```

### Deploy to Switch (FTP / nxlink)
```bash
# Upload directly via curl FTP (when ftpd is running on Switch)
curl -T switchstream.nro ftp://<SWITCH_IP>:5000/switch/switchstream/switchstream.nro

# Or upload over network using nxlink
nxlink --address <SWITCH_IP> switchstream.nro
```

---

## 🧩 Architecture

```
source/
├── main.cpp              # Entry point, memory limits, RomFS & crash handlers
├── app.h / app.cpp       # Application state machine, SDL2 renderer & gesture handler
├── ui/                   # Browsing screens, navigation, filters & drawing helpers
├── simulator/            # Stand-ins used only by the Linux simulator (make -f Makefile.linux)
├── core/
│   ├── addon_client      # Stremio JSON protocol & manifest parser
│   ├── addon_manager     # Multi-addon stream aggregator, catalog loader, search engine
│   └── library           # Watch history, resume timestamps, and bookmarks
├── net/
│   ├── http_client       # Multi-threaded libcurl networking wrapper
│   └── image_cache       # Thread-safe disk & memory poster caching
├── player/
│   ├── player.h / .cpp   # libmpv hardware video player & custom OSD
│   └── curl_stream.cpp   # Custom stream reader for mpv
└── torrent/
    ├── torrentfs.c       # In-memory BitTorrent piece caching engine
    └── torrent_stream.cpp# High-speed BitTorrent stream bridge
```

---

## 📄 License
This project is licensed under the **MIT License** — see the [LICENSE](LICENSE) file for details.

---

<p align="center">Made with ❤️ for the Nintendo Switch Homebrew Community</p>
