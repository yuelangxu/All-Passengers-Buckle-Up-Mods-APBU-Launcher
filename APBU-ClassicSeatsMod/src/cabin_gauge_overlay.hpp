#pragma once
// Cabin Pilot Seat Dual Round ALT + SPD Gauges (Scheme B: Win32 GDI+ Layered Click-Through HUD
// + shared cabin-pilot-seat gating & TrashJet-calibrated needle angle math for Scheme A & B).
//
// Strictly active ONLY when:
//   1. hostModActive == true (100% hidden/silent in VANILLA_PASSIVE: menu, showcase, non-host client)
//   2. TrashJet-Win64-Shipping game window is foreground and not minimized
//   3. Local player is seated in a CABIN pilot seat (Kind == 1 or 2, relX < 680 cm, non-toilet)
// Hidden immediately on stand-up, in cockpit seats (relX >= 680 cm), in ordinary pax/toilet seats,
// or when the game window loses focus.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <algorithm>
#include <windows.h>
#include <objidl.h>
namespace Gdiplus {
using std::min;
using std::max;
}
#include <gdiplus.h>
#pragma comment(lib, "gdiplus.lib")

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

namespace apbu {

// Verified TrashJet cabin/cockpit geometry & cockpit SM_Gauge_Needle calibration (0x04aa59c0..0x04aa5b60)
constexpr double kCockpitBulkheadRelXCm = 680.0;
constexpr double kGaugeSweepMinDeg      = -130.0;
constexpr double kGaugeSweepSpanDeg     = 260.0;
constexpr double kGaugeSpeedMaxMps      = 1.0 / 0.006;   // 166.6667 m/s (matches ATJPlane 0x04aa59cc)
constexpr double kGaugeAltMaxM          = 1.0 / 0.00025; // 4000.0 m     (matches ATJPlane 0x04aa59eb)

struct CabinGaugeTelemetry {
    bool active = false;         // true ONLY when local player is seated in a cabin pilot seat
    int planeIdx = 0;            // 0 = Plane #1, 1 = Plane #2
    double altM = 0.0;           // meters
    double speedMps = 0.0;       // m/s
    double vsMps = 0.0;          // m/s
    double vmoMps = 132.0;       // Vmo overspeed placard (m/s)
    double vfeMps = 85.0;        // Vfe flaps-extended limit (m/s)
    double stallSpeedMps = 24.0; // stall warning arc reference (m/s: 24 clean / 19 flaps)
    bool bStall = false;
    bool bOverspeed = false;
    bool bFlaps = false;
    bool bAirborne = false;
};

// Pure seat classifier: true ONLY for cabin drivable pilot/copilot seats (behind cockpit bulkhead X < 680 cm).
inline bool IsCabinPilotSeat(uint8_t seatKind, double seatRelXCm, bool isToilet = false) {
    if (isToilet) return false;
    if (seatKind != 1u && seatKind != 2u) return false;
    return std::isfinite(seatRelXCm) && (seatRelXCm < kCockpitBulkheadRelXCm);
}

// Pure visibility gate for Scheme B HUD overlay (and Scheme A when gameWindowFocused=true).
inline bool ShouldShowCabinGauges(bool hostModActive, bool gameWindowFocused, bool seatedInCabinPilot) {
    return hostModActive && gameWindowFocused && seatedInCabinPilot;
}

// Exact needle rotation angle (degrees, clockwise from 12 o'clock; -130 = min, 0 = mid, +130 = max).
// Directly matches TrashJet cockpit SM_Gauge_Needle Roll convention at 0x04aa59c0..0x04aa5b60!
inline double ComputeSpeedNeedleAngleDeg(double speedMps, double maxSpeedMps = kGaugeSpeedMaxMps) {
    if (!std::isfinite(speedMps) || !std::isfinite(maxSpeedMps) || maxSpeedMps <= 1e-6) {
        return kGaugeSweepMinDeg;
    }
    const double norm = std::clamp(speedMps / maxSpeedMps, 0.0, 1.0);
    return kGaugeSweepMinDeg + norm * kGaugeSweepSpanDeg;
}

inline double ComputeAltNeedleAngleDeg(double altM, double maxAltM = kGaugeAltMaxM) {
    if (!std::isfinite(altM) || !std::isfinite(maxAltM) || maxAltM <= 1e-6) {
        return kGaugeSweepMinDeg;
    }
    const double norm = std::clamp(altM / maxAltM, 0.0, 1.0);
    return kGaugeSweepMinDeg + norm * kGaugeSweepSpanDeg;
}

inline double MetersToFeet(double meters) {
    return std::isfinite(meters) ? (meters * 3.280839895) : 0.0;
}

inline double MpsToKnots(double mps) {
    return std::isfinite(mps) ? (mps * 1.943844492) : 0.0;
}

// Lightweight Win32 GDI+ Per-Pixel-Alpha Click-Through Dual Round Dial HUD Overlay.
// Matches TabPlayerOverlay's threading & safe DllMain exit conventions.
class CabinGaugeOverlay {
public:
    CabinGaugeOverlay() = default;
    ~CabinGaugeOverlay() { Stop(); }

