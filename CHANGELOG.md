# Changelog

All notable changes to **WOLED Smooth Gradation** are documented in this file.

## [1.5.2] - 2026-12-29
### Added
- Rebranded project, UI, registry startup key, and executable to **WOLED Smooth Gradation** (`WOLED Smooth Gradation.exe`).
- Broad **WOLED / OLED monitor auto-detection** supporting LG UltraGear, ASUS ROG, Alienware, MSI, Gigabyte, Corsair, Acer, and Samsung OLED displays.
- **Target Monitor** submenu in the system tray for live multi-monitor switching.
- Redesigned minimalist parallel-wave vector icons (`app_on.svg`, `app_off.svg`, `app_on.ico`, `app_off.ico`) with clean grayscale OFF state.

### Fixed
- Added `IDCompositionDevice::WaitForCommitCompletion()` after `Commit()` to eliminate browser scrolling/animation flickering.
- Removed redundant periodic `SetWindowPos` Z-order calls in `CheckFullscreenTimer()` to stop topmost toast/popup flickering.
- Added Windows 11 shell transition classes (`MultitaskingViewFrame`, `TaskSwitcherWnd`, `XamlExplorerHostIslandWindow`, `ForegroundStaging`) and a 2-tick (~700ms) debounce to Auto-Pause to eliminate Alt+Tab / window-open flicker.

---

## [1.5.1] - 2026-12-28
### Changed
- Enabled `D3D11_CREATE_DEVICE_SINGLETHREADED` to remove internal D3D11 driver mutex overhead on the dedicated render thread.
- Added `TaskbarCreated` message handling to automatically restore the tray icon if `explorer.exe` restarts.
- Added `PostMessageW(m_trayHwnd, WM_NULL, 0, 0)` after `TrackPopupMenu` for reliable tray menu dismissal.
- Clamped shader pixel coordinates in `PSMain` for guaranteed bounds safety.

---

## [1.5.0] - 2026-12-28
### Added
- **Work-Area-Bounded Overlay (`MONITORINFO::rcWork`)** with zero-reallocation dynamic expansion to full monitor resolution during fullscreen videos — eliminates Windows 11 Acrylic Taskbar smudging and skips GPU redraws on Taskbar-only updates.
- **Symmetric Pair Bilateral Debanding + Curvature Guard** (`midDiff < thresh * 0.45`) and luma-adaptive dither attenuation to eliminate spatial grain on bright gradients and protect soft Windows 11 window shadows.

---

## [1.4.0] - 2026-12-27
### Added
- Migrated presentation from `IDXGISwapChain` to **SwapChain-free `IDCompositionSurface`** (`DXGI_FORMAT_R16G16B16A16_FLOAT` + exact `SrgbToLinear()`), eliminating NVIDIA Overlay (`Alt+Z`) SwapChain hooking and removing the intermediate backbuffer copy.
- Added `SetProcessMitigationPolicy(ProcessSignaturePolicy)` (`MicrosoftSignedOnly`) after D3D11 initialization to block external overlay DLLs safely.
- Added fullscreen browser and video player exemption in Auto-Pause.
- Added adaptive 2-stage bilateral pass for the **Low** preset.

---

## [1.3.0] - 2026-12-27
### Added
- **Auto-Pause in Fullscreen / Borderless Games** (releases `IDXGIOutputDuplication` and hides overlay to restore Windows 11 Independent Flip / MPO with 0 FPS loss).
- Partial backbuffer copy via `CopySubresourceRegion` on dirty rects.

---

## [1.2.1] - 2026-12-26
### Changed
- Migrated to DirectComposition with dirty-rect partial rendering, cursor-only frame skipping, zero-sampler integer `DesktopTex.Load()`, single-`sincos` algebraic rotation, `#000000` fast-path, and a dedicated render thread.

---

## [1.2.0] - 2026-12-26
### Changed
- Rewrote HLSL shader to per-tap bilateral debanding with 1px local edge guard and out-of-bounds tap rejection; removed Gamma 2.2 override to preserve 100% original OLED contrast.
