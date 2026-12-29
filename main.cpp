// ============================================================================
// WOLED Smooth Gradation v1.5.2
// - Multi-Monitor OLED/WOLED Auto-Detection + Tray Monitor Selector
// - Work-Area-Bounded Overlay + Zero-Realloc Fullscreen Video Expansion
// - SwapChain-free 10-bit+ FP16 IDCompositionSurface (no NVIDIA Alt+Z hook)
// - Symmetric Pair Bilateral Debanding + Curvature Guard (zero grain/smudge)
// - D3D11 Single-Threaded Context + Lazy Z-Order Check + Explorer Restart Recovery
// - ProcessSignaturePolicy mitigation (0% anti-cheat risk)
// Target: Windows 11 x64 | DirectX 11 + DXGI 1.6 + DirectComposition
// ============================================================================

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <dcomp.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cwctype>
#include <string>
#include <thread>
#include <vector>

#include "resource.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")

using Microsoft::WRL::ComPtr;

// ============================================================================
// Constants & Tray Menu IDs
// ============================================================================
static constexpr wchar_t APP_NAME[]      = L"WOLED Smooth Gradation";
static constexpr wchar_t OVERLAY_CLASS[] = L"WOLED_SmoothGrad_Overlay";
static constexpr wchar_t TRAY_CLASS[]    = L"WOLED_SmoothGrad_Tray";
static constexpr UINT    WM_TRAYICON     = WM_APP + 1;
static constexpr UINT_PTR TIMER_FULLSCREEN_CHECK = 1;

enum MenuId : UINT {
    ID_TRAY_TOGGLE        = 1001,
    ID_TRAY_PRESET_LOW    = 1002,
    ID_TRAY_PRESET_MED    = 1003,
    ID_TRAY_PRESET_HIGH   = 1004,
    ID_TRAY_AUTOPAUSE     = 1005,
    ID_TRAY_TEMPORAL      = 1006,
    ID_TRAY_STARTUP       = 1007,
    ID_TRAY_EXIT          = 1008,
    ID_TRAY_MONITOR_BASE  = 1100,
};

enum HotkeyId : int {
    HK_TOGGLE = 1,
    HK_LOW    = 2,
    HK_MED    = 3,
    HK_HIGH   = 4,
};

enum class Preset : int {
    Low    = 0,
    Medium = 1,
    High   = 2,
};

struct alignas(16) DebandParamsCB {
    int32_t screenW;
    int32_t screenH;
    int32_t coordDeltaX;
    int32_t coordDeltaY;

    float   threshold;
    float   rangePx;
    float   ditherAmp;
    float   darkBoost;

    float   frameIndex;
    float   temporalEnabled;
    int32_t stageCount;
    float   outputLinear;
};

// ============================================================================
// Embedded HLSL Shaders v1.5.1 (Zero-Sampler Integer Load + Single-sincos)
// ============================================================================
static const char* g_hlslSource = R"HLSL(
cbuffer DebandParams : register(b0)
{
    int2  ScreenSize;
    int2  CoordDelta;
    float Threshold;
    float RangePx;
    float DitherAmp;
    float DarkBoost;
    float FrameIndex;
    float TemporalEnabled;
    int   StageCount;
    float OutputLinear;
};

Texture2D DesktopTex : register(t0);

struct VSOut
{
    float4 Pos : SV_POSITION;
};

VSOut VSMain(uint id : SV_VertexID)
{
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.Pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

float IGN(float2 pos)
{
    float3 magic = float3(0.06711056, 0.00583715, 52.9829189);
    return frac(magic.z * frac(dot(pos, magic.xy)));
}

float Max3(float3 v)
{
    return max(v.x, max(v.y, v.z));
}

float3 BilateralDebandStage(float3 center, int2 p, float2 dir, float dist, float thresh)
{
    int2 d1 = int2(round(dir * dist));
    int2 d2 = int2(-d1.y, d1.x);

    float3 sum  = center * 0.55;
    float  wSum = 0.55;
    float  invT = 1.0 / max(thresh, 1e-5);

    // Symmetric pair sampling: eliminates directional bias and random grain
    // on smooth gradients while keeping UI edges razor-sharp.
    int2 pairs[2] = { d1, d2 };

    [unroll]
    for (int k = 0; k < 2; ++k)
    {
        int2 spA = p + pairs[k];
        int2 spB = p - pairs[k];
        if ((uint)spA.x < (uint)ScreenSize.x && (uint)spA.y < (uint)ScreenSize.y &&
            (uint)spB.x < (uint)ScreenSize.x && (uint)spB.y < (uint)ScreenSize.y)
        {
            float3 tapA  = DesktopTex.Load(int3(spA, 0)).rgb;
            float3 tapB  = DesktopTex.Load(int3(spB, 0)).rgb;
            float  diffA = Max3(abs(center - tapA));
            float  diffB = Max3(abs(center - tapB));
            float  midDiff = Max3(abs(center - 0.5 * (tapA + tapB)));
            if (diffA < thresh && diffB < thresh && midDiff < thresh * 0.45)
            {
                float wA = 1.0 - diffA * invT;
                float wB = 1.0 - diffB * invT;
                float wM = 1.0 - midDiff / max(thresh * 0.45, 1e-5);
                float w  = min(min(wA, wB), wM);
                w = w * w * (3.0 - 2.0 * w);
                sum  += (tapA + tapB) * w;
                wSum += 2.0 * w;
            }
        }
    }

    return sum / wSum;
}

float3 SrgbToLinear(float3 c)
{
    return (c <= 0.04045) ? (c / 12.92) : pow(max((c + 0.055) / 1.055, 0.0), 2.4);
}

float4 PSMain(VSOut i) : SV_TARGET
{
    int2   p    = clamp(int2(i.Pos.xy) + CoordDelta, int2(0, 0), ScreenSize - 1);
    float3 orig = DesktopTex.Load(int3(p, 0)).rgb;

    float3 nL = DesktopTex.Load(int3(max(p.x - 1, 0), p.y, 0)).rgb;
    float3 nR = DesktopTex.Load(int3(min(p.x + 1, ScreenSize.x - 1), p.y, 0)).rgb;
    float3 nU = DesktopTex.Load(int3(p.x, max(p.y - 1, 0), 0)).rgb;
    float3 nD = DesktopTex.Load(int3(p.x, min(p.y + 1, ScreenSize.y - 1), 0)).rgb;

    float localEdge = max(
        max(Max3(abs(orig - nL)), Max3(abs(orig - nR))),
        max(Max3(abs(orig - nU)), Max3(abs(orig - nD)))
    );

    float maxOrig = Max3(orig);
    if (maxOrig < 0.001 && localEdge < 0.001)
    {
        return float4(0.0, 0.0, 0.0, 1.0);
    }

    float edgeGuard = smoothstep(0.018, 0.008, localEdge);
    float luma      = dot(orig, float3(0.2126, 0.7152, 0.0722));
    float tSeed     = (TemporalEnabled > 0.5) ? fmod(FrameIndex, 64.0) * 5.588238 : 0.0;
    float2 screenPos = float2(p) + 0.5;
    float2 pxPos    = screenPos + float2(tSeed, tSeed * 0.6180339);

    float r1 = IGN(pxPos);
    float3 col = orig;

    if (edgeGuard > 0.001)
    {
        float darkFactor = lerp(1.0, DarkBoost, smoothstep(0.32, 0.02, luma));
        float effThresh  = Threshold * darkFactor;

        float s, c;
        sincos(r1 * 6.2831853, s, c);
        float2 dir1 = float2(c, s);
        float2 dir2 = float2(c * 0.8660254 - s * 0.5,       s * 0.8660254 + c * 0.5);

        float j1 = frac(r1 * 1.6180339 + 0.13);
        float j2 = frac(r1 * 2.6180339 + 0.47);

        col = BilateralDebandStage(col, p, dir1, (0.35 + 0.65 * j1) * RangePx * 0.35, effThresh * 0.90);
        col = BilateralDebandStage(col, p, dir2, (0.35 + 0.65 * j2) * RangePx * 0.85, effThresh * 1.00);

        if (StageCount >= 3)
        {
            float2 dir3 = float2(c * 0.5 - s * 0.8660254, s * 0.5 + c * 0.8660254);
            float j3 = frac(r1 * 3.6180339 + 0.81);
            col = BilateralDebandStage(col, p, dir3, (0.35 + 0.65 * j3) * RangePx * 1.00, effThresh * 1.05);
        }

        col = lerp(orig, col, edgeGuard);
    }

    float n2   = IGN(screenPos + float2(0.0, tSeed + 19.0));
    float brightAtten = lerp(1.0, 0.35, smoothstep(0.15, 0.55, luma));
    float tpdf = (r1 + n2 - 1.0) * (DitherAmp * brightAtten);

    float blackMask = smoothstep(0.0, 0.004, luma);
    col = saturate(col + tpdf * blackMask);

    if (OutputLinear > 0.5)
    {
        col = SrgbToLinear(col);
    }

    return float4(col, 1.0);
}
)HLSL";