    void Start(HINSTANCE hInst) {
        if (running_.exchange(true)) return;
        hInst_ = hInst;
        thread_ = std::thread([this]() { UiThread(); });
    }

    void Stop() {
        if (!running_.exchange(false)) return;
        HWND h = hwnd_.load(std::memory_order_acquire);
        if (h) PostMessageW(h, WM_CLOSE, 0, 0);
        if (thread_.joinable()) thread_.join();
    }

    // Safe for DllMain(DLL_PROCESS_DETACH): never joins under Windows Loader Lock
    // and never mutates hwnd_ from under a detached UiThread.
    void DetachForProcessExit() {
        running_.store(false, std::memory_order_release);
        hostActive_.store(false, std::memory_order_release);
        if (thread_.joinable()) thread_.detach();
    }

    void SetHostActive(bool active) {
        hostActive_.store(active, std::memory_order_release);
        if (!active) ForceHide();
    }

    void ForceHide() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            telemetry_.active = false;
            dirty_ = true;
        }
        visible_.store(false, std::memory_order_release);
    }

    void UpdateTelemetry(const CabinGaugeTelemetry& t) {
        std::lock_guard<std::mutex> lk(mu_);
        telemetry_ = t;
        dirty_ = true;
    }

    bool IsVisible() const { return visible_.load(std::memory_order_acquire); }
    bool IsCreated() const { return hwnd_.load(std::memory_order_acquire) != nullptr; }

