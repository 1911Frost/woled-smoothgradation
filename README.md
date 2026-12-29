# WOLED Smooth Gradation

Ultra-lightweight native **C++20 / DirectX 11 + DirectComposition** real-time bilateral debanding and **10-bit+ FP16** temporal dithering utility for **WOLED & OLED monitors** on Windows 11 x64.

---

## Why This Exists
Unlike LG OLED TVs (which include a hardware *Smooth Gradation* filter on their Alpha 9 processor), most desktop WOLED and QD-OLED monitors lack a hardware debanding DSP. Because OLED panels have infinite contrast and near-instantaneous pixel response, 8-bit SDR gradients (wallpapers, dark-mode UIs, web CSS gradients, compressed videos) frequently exhibit harsh concentric **color banding** — even when the GPU outputs 10-bit or 12-bit RGB.

**WOLED Smooth Gradation** eliminates 8-bit SDR gradient banding in real time on the Windows desktop and fullscreen videos with **zero anti-cheat risk** (100% documented user-mode Windows APIs, no DLL injection into `dwm.exe` or games) and **0 FPS loss in games**.

---

## Key Features
- **SwapChain-Free 10-bit+ FP16 DirectComposition Pipeline:** Renders directly into `DXGI_FORMAT_R16G16B16A16_FLOAT` with exact `SrgbToLinear()` output via `IDCompositionSurface::BeginDraw`/`EndDraw` + `WaitForCommitCompletion()`. Eliminates NVIDIA Overlay (`Alt+Z`) SwapChain hooking and removes intermediate backbuffer copies.
- **Symmetric Pair Bilateral Debanding + Curvature Guard:** Zero-sampler integer `DesktopTex.Load()` HLSL shader with symmetric pair rejection, 1px local edge guard, pure `#000000` OLED black fast-path, and 240Hz luma-adaptive TPDF dithering — smooth gradients with zero UI/text blur and zero shadow smudging.
- **Work-Area-Bounded Overlay + Zero-Realloc Fullscreen Video Expansion:** Stays strictly within the monitor's work area (`rcWork`) on the desktop to prevent Windows 11 Acrylic Taskbar smudging (and skips GPU work on Taskbar-only updates), while dynamically expanding to full monitor resolution during fullscreen videos with zero surface reallocation.
- **Smart Auto-Pause for Games (0 FPS Loss):** Automatically detects fullscreen and borderless games (with a 2-tick debounce to prevent Alt+Tab flicker), hides the overlay, and releases `IDXGIOutputDuplication` to restore Windows 11 Independent Flip (iFlip/MPO). Stays active for fullscreen browsers and video players (Chrome, Edge, Firefox, Brave, Opera, Vivaldi, Zen, VLC, mpv, MPC-HC/BE, PotPlayer).
- **Multi-Monitor OLED Auto-Detection + Live Tray Switcher:** Automatically detects popular WOLED/OLED monitors (LG UltraGear, ASUS ROG, Alienware, MSI, Gigabyte, Corsair, Acer, Samsung) and provides a **Target Monitor** submenu in the system tray to switch displays on the fly.
- **Anti-Cheat Safe & Hardened:** Uses `SetProcessMitigationPolicy(ProcessSignaturePolicy)` after D3D11 initialization to block external overlay DLLs (`nvspcap64.dll`, RTSS, etc.) without touching any other process.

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
Because the overlay uses `WDA_EXCLUDEFROMCAPTURE` to prevent Desktop Duplication feedback loops, NVIDIA ShadowPlay's Desktop Capture may treat the visible overlay as a protected window. Press `Ctrl + Alt + D` to toggle the overlay off before starting an NVIDIA Desktop recording, or use OBS Studio (Display Capture). In-game recording works normally since Auto-Pause hides the overlay automatically.

---

## Changelog
See [CHANGELOG.md](CHANGELOG.md) for the full version history.