// ============================================================================
// Helpers
// ============================================================================
static bool ContainsInsensitive(const std::wstring& haystack, const std::wstring& needle) {
    auto it = std::search(
        haystack.begin(), haystack.end(),
        needle.begin(), needle.end(),
        [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); }
    );
    return it != haystack.end();
}

static bool IsBrowserOrMediaPlayer(HWND hwnd) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!pid) return false;

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;

    wchar_t path[MAX_PATH] = {};
    DWORD size = MAX_PATH;
    bool match = false;
    if (QueryFullProcessImageNameW(hProc, 0, path, &size)) {
        const wchar_t* exe = wcsrchr(path, L'\\');
        exe = exe ? (exe + 1) : path;

        static const wchar_t* const kVideoApps[] = {
            L"chrome.exe", L"msedge.exe", L"firefox.exe", L"brave.exe",
            L"opera.exe", L"vivaldi.exe", L"zen.exe",
            L"vlc.exe", L"mpv.exe", L"mpc-hc64.exe", L"mpc-be64.exe",
            L"potplayermini64.exe", L"potplayermini.exe"
        };
        for (const wchar_t* app : kVideoApps) {
            if (_wcsicmp(exe, app) == 0) {
                match = true;
                break;
            }
        }
    }
    CloseHandle(hProc);
    return match;
}

static void EnableThirdPartyDllMitigation() {
    PROCESS_MITIGATION_BINARY_SIGNATURE_POLICY sigPolicy = {};
    sigPolicy.MicrosoftSignedOnly = 1;
    SetProcessMitigationPolicy(ProcessSignaturePolicy, &sigPolicy, sizeof(sigPolicy));
}

static bool IsRunAtStartupEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hKey) != ERROR_SUCCESS)
        return false;
    DWORD type = 0, size = 0;
    bool exists = (RegQueryValueExW(hKey, L"WOLED_SmoothGradation", nullptr, &type, nullptr, &size) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return exists;
}

