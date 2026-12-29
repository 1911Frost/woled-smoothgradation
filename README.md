# WOLED Smooth Gradation

A program that aims to mitigate gradient banding on WOLED monitors.

> **Compatibility Note:** This project has only been tested on the **LG UltraGear 27GS95QE-B (2560x1440 @ 240Hz WOLED)** on Windows 11 x64. Auto-detection and manual monitor selection are included for other WOLED/OLED models, but they have not been tested yet.

---

## Why This Exists
Unlike LG OLED TVs (which include a hardware *Smooth Gradation* filter on their Alpha 9 processor), most desktop WOLED and QD-OLED monitors lack a hardware debanding DSP. Because OLED panels have infinite contrast and near-instantaneous pixel response, 8-bit SDR gradients (wallpapers, dark-mode UIs, web CSS gradients, compressed videos) frequently exhibit harsh concentric **color banding** — even when the GPU outputs 10-bit or 12-bit RGB.

**WOLED Smooth Gradation** is a lightweight native **C++20 / DirectX 11 + DirectComposition** utility that smooths 8-bit SDR gradients in real time on the Windows desktop and fullscreen videos, and automatically disables itself whenever a game opens.

---

## Key Features
- **SwapChain-Free 10-bit+ FP16 DirectComposition Pipeline:** Renders directly into `DXGI_FORMAT_R16G16B16A16_FLOAT` with exact `SrgbToLinear()` output via `IDCompositionSurface::BeginDraw`/`EndDraw` + `WaitForCommitCompletion()`. Avoids NVIDIA Overlay (`Alt+Z`) SwapChain hooking and removes intermediate backbuffer copies.
- **Symmetric Pair Bilateral Debanding + Curvature Guard:** Zero-sampler integer `DesktopTex.Load()` HLSL shader with symmetric pair rejection, 1px local edge guard, pure `#000000` OLED black fast-path, and 240Hz luma-adaptive TPDF dithering — smooth gradients with zero UI/text blur and zero shadow smudging.
- **Work-Area-Bounded Overlay + Zero-Realloc Fullscreen Video Expansion:** Stays strictly within the monitor's work area (`rcWork`) on the desktop to prevent Windows 11 Acrylic Taskbar smudging (and skips GPU work on Taskbar-only updates), while dynamically expanding to full monitor resolution during fullscreen videos with zero surface reallocation.
- **Auto-Disable in Games:** Automatically detects when a fullscreen or borderless game opens (with a 2-tick debounce to prevent Alt+Tab flicker), disables the overlay, and releases `IDXGIOutputDuplication` until you return to the desktop. Stays active for fullscreen browsers and video players (Chrome, Edge, Firefox, Brave, Opera, Vivaldi, Zen, VLC, mpv, MPC-HC/BE, PotPlayer).
- **Multi-Monitor Auto-Detection + Live Tray Switcher:** Automatically detects common WOLED/OLED monitors and provides a **Target Monitor** submenu in the system tray to switch displays on the fly.

---

## Controls & Tray Menu
- `Ctrl + Alt + D` — Toggle Smooth Gradation ON / OFF
- `Ctrl + Alt + 1` — **Low** (2-stage fast pass, subtle / color work)
- `Ctrl + Alt + 2` — **Medium** (3-stage balanced UI-safe — default)
- `Ctrl + Alt + 3` — **High** (3-stage wide gradients)
- **System Tray (Right-Click):** Preset selection, Target Monitor switcher, Auto-Pause in Fullscreen Games, 240Hz Temporal Dithering, Start with Windows, Exit.
- **System Tray (Double-Click):** Quick ON / OFF toggle.

---

## Requirements
- **OS:** Windows 11 x64 (or Windows 10 2004+ with `WDA_EXCLUDEFROMCAPTURE` support)
- **GPU:** DirectX 11.1+ compatible GPU (10-bit or 12-bit RGB Full output recommended in GPU control panel)
- **Build Toolchain (if building from source):** Visual Studio 2022 / Build Tools (MSVC x64) or CMake 3.20+

---

## Building from Source

### 1-Click Build (MSVC)
Run [`build.bat`](build.bat) — it automatically locates Visual Studio Build Tools via `vswhere.exe`, compiles resources (`rc.exe`), and builds `WOLED Smooth Gradation.exe` with `/std:c++20 /O2 /GL /LTCG`.

### CMake
```bat
cmake -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

---

## Notes on Screen Recording
Because the overlay uses `WDA_EXCLUDEFROMCAPTURE` to prevent Desktop Duplication feedback loops, NVIDIA ShadowPlay's Desktop Capture may treat the visible overlay as a protected window. Press `Ctrl + Alt + D` to toggle the overlay off before starting an NVIDIA Desktop recording, or use OBS Studio (Display Capture). In-game recording works normally since the overlay disables itself automatically when a game opens.

---

## Changelog
See [CHANGELOG.md](CHANGELOG.md) for the full version history.

---

## License
Licensed under the [GNU General Public License v3.0](LICENSE).