private:
    static constexpr int kWinW = 436;
    static constexpr int kWinH = 216;
    static constexpr float kPiF = 3.14159265358979323846f;

    static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<CabinGaugeOverlay*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        if (!self) return DefWindowProcW(h, msg, wp, lp);
        switch (msg) {
            case WM_NCHITTEST:
                return HTTRANSPARENT;
            case WM_MOUSEACTIVATE:
                return MA_NOACTIVATE;
            case WM_CLOSE:
                DestroyWindow(h);
                return 0;
            case WM_DESTROY:
                self->hwnd_.store(nullptr, std::memory_order_release);
                PostQuitMessage(0);
                return 0;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }

    // Locate the foreground TrashJet game window belonging to this process (excluding our own overlays).
    static HWND FindFocusedGameWindow(HWND selfHwnd) {
        HWND fg = GetForegroundWindow();
        if (!fg || fg == selfHwnd || IsIconic(fg)) return nullptr;
        DWORD fgPid = 0;
        GetWindowThreadProcessId(fg, &fgPid);
        if (fgPid != GetCurrentProcessId()) return nullptr;
        wchar_t cls[64]{};
        GetClassNameW(fg, cls, 64);
        if (std::wcsstr(cls, L"APBU_") != nullptr) return nullptr;
        RECT cr{};
        if (!GetClientRect(fg, &cr) || (cr.right - cr.left) < 320 || (cr.bottom - cr.top) < 240) {
            return nullptr;
        }
        return fg;
    }

    static float DegToGdiPlusAngle(double dialDegFrom12) {
        // GDI+ 0 deg = 3 o'clock, clockwise positive -> 12 o'clock is -90 deg.
        return static_cast<float>(dialDegFrom12 - 90.0);
    }

    void DrawDialFrame(Gdiplus::Graphics& g, float cx, float cy, float r) {
        using namespace Gdiplus;
        // Soft drop shadow
        SolidBrush shadowBrush(Color(115, 0, 0, 0));
        g.FillEllipse(&shadowBrush, cx - r - 3.0f, cy - r - 1.0f, (r + 3.0f) * 2.0f, (r + 3.0f) * 2.0f);

        // Outer metallic bezel
        LinearGradientBrush bezelGrad(
            PointF(cx - r, cy - r), PointF(cx + r, cy + r),
            Color(242, 74, 86, 102), Color(242, 24, 30, 38));
        g.FillEllipse(&bezelGrad, cx - r, cy - r, r * 2.0f, r * 2.0f);

        // Subtle cyan rim highlight (matching Airbus ECAM theme)
        Pen rimPen(Color(175, 0, 195, 255), 1.4f);
        g.DrawEllipse(&rimPen, cx - r + 1.0f, cy - r + 1.0f, (r - 1.0f) * 2.0f, (r - 1.0f) * 2.0f);

        // Dark instrument face
        float fr = r - 7.5f;
        SolidBrush faceBrush(Color(236, 12, 16, 23));
        g.FillEllipse(&faceBrush, cx - fr, cy - fr, fr * 2.0f, fr * 2.0f);

        Pen innerRingPen(Color(90, 110, 132, 158), 1.0f);
        g.DrawEllipse(&innerRingPen, cx - fr, cy - fr, fr * 2.0f, fr * 2.0f);
    }

    void DrawArcBand(Gdiplus::Graphics& g, float cx, float cy, float r,
                     double startDialDeg, double endDialDeg, Gdiplus::Color col, float width) {
        using namespace Gdiplus;
        float sweep = static_cast<float>(endDialDeg - startDialDeg);
        if (sweep <= 0.1f) return;
        Pen p(col, width);
        p.SetStartCap(LineCapFlat);
        p.SetEndCap(LineCapFlat);
        g.DrawArc(&p, cx - r, cy - r, r * 2.0f, r * 2.0f, DegToGdiPlusAngle(startDialDeg), sweep);
    }

    void DrawNeedle(Gdiplus::Graphics& g, float cx, float cy, float len, double dialDeg,
                    Gdiplus::Color col, Gdiplus::Color glowCol) {
        using namespace Gdiplus;
        float rad = static_cast<float>((dialDeg - 90.0) * (3.14159265358979323846 / 180.0));
        float ca = std::cos(rad);
        float sa = std::sin(rad);
        float tx = cx + ca * len;
        float ty = cy + sa * len;
        float bx = cx - ca * (len * 0.24f);
        float by = cy - sa * (len * 0.24f);

        Pen glowPen(glowCol, 5.2f);
        glowPen.SetStartCap(LineCapRound);
        glowPen.SetEndCap(LineCapRound);
        g.DrawLine(&glowPen, bx, by, tx, ty);

        Pen needlePen(col, 2.4f);
        needlePen.SetStartCap(LineCapRound);
        needlePen.SetEndCap(LineCapTriangle);
        g.DrawLine(&needlePen, bx, by, tx, ty);

        // Center cap
        SolidBrush capOuter(Color(255, 42, 50, 62));
        SolidBrush capInner(Color(255, 225, 236, 248));
        g.FillEllipse(&capOuter, cx - 7.0f, cy - 7.0f, 14.0f, 14.0f);
        g.FillEllipse(&capInner, cx - 3.0f, cy - 3.0f, 6.0f, 6.0f);
    }

    void DrawSpdDial(Gdiplus::Graphics& g, float cx, float cy, float r, const CabinGaugeTelemetry& t) {
        using namespace Gdiplus;
        DrawDialFrame(g, cx, cy, r);

        float arcR = r - 15.0f;
        const double stallMps = std::clamp(
            (t.stallSpeedMps > 1.0) ? t.stallSpeedMps : (t.bFlaps ? 19.0 : 24.0),
            10.0, 60.0);
        const double vfeMps   = std::clamp(t.vfeMps, 50.0, 140.0);
        const double vmoMps   = std::clamp(t.vmoMps, vfeMps + 5.0, kGaugeSpeedMaxMps);

        double a0     = ComputeSpeedNeedleAngleDeg(0.0);
        double aStall = ComputeSpeedNeedleAngleDeg(stallMps);
        double aVfe   = ComputeSpeedNeedleAngleDeg(vfeMps);
        double aVmo   = ComputeSpeedNeedleAngleDeg(vmoMps);
        double aMax   = ComputeSpeedNeedleAngleDeg(kGaugeSpeedMaxMps);

        // Colored speed arcs: Stall (red) | Normal (green) | Caution/Vfe (amber or red if flaps!) | Vmo+ (red)
        DrawArcBand(g, cx, cy, arcR, a0,     aStall, Color(205, 225, 58, 58),  4.2f);
        DrawArcBand(g, cx, cy, arcR, aStall, aVfe,   Color(215, 44, 214, 118), 4.6f);
        DrawArcBand(g, cx, cy, arcR, aVfe,   aVmo,
                    t.bFlaps ? Color(220, 240, 72, 62) : Color(215, 242, 188, 36), 4.6f);
        DrawArcBand(g, cx, cy, arcR, aVmo,   aMax,   Color(235, 245, 54, 54),  5.0f);

        // Major & minor ticks (0..160 m/s every 20 / 10 m/s)
        FontFamily ff(L"Consolas");
        Font fNum(&ff, 8.8f, FontStyleBold, UnitPixel);
        Font fLabel(&ff, 11.0f, FontStyleBold, UnitPixel);
        Font fDig(&ff, 13.5f, FontStyleBold, UnitPixel);
        Font fSub(&ff, 9.0f, FontStyleRegular, UnitPixel);
        StringFormat sfCenter;
        sfCenter.SetAlignment(StringAlignmentCenter);
        sfCenter.SetLineAlignment(StringAlignmentCenter);

        Pen tickMaj(Color(235, 232, 240, 250), 1.7f);
        Pen tickMin(Color(150, 160, 175, 195), 1.0f);
        SolidBrush numBrush(Color(225, 215, 228, 242));

        for (int v = 0; v <= 160; v += 10) {
            double ang = ComputeSpeedNeedleAngleDeg(static_cast<double>(v));
            float rad = static_cast<float>((ang - 90.0) * (3.14159265358979323846 / 180.0));
            float ca = std::cos(rad), sa = std::sin(rad);
            bool major = (v % 20 == 0);
            float rOut = r - 10.5f;
            float rIn  = major ? (r - 22.0f) : (r - 17.0f);
            g.DrawLine(major ? &tickMaj : &tickMin,
                       cx + ca * rIn, cy + sa * rIn, cx + ca * rOut, cy + sa * rOut);
            if (major && (v % 40 == 0)) {
                wchar_t nb[16];
                std::swprintf(nb, 16, L"%d", v);
                float rTxt = r - 32.5f;
                RectF tr(cx + ca * rTxt - 16.0f, cy + sa * rTxt - 7.0f, 32.0f, 14.0f);
                g.DrawString(nb, -1, &fNum, tr, &sfCenter, &numBrush);
            }
        }

        // Title
        SolidBrush cyanBrush(Color(245, 0, 215, 255));
        RectF titleRect(cx - 32.0f, cy - 36.0f, 64.0f, 15.0f);
        g.DrawString(L"SPD", -1, &fLabel, titleRect, &sfCenter, &cyanBrush);

        // Digital readout box
        RectF digBox(cx - 38.0f, cy + 25.0f, 76.0f, 28.0f);
        SolidBrush boxBg(Color(225, 6, 10, 16));
        Pen boxBorder(t.bOverspeed || t.bStall ? Color(240, 255, 65, 65) : Color(165, 0, 195, 255), 1.1f);
        g.FillRectangle(&boxBg, digBox);
        g.DrawRectangle(&boxBorder, digBox);

        wchar_t spdLine[32], ktLine[32];
        double spd = std::max(0.0, t.speedMps);
        std::swprintf(spdLine, 32, L"%3.0f m/s", spd);
        std::swprintf(ktLine, 32, L"%3.0f KT", MpsToKnots(spd));
        SolidBrush digBrush(t.bOverspeed || t.bStall ? Color(255, 255, 95, 95) : Color(255, 115, 255, 172));
        SolidBrush subBrush(Color(210, 175, 196, 218));
        g.DrawString(spdLine, -1, &fDig, RectF(digBox.X, digBox.Y + 1.0f, digBox.Width, 15.0f), &sfCenter, &digBrush);
        g.DrawString(ktLine, -1, &fSub, RectF(digBox.X, digBox.Y + 15.5f, digBox.Width, 11.5f), &sfCenter, &subBrush);

        // Rotating needle
        double needleAng = ComputeSpeedNeedleAngleDeg(spd);
        Color nCol = (t.bOverspeed || t.bStall) ? Color(255, 255, 82, 72) : Color(255, 255, 175, 45);
        Color nGlow = (t.bOverspeed || t.bStall) ? Color(95, 255, 40, 40) : Color(80, 255, 160, 20);
        DrawNeedle(g, cx, cy, r - 20.0f, needleAng, nCol, nGlow);

        // Compact STALL / OVERSPEED / FLAPS annunciator pill
        if (t.bStall || t.bOverspeed || t.bFlaps) {
            const wchar_t* tag = t.bStall ? L"STALL" : (t.bOverspeed ? L"OVERSPEED" : L"FLAPS");
            Color pillBg = (t.bStall || t.bOverspeed) ? Color(235, 195, 24, 24) : Color(220, 24, 110, 160);
            Color pillFg = Color(255, 255, 255, 255);
            RectF pill(cx - 34.0f, cy + 56.0f, 68.0f, 15.0f);
            SolidBrush pb(pillBg);
            SolidBrush pf(pillFg);
            g.FillRectangle(&pb, pill);
            Font fPill(&ff, 9.5f, FontStyleBold, UnitPixel);
            g.DrawString(tag, -1, &fPill, pill, &sfCenter, &pf);
        }
    }

    void DrawAltDial(Gdiplus::Graphics& g, float cx, float cy, float r, const CabinGaugeTelemetry& t) {
        using namespace Gdiplus;
        DrawDialFrame(g, cx, cy, r);

        float arcR = r - 15.0f;
        DrawArcBand(g, cx, cy, arcR, ComputeAltNeedleAngleDeg(0.0),    ComputeAltNeedleAngleDeg(300.0),  Color(195, 242, 182, 42), 4.0f);
        DrawArcBand(g, cx, cy, arcR, ComputeAltNeedleAngleDeg(300.0),  ComputeAltNeedleAngleDeg(3200.0), Color(205, 0, 195, 255),  4.4f);
        DrawArcBand(g, cx, cy, arcR, ComputeAltNeedleAngleDeg(3200.0), ComputeAltNeedleAngleDeg(4000.0), Color(210, 150, 110, 255),4.4f);

        FontFamily ff(L"Consolas");
        Font fNum(&ff, 8.8f, FontStyleBold, UnitPixel);
        Font fLabel(&ff, 11.0f, FontStyleBold, UnitPixel);
        Font fDig(&ff, 13.5f, FontStyleBold, UnitPixel);
        Font fSub(&ff, 9.0f, FontStyleRegular, UnitPixel);
        StringFormat sfCenter;
        sfCenter.SetAlignment(StringAlignmentCenter);
        sfCenter.SetLineAlignment(StringAlignmentCenter);

        Pen tickMaj(Color(235, 232, 240, 250), 1.7f);
        Pen tickMin(Color(150, 160, 175, 195), 1.0f);
        SolidBrush numBrush(Color(225, 215, 228, 242));

        // 0..4000 m every 500 / 250 m (labeled 0, 1k, 2k, 3k, 4k)
        for (int a = 0; a <= 4000; a += 250) {
            double ang = ComputeAltNeedleAngleDeg(static_cast<double>(a));
            float rad = static_cast<float>((ang - 90.0) * (3.14159265358979323846 / 180.0));
            float ca = std::cos(rad), sa = std::sin(rad);
            bool major = (a % 500 == 0);
            float rOut = r - 10.5f;
            float rIn  = major ? (r - 22.0f) : (r - 17.0f);
            g.DrawLine(major ? &tickMaj : &tickMin,
                       cx + ca * rIn, cy + sa * rIn, cx + ca * rOut, cy + sa * rOut);
            if (a % 1000 == 0) {
                wchar_t nb[16];
                if (a == 0) std::swprintf(nb, 16, L"0");
                else std::swprintf(nb, 16, L"%dk", a / 1000);
                float rTxt = r - 32.5f;
                RectF tr(cx + ca * rTxt - 15.0f, cy + sa * rTxt - 7.0f, 30.0f, 14.0f);
                g.DrawString(nb, -1, &fNum, tr, &sfCenter, &numBrush);
            }
        }

        // Title + active plane tag
        SolidBrush cyanBrush(Color(245, 0, 215, 255));
        wchar_t hdr[24];
        std::swprintf(hdr, 24, L"ALT  P%d", (t.planeIdx == 1) ? 2 : 1);
        g.DrawString(hdr, -1, &fLabel, RectF(cx - 38.0f, cy - 36.0f, 76.0f, 15.0f), &sfCenter, &cyanBrush);

        // Digital readout (m & ft)
        RectF digBox(cx - 42.0f, cy + 25.0f, 84.0f, 28.0f);
        SolidBrush boxBg(Color(225, 6, 10, 16));
        Pen boxBorder(Color(165, 0, 195, 255), 1.1f);
        g.FillRectangle(&boxBg, digBox);
        g.DrawRectangle(&boxBorder, digBox);

        double alt = std::max(0.0, t.altM);
        wchar_t mLine[32], ftLine[32];
        std::swprintf(mLine, 32, L"%4.0f m", alt);
        std::swprintf(ftLine, 32, L"%5.0f FT", MetersToFeet(alt));
        SolidBrush digBrush(Color(255, 115, 235, 255));
        SolidBrush subBrush(Color(210, 175, 196, 218));
        g.DrawString(mLine, -1, &fDig, RectF(digBox.X, digBox.Y + 1.0f, digBox.Width, 15.0f), &sfCenter, &digBrush);
        g.DrawString(ftLine, -1, &fSub, RectF(digBox.X, digBox.Y + 15.5f, digBox.Width, 11.5f), &sfCenter, &subBrush);

        // Rotating needle
        double needleAng = ComputeAltNeedleAngleDeg(alt);
        DrawNeedle(g, cx, cy, r - 20.0f, needleAng, Color(255, 100, 235, 255), Color(85, 0, 195, 255));

        // Compact VS indicator pill below digital readout
        wchar_t vsLine[24];
        std::swprintf(vsLine, 24, L"VS %+4.1f", t.vsMps);
        SolidBrush vsBrush(t.vsMps < -6.0 ? Color(240, 255, 110, 90) : Color(200, 165, 188, 210));
        g.DrawString(vsLine, -1, &fSub, RectF(cx - 34.0f, cy + 56.0f, 68.0f, 14.0f), &sfCenter, &vsBrush);
    }

    void RenderAndPresent(HWND h, int screenX, int screenY, const CabinGaugeTelemetry& t) {
        HDC screenDC = GetDC(nullptr);
        if (!screenDC) return;
        HDC memDC = CreateCompatibleDC(screenDC);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = kWinW;
        bmi.bmiHeader.biHeight = -kWinH; // top-down 32-bit ARGB
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        HBITMAP hbm = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (hbm) {
            HGDIOBJ oldBm = SelectObject(memDC, hbm);
            {
                Gdiplus::Graphics g(memDC);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
                g.Clear(Gdiplus::Color(0, 0, 0, 0));

                // Subtle curved connecting bridge behind the two dials
                Gdiplus::SolidBrush bridge(Gdiplus::Color(150, 10, 14, 20));
                g.FillRectangle(&bridge, 108.0f, 76.0f, 220.0f, 64.0f);

                // Left dial: SPD, Right dial: ALT
                DrawSpdDial(g, 108.0f, 108.0f, 96.0f, t);
                DrawAltDial(g, 328.0f, 108.0f, 96.0f, t);
            }

            POINT dstPt{screenX, screenY};
            SIZE  wndSz{kWinW, kWinH};
            POINT srcPt{0, 0};
            BLENDFUNCTION bf{};
            bf.BlendOp = AC_SRC_OVER;
            bf.SourceConstantAlpha = 255;
            bf.AlphaFormat = AC_SRC_ALPHA;
            UpdateLayeredWindow(h, screenDC, &dstPt, &wndSz, memDC, &srcPt, 0, &bf, ULW_ALPHA);

            SelectObject(memDC, oldBm);
            DeleteObject(hbm);
        }
        DeleteDC(memDC);
        ReleaseDC(nullptr, screenDC);
    }

    void UiThread() {
        Gdiplus::GdiplusStartupInput gdipIn{};
        ULONG_PTR gdipToken = 0;
        const bool gdipOk = (Gdiplus::GdiplusStartup(&gdipToken, &gdipIn, nullptr) == Gdiplus::Ok);

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hInst_;
        wc.lpszClassName = L"APBU_CabinGaugeOverlay";
        RegisterClassExW(&wc);

        HWND createdHwnd = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
            wc.lpszClassName, L"APBU Cabin Gauges",
            WS_POPUP,
            0, 0, kWinW, kWinH,
            nullptr, nullptr, hInst_, this
        );
        hwnd_.store(createdHwnd, std::memory_order_release);

        bool shown = false;
        int lastX = -99999, lastY = -99999;

        MSG msg;
        while (running_.load(std::memory_order_acquire)) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    running_.store(false, std::memory_order_release);
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            HWND curHwnd = hwnd_.load(std::memory_order_acquire);
            if (!running_.load(std::memory_order_acquire) || !curHwnd) break;

            CabinGaugeTelemetry snap{};
            bool dirty = false;
            {
                std::lock_guard<std::mutex> lk(mu_);
                snap = telemetry_;
                dirty = dirty_;
                dirty_ = false;
            }

            HWND gameHwnd = FindFocusedGameWindow(curHwnd);
            const bool wantShow = gdipOk && ShouldShowCabinGauges(
                hostActive_.load(std::memory_order_acquire),
                gameHwnd != nullptr,
                snap.active);

            if (!wantShow) {
                if (shown) {
                    ShowWindow(curHwnd, SW_HIDE);
                    shown = false;
                    visible_.store(false, std::memory_order_release);
                }
                Sleep(33);
                continue;
            }

            RECT cr{};
            POINT tl{0, 0};
            GetClientRect(gameHwnd, &cr);
            ClientToScreen(gameHwnd, &tl);
            const int cw = cr.right - cr.left;
            const int ch = cr.bottom - cr.top;
            const int targetX = tl.x + (cw - kWinW) / 2;
            const int targetY = tl.y + std::max(16, ch - kWinH - 22);

            const bool moved = (targetX != lastX || targetY != lastY);
            if (!shown || dirty || moved) {
                RenderAndPresent(curHwnd, targetX, targetY, snap);
                lastX = targetX;
                lastY = targetY;
                if (!shown) {
                    ShowWindow(curHwnd, SW_SHOWNOACTIVATE);
                    SetWindowPos(curHwnd, HWND_TOPMOST, targetX, targetY, kWinW, kWinH,
                                 SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE);
                    shown = true;
                    visible_.store(true, std::memory_order_release);
                }
            }
            Sleep(16);
        }

        HWND cleanupHwnd = hwnd_.exchange(nullptr, std::memory_order_acq_rel);
        if (cleanupHwnd) {
            DestroyWindow(cleanupHwnd);
        }
        UnregisterClassW(wc.lpszClassName, hInst_);
        if (gdipOk) {
            Gdiplus::GdiplusShutdown(gdipToken);
        }
    }

    HINSTANCE hInst_ = nullptr;
    std::atomic<HWND> hwnd_{nullptr};
    std::mutex mu_;
    CabinGaugeTelemetry telemetry_{};
    bool dirty_ = false;
    std::atomic<bool> running_{false};
    std::atomic<bool> hostActive_{false};
    std::atomic<bool> visible_{false};
    std::thread thread_;
};

} // namespace apbu