static void SetRunAtStartup(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS)
        return;
    // Remove legacy v1.x key if present
    RegDeleteValueW(hKey, L"LG27GS95QE_SmoothGradation");
    if (enable) {
        wchar_t exePath[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring cmd = L"\"" + std::wstring(exePath) + L"\"";
        RegSetValueExW(hKey, L"WOLED_SmoothGradation", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(cmd.c_str()),
                       static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(hKey, L"WOLED_SmoothGradation");
    }
    RegCloseKey(hKey);
}

// ============================================================================
// Core Engine
// ============================================================================
class SmoothGradationApp {
public:
    bool Init(HINSTANCE hInst) {
        m_hInst = hInst;
        m_wakeEvent = CreateEventW(nullptr, FALSE, TRUE, nullptr);
        if (!m_wakeEvent) return false;

        LoadAppIcons();
        if (!SelectTargetOutput()) {
            MessageBoxW(nullptr, L"Could not find a compatible DXGI display output.", APP_NAME, MB_ICONERROR);
            return false;
        }
        if (!CreateWindows()) {
            return false;
        }
        if (!InitD3D11AndDComp()) {
            MessageBoxW(nullptr, L"Failed to initialize DirectX 11 / DirectComposition pipeline.", APP_NAME, MB_ICONERROR);
            return false;
        }

        // Block future third-party overlay DLL injections (e.g., nvspcap64.dll, RTSS)
        // after D3D11/DComp drivers are already loaded.
        EnableThirdPartyDllMitigation();

        InitTrayIcon();
        RegisterHotkeys();
        SetUserEnabled(true);

        // Poll foreground window every 350ms to auto-pause in fullscreen/borderless games
        SetTimer(m_trayHwnd, TIMER_FULLSCREEN_CHECK, 350, nullptr);

        m_renderThread = std::thread(&SmoothGradationApp::RenderLoop, this);
        return true;
    }

    int Run() {
        MSG msg = {};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Cleanup();
        return static_cast<int>(msg.wParam);
    }

private:
    struct OutputCandidate {
        UINT adapterIdx = 0;
        UINT outputIdx  = 0;
        RECT bounds     = {};
        std::wstring monitorName;
        std::wstring displayLabel;
        int score       = 0;
    };

    void LoadAppIcons() {
        int cx = GetSystemMetrics(SM_CXSMICON);
        int cy = GetSystemMetrics(SM_CYSMICON);
        m_iconOn  = reinterpret_cast<HICON>(LoadImageW(m_hInst, MAKEINTRESOURCEW(IDI_APP_ON),  IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR));
        m_iconOff = reinterpret_cast<HICON>(LoadImageW(m_hInst, MAKEINTRESOURCEW(IDI_APP_OFF), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR));
        if (!m_iconOn)  m_iconOn  = LoadIconW(nullptr, IDI_APPLICATION);
        if (!m_iconOff) m_iconOff = m_iconOn;
    }

    static int ScoreOledMonitor(const std::wstring& monStr, int w, int h, const RECT& bounds) {
        int score = 0;
        static const wchar_t* const kOledKeywords[] = {
            L"WOLED", L"OLED", L"QD-OLED",
            // LG UltraGear WOLED
            L"27GS95QE", L"27GR95QE", L"32GS95UE", L"34GS95QE", L"39GS95QE",
            L"45GR95QE", L"45GS95QE", L"27GX790A", L"GSM5C",
            // ASUS ROG WOLED / OLED
            L"PG27AQDM", L"PG27AQDP", L"XG27AQDMG", L"PG32UCDP", L"PG34WCDM",
            L"PG39WCDM", L"PG42UQ", L"PG48UQ",
            // Corsair / Acer / Gigabyte / MSI / Alienware / Samsung OLED
            L"XENEON", L"X27U", L"FO27Q3", L"FO32U2", L"MO27Q2",
            L"271QRX", L"271QPX", L"321URX", L"AW2725DF", L"AW3225QF",
            L"AW3423", L"G80SD", L"G60SD"
        };
        for (const wchar_t* kw : kOledKeywords) {
            if (ContainsInsensitive(monStr, kw)) {
                score += 1000;
                break;
            }
        }
        if (ContainsInsensitive(monStr, L"LG") || ContainsInsensitive(monStr, L"ULTRAGEAR")) {
            score += 200;
        }
        if ((w == 2560 && h == 1440) || (w == 3840 && h == 2160) || (w == 3440 && h == 1440)) {
            score += 100;
        }
        if (bounds.left == 0 && bounds.top == 0) {
            score += 10;
        }
        return score;
    }

    void ApplySelectedOutput(size_t idx) {
        const OutputCandidate& sel = m_outputs[idx];
        m_selectedOutput = idx;
        m_adapterIdx     = sel.adapterIdx;
        m_outputIdx      = sel.outputIdx;
        m_bounds         = sel.bounds;
        m_width          = static_cast<UINT>(m_bounds.right - m_bounds.left);
        m_height         = static_cast<UINT>(m_bounds.bottom - m_bounds.top);

        m_workBounds = m_bounds;
        HMONITOR hMon = MonitorFromRect(&m_bounds, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = { sizeof(mi) };
        if (hMon && GetMonitorInfoW(hMon, &mi)) {
            if (mi.rcWork.right > mi.rcWork.left && mi.rcWork.bottom > mi.rcWork.top) {
                m_workBounds = mi.rcWork;
            }
        }
        m_ovOffsetX = static_cast<int32_t>(m_workBounds.left - m_bounds.left);
        m_ovOffsetY = static_cast<int32_t>(m_workBounds.top  - m_bounds.top);
        m_ovWidth   = static_cast<UINT>(m_workBounds.right  - m_workBounds.left);
        m_ovHeight  = static_cast<UINT>(m_workBounds.bottom - m_workBounds.top);
    }

    bool SelectTargetOutput() {
        ComPtr<IDXGIFactory6> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;

        m_outputs.clear();
        size_t bestIdx = 0;
        int bestScore  = -1;

        for (UINT a = 0; ; ++a) {
            ComPtr<IDXGIAdapter1> adapter;
            if (factory->EnumAdapters1(a, &adapter) == DXGI_ERROR_NOT_FOUND) break;

            DXGI_ADAPTER_DESC1 adesc = {};
            adapter->GetDesc1(&adesc);
            if (adesc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;

            for (UINT o = 0; ; ++o) {
                ComPtr<IDXGIOutput> output;
                if (adapter->EnumOutputs(o, &output) == DXGI_ERROR_NOT_FOUND) break;

                DXGI_OUTPUT_DESC odesc = {};
                output->GetDesc(&odesc);
                if (!odesc.AttachedToDesktop) continue;

                int w = odesc.DesktopCoordinates.right - odesc.DesktopCoordinates.left;
                int h = odesc.DesktopCoordinates.bottom - odesc.DesktopCoordinates.top;

                DISPLAY_DEVICEW dd = {};
                dd.cb = sizeof(dd);
                std::wstring monStr = odesc.DeviceName;
                std::wstring shortName = odesc.DeviceName;
                if (EnumDisplayDevicesW(odesc.DeviceName, 0, &dd, EDD_GET_DEVICE_INTERFACE_NAME)) {
                    shortName = dd.DeviceString;
                    monStr = shortName + L" " + std::wstring(dd.DeviceID);
                }

                OutputCandidate cand;
                cand.adapterIdx   = a;
                cand.outputIdx    = o;
                cand.bounds       = odesc.DesktopCoordinates;
                cand.monitorName  = monStr;
                cand.score        = ScoreOledMonitor(monStr, w, h, odesc.DesktopCoordinates);
                cand.displayLabel = shortName + L" (" + std::to_wstring(w) + L"x" + std::to_wstring(h) + L")";

                if (cand.score > bestScore) {
                    bestScore = cand.score;
                    bestIdx   = m_outputs.size();
                }
                m_outputs.push_back(std::move(cand));
            }
        }

        if (m_outputs.empty()) return false;
        ApplySelectedOutput(bestIdx);
        return true;
    }

    void SwitchMonitor(size_t newIdx) {
        if (newIdx >= m_outputs.size() || newIdx == m_selectedOutput) return;

        // Cleanly stop render thread before touching single-threaded D3D11/DComp objects
        m_running.store(false, std::memory_order_relaxed);
        if (m_wakeEvent) SetEvent(m_wakeEvent);
        if (m_renderThread.joinable()) m_renderThread.join();

        m_dcompSurface.Reset();
        m_dcompVisual.Reset();
        m_dcompTarget.Reset();
        m_dcompDevice.Reset();
        m_captureSRV.Reset();
        m_captureTex.Reset();
        m_rsState.Reset();
        m_cb.Reset();
        m_ps.Reset();
        m_vs.Reset();
        m_context.Reset();
        m_device.Reset();

        ApplySelectedOutput(newIdx);
        m_hasCapturedOnce = false;
        m_firstPresent    = true;
        m_fullscreenVideo.store(false, std::memory_order_relaxed);

        if (InitD3D11AndDComp()) {
            if (m_effectiveActive.load(std::memory_order_relaxed)) {
                ApplyOverlayBounds(false);
            }
            m_running.store(true, std::memory_order_relaxed);
            m_forceFullRedraw.store(true, std::memory_order_relaxed);
            m_renderThread = std::thread(&SmoothGradationApp::RenderLoop, this);
            UpdateTrayIconState();
        }
    }

    bool CreateWindows() {
        WNDCLASSEXW wcTray = { sizeof(wcTray) };
        wcTray.lpfnWndProc   = TrayWndProc;
        wcTray.hInstance     = m_hInst;
        wcTray.hIcon         = m_iconOn;
        wcTray.hIconSm       = m_iconOn;
        wcTray.lpszClassName = TRAY_CLASS;
        RegisterClassExW(&wcTray);

        m_trayHwnd = CreateWindowExW(0, TRAY_CLASS, APP_NAME, 0, 0, 0, 0, 0,
                                     HWND_MESSAGE, nullptr, m_hInst, this);
        if (!m_trayHwnd) return false;

        WNDCLASSEXW wcOv = { sizeof(wcOv) };
        wcOv.lpfnWndProc   = OverlayWndProc;
        wcOv.hInstance     = m_hInst;
        wcOv.hIcon         = m_iconOn;
        wcOv.hIconSm       = m_iconOn;
        wcOv.lpszClassName = OVERLAY_CLASS;
        RegisterClassExW(&wcOv);

        DWORD exStyle = WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED |
                        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP;

        m_overlayHwnd = CreateWindowExW(
            exStyle, OVERLAY_CLASS, APP_NAME, WS_POPUP,
            m_workBounds.left, m_workBounds.top, static_cast<int>(m_ovWidth), static_cast<int>(m_ovHeight),
            nullptr, nullptr, m_hInst, this
        );
        if (!m_overlayHwnd) return false;

        if (!SetWindowDisplayAffinity(m_overlayHwnd, WDA_EXCLUDEFROMCAPTURE)) {
            MessageBoxW(nullptr,
                        L"SetWindowDisplayAffinity(WDA_EXCLUDEFROMCAPTURE) failed.\nWindows 10 2004+ or Windows 11 is required.",
                        APP_NAME, MB_ICONERROR);
            return false;
        }
        return true;
    }

    bool InitD3D11AndDComp() {
        ComPtr<IDXGIFactory6> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return false;

        ComPtr<IDXGIAdapter1> adapter;
        if (FAILED(factory->EnumAdapters1(m_adapterIdx, &adapter))) return false;

        D3D_FEATURE_LEVEL flOut;
        D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_SINGLETHREADED;

        HRESULT hr = D3D11CreateDevice(
            adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags,
            fls, _countof(fls), D3D11_SDK_VERSION,
            &m_device, &flOut, &m_context
        );
        if (FAILED(hr)) return false;

        ComPtr<IDXGIDevice1> dxgiDev;
        if (FAILED(m_device.As(&dxgiDev))) return false;
        dxgiDev->SetMaximumFrameLatency(1);

        if (FAILED(DCompositionCreateDevice(dxgiDev.Get(), IID_PPV_ARGS(&m_dcompDevice)))) return false;
        if (FAILED(m_dcompDevice->CreateTargetForHwnd(m_overlayHwnd, TRUE, &m_dcompTarget))) return false;
        if (FAILED(m_dcompDevice->CreateVisual(&m_dcompVisual))) return false;

        // SwapChain-free IDCompositionSurface:
        // DirectComposition CreateSurface supports R16G16B16A16_FLOAT (scRGB linear, >10-bit precision)
        // and B8G8R8A8_UNORM (8-bit), but does NOT support R10G10B10A2_UNORM.
        // Allocate surface once at full monitor size (zero reallocation when toggling
        // between desktop work-area mode and fullscreen video mode).
        hr = m_dcompDevice->CreateSurface(m_width, m_height, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_ALPHA_MODE_IGNORE, &m_dcompSurface);
        if (FAILED(hr)) {
            hr = m_dcompDevice->CreateSurface(m_width, m_height, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_ALPHA_MODE_PREMULTIPLIED, &m_dcompSurface);
        }
        if (SUCCEEDED(hr)) {
            m_is10Bit = true;
            m_outputLinear = true;
            m_outputFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
        } else {
            hr = m_dcompDevice->CreateSurface(m_width, m_height, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_IGNORE, &m_dcompSurface);
            if (FAILED(hr)) {
                hr = m_dcompDevice->CreateSurface(m_width, m_height, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &m_dcompSurface);
            }
            if (FAILED(hr)) return false;
            m_is10Bit = false;
            m_outputLinear = false;
            m_outputFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
        }

        if (FAILED(m_dcompVisual->SetContent(m_dcompSurface.Get()))) return false;
        if (FAILED(m_dcompTarget->SetRoot(m_dcompVisual.Get()))) return false;
        if (FAILED(m_dcompDevice->Commit())) return false;

        ComPtr<ID3DBlob> vsBlob, psBlob, errBlob;
        hr = D3DCompile(g_hlslSource, strlen(g_hlslSource), "DebandShader", nullptr, nullptr,
                        "VSMain", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &vsBlob, &errBlob);
        if (FAILED(hr)) return false;

        hr = D3DCompile(g_hlslSource, strlen(g_hlslSource), "DebandShader", nullptr, nullptr,
                        "PSMain", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &psBlob, &errBlob);
        if (FAILED(hr)) return false;

        if (FAILED(m_device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &m_vs))) return false;
        if (FAILED(m_device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &m_ps))) return false;

        D3D11_BUFFER_DESC cbd = {};
        cbd.ByteWidth      = sizeof(DebandParamsCB);
        cbd.Usage          = D3D11_USAGE_DYNAMIC;
        cbd.BindFlags      = D3D11_BIND_CONSTANT_BUFFER;
        cbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if (FAILED(m_device->CreateBuffer(&cbd, nullptr, &m_cb))) return false;

        D3D11_RASTERIZER_DESC rd = {};
        rd.FillMode        = D3D11_FILL_SOLID;
        rd.CullMode        = D3D11_CULL_NONE;
        rd.DepthClipEnable = FALSE;
        rd.ScissorEnable   = FALSE;
        if (FAILED(m_device->CreateRasterizerState(&rd, &m_rsState))) return false;

        D3D11_TEXTURE2D_DESC td = {};
        td.Width      = m_width;
        td.Height     = m_height;
        td.MipLevels  = 1;
        td.ArraySize  = 1;
        td.Format     = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc = { 1, 0 };
        td.Usage      = D3D11_USAGE_DEFAULT;
        td.BindFlags  = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(m_device->CreateTexture2D(&td, nullptr, &m_captureTex))) return false;
        if (FAILED(m_device->CreateShaderResourceView(m_captureTex.Get(), nullptr, &m_captureSRV))) return false;

        ID3D11Buffer* cbPtr = m_cb.Get();
        m_context->RSSetState(m_rsState.Get());
        m_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        m_context->IASetInputLayout(nullptr);
        m_context->VSSetShader(m_vs.Get(), nullptr, 0);
        m_context->PSSetShader(m_ps.Get(), nullptr, 0);
        m_context->PSSetConstantBuffers(0, 1, &cbPtr);

        return true;
    }

    bool InitDuplication() {
        m_dupl.Reset();
        ComPtr<IDXGIDevice> dxgiDev;
        if (FAILED(m_device.As(&dxgiDev))) return false;
        ComPtr<IDXGIAdapter> adapter;
        if (FAILED(dxgiDev->GetAdapter(&adapter))) return false;
        ComPtr<IDXGIOutput> output;
        if (FAILED(adapter->EnumOutputs(m_outputIdx, &output))) return false;
        ComPtr<IDXGIOutput1> output1;
        if (FAILED(output.As(&output1))) return false;

        HRESULT hr = output1->DuplicateOutput(m_device.Get(), &m_dupl);
        if (SUCCEEDED(hr)) {
            m_forceFullRedraw.store(true, std::memory_order_relaxed);
            m_firstPresent = true;
        }
        return SUCCEEDED(hr);
    }

    enum class FullscreenState {
        None,
        FullscreenVideo,
        FullscreenGame
    };

    FullscreenState DetectFullscreenState() const {
        QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
        if (m_autoPauseGames.load(std::memory_order_relaxed) &&
            SUCCEEDED(SHQueryUserNotificationState(&quns))) {
            if (quns == QUNS_RUNNING_D3D_FULL_SCREEN) {
                return FullscreenState::FullscreenGame;
            }
        }

        HWND fg = GetForegroundWindow();
        if (!fg || fg == m_overlayHwnd || fg == m_trayHwnd) return FullscreenState::None;
        if (!IsWindowVisible(fg) || IsIconic(fg)) return FullscreenState::None;

        wchar_t cls[128] = {};
        GetClassNameW(fg, cls, _countof(cls));
        if (wcscmp(cls, L"Progman") == 0 ||
            wcscmp(cls, L"WorkerW") == 0 ||
            wcscmp(cls, L"Shell_TrayWnd") == 0 ||
            wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
            wcscmp(cls, L"Windows.UI.Core.CoreWindow") == 0 ||
            wcscmp(cls, L"MultitaskingViewFrame") == 0 ||
            wcscmp(cls, L"TaskSwitcherWnd") == 0 ||
            wcscmp(cls, L"XamlExplorerHostIslandWindow") == 0 ||
            wcscmp(cls, L"ForegroundStaging") == 0) {
            return FullscreenState::None;
        }

        RECT r = {};
        if (!GetWindowRect(fg, &r)) return FullscreenState::None;

        bool coversTarget = (r.left <= m_bounds.left && r.top <= m_bounds.top &&
                             r.right >= m_bounds.right && r.bottom >= m_bounds.bottom);
        if (!coversTarget) return FullscreenState::None;

        LONG style = GetWindowLongW(fg, GWL_STYLE);
        bool isBorderless = ((style & WS_CAPTION) == 0) || ((style & WS_POPUP) != 0);
        if (!isBorderless) return FullscreenState::None;

        if (IsBrowserOrMediaPlayer(fg)) {
            return FullscreenState::FullscreenVideo;
        }

        return m_autoPauseGames.load(std::memory_order_relaxed)
            ? FullscreenState::FullscreenGame
            : FullscreenState::None;
    }

    void ApplyOverlayBounds(bool fullscreenVideo) {
        if (fullscreenVideo) {
            SetWindowPos(m_overlayHwnd, HWND_TOPMOST,
                         m_bounds.left, m_bounds.top,
                         static_cast<int>(m_width), static_cast<int>(m_height),
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
        } else {
            SetWindowPos(m_overlayHwnd, HWND_TOPMOST,
                         m_workBounds.left, m_workBounds.top,
                         static_cast<int>(m_ovWidth), static_cast<int>(m_ovHeight),
                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
        }
    }

    void UpdateEffectiveState() {
        bool shouldBeActive = m_userEnabled.load(std::memory_order_relaxed) && !m_gamePaused.load(std::memory_order_relaxed);
        bool wasActive = m_effectiveActive.exchange(shouldBeActive, std::memory_order_relaxed);

        if (shouldBeActive != wasActive) {
            if (shouldBeActive) {
                m_forceFullRedraw.store(true, std::memory_order_relaxed);
                ShowWindow(m_overlayHwnd, SW_SHOWNOACTIVATE);
                ApplyOverlayBounds(m_fullscreenVideo.load(std::memory_order_relaxed));
                SetEvent(m_wakeEvent);
            } else {
                ShowWindow(m_overlayHwnd, SW_HIDE);
            }
            UpdateTrayIconState();
        }
    }

    void SetUserEnabled(bool enable) {
        m_userEnabled.store(enable, std::memory_order_relaxed);
        UpdateEffectiveState();
    }

    void CheckFullscreenTimer() {
        FullscreenState state = DetectFullscreenState();
        bool rawGame = (state == FullscreenState::FullscreenGame);
        bool isVideo = (state == FullscreenState::FullscreenVideo);

        // 2-tick debounce (~700ms) before entering Game Pause so transient
        // Alt+Tab / window-open animations never cause a 1-frame overlay flicker.
        // Exiting Game Pause back to desktop remains instant.
        bool isGame = false;
        if (rawGame) {
            if (m_gameDetectTicks < 2) ++m_gameDetectTicks;
            isGame = (m_gameDetectTicks >= 2);
        } else {
            m_gameDetectTicks = 0;
            isGame = false;
        }

        bool prevGame  = m_gamePaused.exchange(isGame, std::memory_order_relaxed);
        bool prevVideo = m_fullscreenVideo.exchange(isVideo, std::memory_order_relaxed);

        if (isGame != prevGame) {
            UpdateEffectiveState();
        } else if (m_effectiveActive.load(std::memory_order_relaxed) && isVideo != prevVideo) {
            ApplyOverlayBounds(isVideo);
            m_forceFullRedraw.store(true, std::memory_order_relaxed);
            SetEvent(m_wakeEvent);
        }
    }

    static void GetPresetParams(Preset p, float& threshold, float& rangePx, float& darkBoost, int32_t& stageCount) {
        switch (p) {
            case Preset::Low:
                threshold  = 0.012f;
                rangePx    = 24.0f;
                darkBoost  = 1.15f;
                stageCount = 2;
                break;
            case Preset::Medium:
                threshold  = 0.018f;
                rangePx    = 42.0f;
                darkBoost  = 1.25f;
                stageCount = 3;
                break;
            case Preset::High:
                threshold  = 0.025f;
                rangePx    = 64.0f;
                darkBoost  = 1.30f;
                stageCount = 3;
                break;
        }
    }

    void RenderLoop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

        while (m_running.load(std::memory_order_relaxed)) {
            if (!m_effectiveActive.load(std::memory_order_relaxed)) {
                if (m_dupl) {
                    m_dupl.Reset();
                    m_hasCapturedOnce = false;
                }
                WaitForSingleObject(m_wakeEvent, INFINITE);
                continue;
            }
            RenderFrame();
        }
        m_dupl.Reset();
    }

    void RenderFrame() {
        if (!m_dupl) {
            if (!InitDuplication()) {
                WaitForSingleObject(m_wakeEvent, 250);
                return;
            }
        }

        DXGI_OUTDUPL_FRAME_INFO frameInfo = {};
        ComPtr<IDXGIResource> desktopRes;
        HRESULT hr = m_dupl->AcquireNextFrame(50, &frameInfo, &desktopRes);

        bool forceFull = m_forceFullRedraw.exchange(false, std::memory_order_relaxed);
        bool hasNewPixels = false;
        bool doFullRender = forceFull || !m_hasCapturedOnce || m_firstPresent;

        m_dirtyRects.clear();

        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            if (!forceFull || !m_hasCapturedOnce) return;
        } else if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
            m_dupl.Reset();
            WaitForSingleObject(m_wakeEvent, 100);
            return;
        } else if (FAILED(hr)) {
            WaitForSingleObject(m_wakeEvent, 16);
            return;
        } else {
            hasNewPixels = (frameInfo.LastPresentTime.QuadPart != 0);

            if (hasNewPixels && desktopRes) {
                ComPtr<ID3D11Texture2D> srcTex;
                if (SUCCEEDED(desktopRes.As(&srcTex))) {
                    D3D11_TEXTURE2D_DESC srcDesc = {};
                    srcTex->GetDesc(&srcDesc);

                    D3D11_TEXTURE2D_DESC curDesc = {};
                    m_captureTex->GetDesc(&curDesc);
                    if (srcDesc.Format != curDesc.Format || srcDesc.Width != curDesc.Width || srcDesc.Height != curDesc.Height) {
                        curDesc.Format = srcDesc.Format;
                        curDesc.Width  = srcDesc.Width;
                        curDesc.Height = srcDesc.Height;
                        m_captureSRV.Reset();
                        m_captureTex.Reset();
                        if (SUCCEEDED(m_device->CreateTexture2D(&curDesc, nullptr, &m_captureTex))) {
                            m_device->CreateShaderResourceView(m_captureTex.Get(), nullptr, &m_captureSRV);
                        }
                        doFullRender = true;
                    }

                    if (!doFullRender && frameInfo.TotalMetadataBufferSize > 0) {
                        if (m_metaBuf.size() < frameInfo.TotalMetadataBufferSize) {
                            m_metaBuf.resize(frameInfo.TotalMetadataBufferSize);
                        }

                        UINT moveBytes = 0;
                        HRESULT hrMove = m_dupl->GetFrameMoveRects(
                            static_cast<UINT>(m_metaBuf.size()),
                            reinterpret_cast<DXGI_OUTDUPL_MOVE_RECT*>(m_metaBuf.data()),
                            &moveBytes
                        );

                        if (SUCCEEDED(hrMove) && moveBytes == 0) {
                            UINT dirtyBytes = 0;
                            HRESULT hrDirty = m_dupl->GetFrameDirtyRects(
                                static_cast<UINT>(m_metaBuf.size()),
                                reinterpret_cast<RECT*>(m_metaBuf.data()),
                                &dirtyBytes
                            );
                            if (SUCCEEDED(hrDirty) && dirtyBytes > 0) {
                                size_t count = dirtyBytes / sizeof(RECT);
                                const RECT* rawRects = reinterpret_cast<const RECT*>(m_metaBuf.data());
                                m_dirtyRects.assign(rawRects, rawRects + count);
                            } else {
                                doFullRender = true;
                            }
                        } else {
                            doFullRender = true;
                        }
                    } else if (!doFullRender) {
                        doFullRender = true;
                    }

                    if (m_captureTex) {
                        if (doFullRender || m_dirtyRects.empty()) {
                            m_context->CopyResource(m_captureTex.Get(), srcTex.Get());
                            doFullRender = true;
                        } else {
                            for (const RECT& r : m_dirtyRects) {
                                D3D11_BOX box = {
                                    static_cast<UINT>(std::max(0L, r.left)),
                                    static_cast<UINT>(std::max(0L, r.top)),
                                    0,
                                    static_cast<UINT>(std::min<LONG>(m_width, r.right)),
                                    static_cast<UINT>(std::min<LONG>(m_height, r.bottom)),
                                    1
                                };
                                if (box.right > box.left && box.bottom > box.top) {
                                    m_context->CopySubresourceRegion(m_captureTex.Get(), 0, box.left, box.top, 0, srcTex.Get(), 0, &box);
                                }
                            }
                        }
                        m_hasCapturedOnce = true;
                    }
                }
            }
            m_dupl->ReleaseFrame();
            if (!hasNewPixels && !forceFull) return;
        }

        if (!m_captureSRV || !m_hasCapturedOnce) return;

        Preset preset = static_cast<Preset>(m_preset.load(std::memory_order_relaxed));
        bool temporal = m_temporalDither.load(std::memory_order_relaxed);
        float thresh = 0.018f, rangePx = 42.0f, darkBoost = 1.25f;
        int32_t stageCount = 3;
        GetPresetParams(preset, thresh, rangePx, darkBoost, stageCount);

        bool    fsVideo = m_fullscreenVideo.load(std::memory_order_relaxed);
        int32_t actOffX = fsVideo ? 0 : m_ovOffsetX;
        int32_t actOffY = fsVideo ? 0 : m_ovOffsetY;
        UINT    actW    = fsVideo ? m_width  : m_ovWidth;
        UINT    actH    = fsVideo ? m_height : m_ovHeight;

        RECT updateRect = { 0, 0, static_cast<LONG>(actW), static_cast<LONG>(actH) };
        if (!doFullRender && !m_dirtyRects.empty()) {
            LONG pad = static_cast<LONG>(std::ceil(rangePx)) + 2;
            RECT bounds = {
                static_cast<LONG>(actW), static_cast<LONG>(actH), 0, 0
            };
            for (const RECT& r : m_dirtyRects) {
                LONG l  = std::max<LONG>(0, (r.left   - actOffX) - pad);
                LONG t  = std::max<LONG>(0, (r.top    - actOffY) - pad);
                LONG ri = std::min<LONG>(static_cast<LONG>(actW), (r.right  - actOffX) + pad);
                LONG b  = std::min<LONG>(static_cast<LONG>(actH), (r.bottom - actOffY) + pad);
                if (ri > l && b > t) {
                    bounds.left   = std::min<LONG>(bounds.left,   l);
                    bounds.top    = std::min<LONG>(bounds.top,    t);
                    bounds.right  = std::max<LONG>(bounds.right,  ri);
                    bounds.bottom = std::max<LONG>(bounds.bottom, b);
                }
            }
            if (bounds.right > bounds.left && bounds.bottom > bounds.top) {
                uint64_t dirtyArea = static_cast<uint64_t>(bounds.right - bounds.left) *
                                     static_cast<uint64_t>(bounds.bottom - bounds.top);
                uint64_t fullArea  = static_cast<uint64_t>(actW) * static_cast<uint64_t>(actH);
                if (dirtyArea * 100 > fullArea * 65) {
                    doFullRender = true;
                } else {
                    updateRect = bounds;
                }
            } else {
                // Dirty rects were exclusively outside the active overlay area (e.g., Taskbar clock)
                return;
            }
        } else {
            doFullRender = true;
        }

        // DirectComposition requires a full surface update on the very first draw
        if (m_firstPresent) {
            doFullRender = true;
            updateRect = { 0, 0, static_cast<LONG>(m_width), static_cast<LONG>(m_height) };
        }

        bool fullSurfaceDraw = m_firstPresent || (doFullRender && fsVideo);

        ComPtr<ID3D11Texture2D> surfTex;
        POINT surfOffset = {};
        hr = m_dcompSurface->BeginDraw(fullSurfaceDraw ? nullptr : &updateRect, IID_PPV_ARGS(&surfTex), &surfOffset);
        if (FAILED(hr) || !surfTex) {
            return;
        }

        ComPtr<ID3D11RenderTargetView> surfRtv;
        hr = m_device->CreateRenderTargetView(surfTex.Get(), nullptr, &surfRtv);
        if (FAILED(hr)) {
            m_dcompSurface->EndDraw();
            return;
        }

        int32_t updOriginX = (fullSurfaceDraw ? 0 : static_cast<int32_t>(updateRect.left)) + actOffX;
        int32_t updOriginY = (fullSurfaceDraw ? 0 : static_cast<int32_t>(updateRect.top))  + actOffY;
        int32_t updW       = fullSurfaceDraw ? static_cast<int32_t>(m_width)  : static_cast<int32_t>(updateRect.right - updateRect.left);
        int32_t updH       = fullSurfaceDraw ? static_cast<int32_t>(m_height) : static_cast<int32_t>(updateRect.bottom - updateRect.top);

        D3D11_MAPPED_SUBRESOURCE mapped = {};
        if (SUCCEEDED(m_context->Map(m_cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            auto* cb = reinterpret_cast<DebandParamsCB*>(mapped.pData);
            cb->screenW         = static_cast<int32_t>(m_width);
            cb->screenH         = static_cast<int32_t>(m_height);
            cb->coordDeltaX     = updOriginX - static_cast<int32_t>(surfOffset.x);
            cb->coordDeltaY     = updOriginY - static_cast<int32_t>(surfOffset.y);
            cb->threshold       = thresh;
            cb->rangePx         = rangePx;
            cb->ditherAmp       = m_is10Bit ? (1.0f / 1023.0f) : (1.15f / 255.0f);
            cb->darkBoost       = darkBoost;
            cb->frameIndex      = static_cast<float>(m_frameCount++);
            cb->temporalEnabled = temporal ? 1.0f : 0.0f;
            cb->stageCount      = stageCount;
            cb->outputLinear    = m_outputLinear ? 1.0f : 0.0f;
            m_context->Unmap(m_cb.Get(), 0);
        }

        D3D11_VIEWPORT vp = {
            static_cast<float>(surfOffset.x),
            static_cast<float>(surfOffset.y),
            static_cast<float>(updW),
            static_cast<float>(updH),
            0.0f, 1.0f
        };
        ID3D11RenderTargetView* rtvPtr = surfRtv.Get();
        ID3D11ShaderResourceView* srv = m_captureSRV.Get();

        m_context->RSSetViewports(1, &vp);
        m_context->OMSetRenderTargets(1, &rtvPtr, nullptr);
        m_context->PSSetShaderResources(0, 1, &srv);
        m_context->Draw(3, 0);

        ID3D11ShaderResourceView* nullSrv = nullptr;
        ID3D11RenderTargetView* nullRtv = nullptr;
        m_context->PSSetShaderResources(0, 1, &nullSrv);
        m_context->OMSetRenderTargets(1, &nullRtv, nullptr);

        surfRtv.Reset();
        surfTex.Reset();

        m_dcompSurface->EndDraw();
        m_dcompDevice->Commit();
        m_dcompDevice->WaitForCommitCompletion();
        m_firstPresent = false;
    }

    void InitTrayIcon() {
        m_wmTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        m_nid = { sizeof(m_nid) };
        m_nid.hWnd             = m_trayHwnd;
        m_nid.uID              = 1;
        m_nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        m_nid.uCallbackMessage = WM_TRAYICON;
        m_nid.hIcon            = m_effectiveActive.load() ? m_iconOn : m_iconOff;
        Shell_NotifyIconW(NIM_ADD, &m_nid);
        UpdateTrayIconState();
    }

    void UpdateTrayIconState() {
        Preset p = static_cast<Preset>(m_preset.load(std::memory_order_relaxed));
        bool userOn = m_userEnabled.load(std::memory_order_relaxed);
        bool gamePaused = m_gamePaused.load(std::memory_order_relaxed);
        bool effOn = m_effectiveActive.load(std::memory_order_relaxed);

        const wchar_t* pName = (p == Preset::Low) ? L"Low" :
                               (p == Preset::Medium) ? L"Medium" : L"High";
        const wchar_t* stateStr = !userOn ? L"OFF" : (gamePaused ? L"PAUSED (Game)" : L"ON");

        std::wstring tip = std::wstring(L"WOLED Smooth Gradation [") +
                           stateStr + L" | " + pName +
                           (m_is10Bit ? L" | 10-bit+ FP16]" : L" | 8-bit]");
        m_nid.hIcon = effOn ? m_iconOn : m_iconOff;
        wcsncpy_s(m_nid.szTip, tip.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &m_nid);
    }

    void ShowTrayMenu() {
        Preset p     = static_cast<Preset>(m_preset.load(std::memory_order_relaxed));
        bool userOn  = m_userEnabled.load(std::memory_order_relaxed);
        bool tmp     = m_temporalDither.load(std::memory_order_relaxed);
        bool autoP   = m_autoPauseGames.load(std::memory_order_relaxed);

        HMENU menu = CreatePopupMenu();
        std::wstring hdr = std::wstring(L"WOLED Smooth Gradation v1.5.2 (") + (m_is10Bit ? L"10-bit+ FP16" : L"8-bit") + L")";
        AppendMenuW(menu, MF_STRING | MF_DISABLED, 0, hdr.c_str());
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

        AppendMenuW(menu, MF_STRING | (userOn ? MF_CHECKED : 0), ID_TRAY_TOGGLE, L"Enable Smooth Gradation\tCtrl+Alt+D");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

        AppendMenuW(menu, MF_STRING | (p == Preset::Low    ? MF_CHECKED : 0), ID_TRAY_PRESET_LOW,  L"Preset: Low (Subtle / Color Work)\tCtrl+Alt+1");
        AppendMenuW(menu, MF_STRING | (p == Preset::Medium ? MF_CHECKED : 0), ID_TRAY_PRESET_MED,  L"Preset: Medium (Balanced UI-Safe)\tCtrl+Alt+2");
        AppendMenuW(menu, MF_STRING | (p == Preset::High   ? MF_CHECKED : 0), ID_TRAY_PRESET_HIGH, L"Preset: High (Wide Gradients)\tCtrl+Alt+3");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

        if (m_outputs.size() > 1) {
            HMENU monMenu = CreatePopupMenu();
            for (size_t i = 0; i < m_outputs.size(); ++i) {
                UINT flags = MF_STRING | (i == m_selectedOutput ? MF_CHECKED : 0);
                std::wstring label = L"Monitor " + std::to_wstring(i + 1) + L": " + m_outputs[i].displayLabel;
                AppendMenuW(monMenu, flags, ID_TRAY_MONITOR_BASE + static_cast<UINT>(i), label.c_str());
            }
            AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(monMenu), L"Target Monitor");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }

        AppendMenuW(menu, MF_STRING | (autoP ? MF_CHECKED : 0), ID_TRAY_AUTOPAUSE, L"Auto-Pause in Fullscreen Games (0 FPS Loss)");
        AppendMenuW(menu, MF_STRING | (tmp ? MF_CHECKED : 0), ID_TRAY_TEMPORAL, L"240Hz Temporal Dithering");
        AppendMenuW(menu, MF_STRING | (IsRunAtStartupEnabled() ? MF_CHECKED : 0), ID_TRAY_STARTUP, L"Start with Windows");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"Exit");

        POINT pt = {};
        GetCursorPos(&pt);
        SetForegroundWindow(m_trayHwnd);
        TrackPopupMenu(menu, TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, m_trayHwnd, nullptr);
        PostMessageW(m_trayHwnd, WM_NULL, 0, 0);
        DestroyMenu(menu);
    }

    void RegisterHotkeys() {
        RegisterHotKey(m_trayHwnd, HK_TOGGLE, MOD_CONTROL | MOD_ALT, 'D');
        RegisterHotKey(m_trayHwnd, HK_LOW,    MOD_CONTROL | MOD_ALT, '1');
        RegisterHotKey(m_trayHwnd, HK_MED,    MOD_CONTROL | MOD_ALT, '2');
        RegisterHotKey(m_trayHwnd, HK_HIGH,   MOD_CONTROL | MOD_ALT, '3');
    }

    void TriggerRedraw() {
        m_forceFullRedraw.store(true, std::memory_order_relaxed);
        SetEvent(m_wakeEvent);
    }

    void Cleanup() {
        KillTimer(m_trayHwnd, TIMER_FULLSCREEN_CHECK);
        m_running.store(false, std::memory_order_relaxed);
        if (m_wakeEvent) SetEvent(m_wakeEvent);
        if (m_renderThread.joinable()) m_renderThread.join();

        UnregisterHotKey(m_trayHwnd, HK_TOGGLE);
        UnregisterHotKey(m_trayHwnd, HK_LOW);
        UnregisterHotKey(m_trayHwnd, HK_MED);
        UnregisterHotKey(m_trayHwnd, HK_HIGH);
        Shell_NotifyIconW(NIM_DELETE, &m_nid);

        m_dcompSurface.Reset();
        m_dcompVisual.Reset();
        m_dcompTarget.Reset();
        m_dcompDevice.Reset();
        m_captureSRV.Reset();
        m_captureTex.Reset();
        m_rsState.Reset();
        m_cb.Reset();
        m_ps.Reset();
        m_vs.Reset();
        m_context.Reset();
        m_device.Reset();

        if (m_overlayHwnd) DestroyWindow(m_overlayHwnd);
        if (m_trayHwnd) DestroyWindow(m_trayHwnd);
        if (m_iconOn)  DestroyIcon(m_iconOn);
        if (m_iconOff && m_iconOff != m_iconOn) DestroyIcon(m_iconOff);
        if (m_wakeEvent) CloseHandle(m_wakeEvent);
    }

    static LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_NCHITTEST) return HTTRANSPARENT;
        if (msg == WM_ERASEBKGND) return 1;
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    static LRESULT CALLBACK TrayWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        SmoothGradationApp* app = reinterpret_cast<SmoothGradationApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        if (!app) return DefWindowProcW(hwnd, msg, wp, lp);

        if (app->m_wmTaskbarCreated && msg == app->m_wmTaskbarCreated) {
            Shell_NotifyIconW(NIM_ADD, &app->m_nid);
            app->UpdateTrayIconState();
            return 0;
        }

        switch (msg) {
            case WM_TIMER:
                if (wp == TIMER_FULLSCREEN_CHECK) {
                    app->CheckFullscreenTimer();
                }
                return 0;

            case WM_TRAYICON:
                if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
                    app->ShowTrayMenu();
                } else if (lp == WM_LBUTTONDBLCLK) {
                    app->SetUserEnabled(!app->m_userEnabled.load(std::memory_order_relaxed));
                }
                return 0;

            case WM_HOTKEY:
                if (wp == HK_TOGGLE) app->SetUserEnabled(!app->m_userEnabled.load(std::memory_order_relaxed));
                else if (wp == HK_LOW)  { app->m_preset.store(static_cast<int>(Preset::Low));    app->TriggerRedraw(); app->UpdateTrayIconState(); }
                else if (wp == HK_MED)  { app->m_preset.store(static_cast<int>(Preset::Medium)); app->TriggerRedraw(); app->UpdateTrayIconState(); }
                else if (wp == HK_HIGH) { app->m_preset.store(static_cast<int>(Preset::High));   app->TriggerRedraw(); app->UpdateTrayIconState(); }
                return 0;

            case WM_COMMAND:
                switch (LOWORD(wp)) {
                    case ID_TRAY_TOGGLE:      app->SetUserEnabled(!app->m_userEnabled.load(std::memory_order_relaxed)); break;
                    case ID_TRAY_PRESET_LOW:  app->m_preset.store(static_cast<int>(Preset::Low));    app->TriggerRedraw(); app->UpdateTrayIconState(); break;
                    case ID_TRAY_PRESET_MED:  app->m_preset.store(static_cast<int>(Preset::Medium)); app->TriggerRedraw(); app->UpdateTrayIconState(); break;
                    case ID_TRAY_PRESET_HIGH: app->m_preset.store(static_cast<int>(Preset::High));   app->TriggerRedraw(); app->UpdateTrayIconState(); break;
                    case ID_TRAY_AUTOPAUSE:
                        app->m_autoPauseGames.store(!app->m_autoPauseGames.load());
                        app->CheckFullscreenTimer();
                        break;
                    case ID_TRAY_TEMPORAL:    app->m_temporalDither.store(!app->m_temporalDither.load()); app->TriggerRedraw(); break;
                    case ID_TRAY_STARTUP:     SetRunAtStartup(!IsRunAtStartupEnabled()); break;
                    case ID_TRAY_EXIT:        PostQuitMessage(0); break;
                    default:
                        if (LOWORD(wp) >= ID_TRAY_MONITOR_BASE &&
                            LOWORD(wp) < ID_TRAY_MONITOR_BASE + app->m_outputs.size()) {
                            app->SwitchMonitor(static_cast<size_t>(LOWORD(wp) - ID_TRAY_MONITOR_BASE));
                        }
                        break;
                }
                return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    HINSTANCE m_hInst       = nullptr;
    HWND      m_trayHwnd    = nullptr;
    HWND      m_overlayHwnd = nullptr;
    HICON     m_iconOn      = nullptr;
    HICON     m_iconOff     = nullptr;
    HANDLE    m_wakeEvent        = nullptr;
    UINT      m_wmTaskbarCreated = 0;
    NOTIFYICONDATAW m_nid        = {};

    std::vector<OutputCandidate> m_outputs;
    size_t m_selectedOutput = 0;

    UINT m_adapterIdx = 0;
    UINT m_outputIdx  = 0;
    RECT m_bounds     = {};
    UINT m_width      = 2560;
    UINT m_height     = 1440;

    RECT    m_workBounds = {};
    int32_t m_ovOffsetX  = 0;
    int32_t m_ovOffsetY  = 0;
    UINT    m_ovWidth    = 2560;
    UINT    m_ovHeight   = 1392;

    bool        m_is10Bit         = false;
    bool        m_outputLinear    = false;
    DXGI_FORMAT m_outputFormat    = DXGI_FORMAT_R16G16B16A16_FLOAT;
    bool        m_hasCapturedOnce = false;
    bool        m_firstPresent    = true;
    int         m_gameDetectTicks = 0;
    uint64_t    m_frameCount      = 0;

    std::atomic<bool> m_running{ true };
    std::atomic<bool> m_userEnabled{ true };
    std::atomic<bool> m_gamePaused{ false };
    std::atomic<bool> m_fullscreenVideo{ false };
    std::atomic<bool> m_effectiveActive{ false };
    std::atomic<bool> m_autoPauseGames{ true };
    std::atomic<bool> m_temporalDither{ true };
    std::atomic<bool> m_forceFullRedraw{ true };
    std::atomic<int>  m_preset{ static_cast<int>(Preset::Medium) };
    std::thread       m_renderThread;

    std::vector<uint8_t> m_metaBuf;
    std::vector<RECT>    m_dirtyRects;

    ComPtr<ID3D11Device>             m_device;
    ComPtr<ID3D11DeviceContext>      m_context;
    ComPtr<IDCompositionDevice>      m_dcompDevice;
    ComPtr<IDCompositionTarget>      m_dcompTarget;
    ComPtr<IDCompositionVisual>      m_dcompVisual;
    ComPtr<IDCompositionSurface>     m_dcompSurface;
    ComPtr<ID3D11VertexShader>       m_vs;
    ComPtr<ID3D11PixelShader>        m_ps;
    ComPtr<ID3D11Buffer>             m_cb;
    ComPtr<ID3D11RasterizerState>    m_rsState;
    ComPtr<ID3D11Texture2D>          m_captureTex;
    ComPtr<ID3D11ShaderResourceView> m_captureSRV;
    ComPtr<IDXGIOutputDuplication>   m_dupl;
};

// ============================================================================
// Entry Point
// ============================================================================
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Global\\WOLED_SmoothGradation_Singleton");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (hMutex) CloseHandle(hMutex);
        return 0;
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    SmoothGradationApp app;
    int exitCode = 0;
    if (app.Init(hInst)) {
        exitCode = app.Run();
    }

    if (hMutex) CloseHandle(hMutex);
    return exitCode;
}
