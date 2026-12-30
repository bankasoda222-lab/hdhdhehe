// ============================================================
// Mouse Calibration Utility v7.1
// Настройка плавности, стабилизации и визуализации движений мыши.
// ============================================================

#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <commctrl.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <map>
#include <random>
#include <algorithm>

#pragma comment(lib, "comctl32.lib")

// ============ КОНФИГ ============
struct Config {
    bool calibrationEnabled = true;
    float horizontalBias = 0.7f;
    float verticalBias = 1.1f;
    float decayFactor = 0.86f;
    int maxDelta = 5;
    float jitterAmplitude = 0.5f;

    bool adaptiveEnabled = true;
    int adaptiveRampMs = 400;
    float adaptiveMinFactor = 0.4f;

    bool smoothingEnabled = true;
    float smoothingFactor = 0.12f;
    int smoothingMaxDelta = 4;
    int smoothingRadius = 90;
    int smoothingDeadzone = 8;
    int sampleStep = 6;

    int refR = 255, refG = 0, refB = 0;
    int refTolerance = 40;

    bool autoWeaponEnabled = true;
    int flashR = 255, flashG = 200, flashB = 100;
    int flashTolerance = 60;
    int flashScanStep = 8;
    float flashScanYStart = 0.6f;
    float flashScanYEnd = 1.0f;

    bool autoAimPriority = true;
    int headOffsetPx = -18;
    int chestOffsetPx = -8;
    int bodyOffsetPx = 0;
    int smallTargetPx = 30;
    int mediumTargetPx = 60;

    bool antiDetectEnabled = true;
    float microPauseChance = 0.02f;
    int microPauseMs = 30;
    bool humanCurve = true;

    int tickMs = 10;
    bool whEnabled = true;
};

static Config g_config;

// ============ УТИЛИТЫ ============
namespace math_utils {
    inline float clamp(float v, float lo, float hi) {
        return v < lo ? lo : (v > hi ? hi : v);
    }
    inline float vary(float a, float b) {
        static std::mt19937 rng(std::random_device{}());
        std::uniform_real_distribution<float> dist(a, b);
        return dist(rng);
    }
    inline float humanCurve(float x, bool enabled) {
        if (!enabled) return x;
        float t = clamp(x, 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }
    inline bool matchColor(int r, int g, int b, int tr, int tg, int tb, int tol) {
        return std::abs(r - tr) <= tol && std::abs(g - tg) <= tol && std::abs(b - tb) <= tol;
    }
}

// ============ ЗАХВАТ ЭКРАНА ============
class ScreenCapture {
public:
    bool init() {
        hdcScreen = GetDC(nullptr);
        w = GetSystemMetrics(SM_CXSCREEN);
        h = GetSystemMetrics(SM_CYSCREEN);
        if (w <= 0 || h <= 0) return false;
        hdcMem = CreateCompatibleDC(hdcScreen);
        hBitmap = CreateCompatibleBitmap(hdcScreen, w, h);
        if (!hBitmap) return false;
        SelectObject(hdcMem, hBitmap);
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        buffer.resize((size_t)w * h * 4);
        return true;
    }

    void shutdown() {
        if (hBitmap) { DeleteObject(hBitmap); hBitmap = nullptr; }
        if (hdcMem) { DeleteDC(hdcMem); hdcMem = nullptr; }
        if (hdcScreen) { ReleaseDC(nullptr, hdcScreen); hdcScreen = nullptr; }
    }

    bool capture() {
        if (!hdcScreen || !hdcMem) return false;
        if (!BitBlt(hdcMem, 0, 0, w, h, hdcScreen, 0, 0, SRCCOPY)) return false;
        BITMAPINFO bmi2 = bmi;
        if (!GetDIBits(hdcMem, hBitmap, 0, h, buffer.data(), &bmi2, DIB_RGB_COLORS))
            return false;
        return true;
    }

    COLORREF getPixel(int x, int y) const {
        if (x < 0 || y < 0 || x >= w || y >= h) return 0;
        size_t off = ((size_t)y * w + x) * 4;
        return RGB(buffer[off + 2], buffer[off + 1], buffer[off]);
    }

    int width() const { return w; }
    int height() const { return h; }
    bool valid() const { return w > 0 && h > 0 && !buffer.empty(); }

private:
    int w = 0, h = 0;
    HDC hdcScreen = nullptr, hdcMem = nullptr;
    HBITMAP hBitmap = nullptr;
    BITMAPINFO bmi = {};
    std::vector<BYTE> buffer;
};

static ScreenCapture g_capture;

// ============ ПРОФИЛИ ============
struct WeaponProfile {
    float horizontalBias, verticalBias, decayFactor;
    int maxDelta;
    float smoothingFactor;
    int smoothingMaxDelta;
};
static std::map<std::string, WeaponProfile> g_weapons;

static void initWeapons() {
    g_weapons["ak"] = {0.9f, 1.4f, 0.85f, 6, 0.12f, 4};
    g_weapons["m4"] = {0.7f, 1.1f, 0.86f, 5, 0.12f, 4};
    g_weapons["smg"] = {0.5f, 0.8f, 0.88f, 4, 0.14f, 5};
    g_weapons["shotgun"] = {0.4f, 1.8f, 0.80f, 7, 0.10f, 3};
    g_weapons["sniper"] = {0.2f, 0.4f, 0.90f, 3, 0.08f, 2};
    g_weapons["pistol"] = {0.5f, 0.7f, 0.88f, 4, 0.15f, 5};
    g_weapons["lmg"] = {1.1f, 1.6f, 0.84f, 6, 0.11f, 4};
    g_weapons["default"] = {0.7f, 1.1f, 0.86f, 5, 0.12f, 4};
}

// ============ СОСТОЯНИЕ ============
static float g_accX = 0, g_accY = 0;
static float g_moveRemX = 0, g_moveRemY = 0;  // накопление дробной части
static bool g_primaryActive = false;
static bool g_smoothingActive = false;
static DWORD g_primaryStart = 0;
static DWORD g_lastMicroPause = 0;
static std::string g_detectedProfile = "default";

struct EnemyBox { int x, y, w, h, distance; };
static std::vector<EnemyBox> g_enemies;
static HWND g_overlayWnd = nullptr;
static HWND g_mainWnd = nullptr;
static HWND g_whCheck = nullptr;
static HWND g_calCheck = nullptr;
static HWND g_smoothCheck = nullptr;
static HWND g_antiCheck = nullptr;
static HWND g_statusLabel = nullptr;

// ============ АВТО-ОПРЕДЕЛЕНИЕ ============
static std::string detectProfile() {
    if (!g_config.autoWeaponEnabled || !g_capture.valid()) return "default";
    int sw = g_capture.width(), sh = g_capture.height();
    int xStart = (int)(sw * 0.25f), xEnd = (int)(sw * 0.75f);
    int yStart = (int)(sh * g_config.flashScanYStart);
    int yEnd = (int)(sh * g_config.flashScanYEnd);
    int step = g_config.flashScanStep;
    if (step < 1) step = 1;
    int flashPixels = 0;
    for (int x = xStart; x <= xEnd; x += step) {
        for (int y = yStart; y <= yEnd; y += step) {
            COLORREF c = g_capture.getPixel(x, y);
            int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
            if (math_utils::matchColor(r, g, b, g_config.flashR, g_config.flashG, g_config.flashB, g_config.flashTolerance))
                flashPixels++;
        }
    }
    if (flashPixels < 2) return "";
    float density = (float)flashPixels / (((xEnd - xStart) / step) * ((yEnd - yStart) / step));
    if (density > 0.15f) return "shotgun";
    if (density > 0.08f) return "lmg";
    if (density > 0.04f) return "ak";
    if (density > 0.02f) return "m4";
    if (density > 0.01f) return "smg";
    return "pistol";
}

// ============ АИМ ============
static int getAimOffsetY(int heightPx) {
    if (!g_config.autoAimPriority) return g_config.headOffsetPx;
    if (heightPx < g_config.smallTargetPx) return g_config.headOffsetPx;
    if (heightPx < g_config.mediumTargetPx) return g_config.chestOffsetPx;
    return g_config.bodyOffsetPx;
}

static bool sampleProfile(int& outX, int& outY, int& outHeight) {
    if (!g_capture.valid()) return false;
    int cx = g_capture.width() / 2, cy = g_capture.height() / 2;
    int rad = g_config.smoothingRadius, step = g_config.sampleStep;
    if (step < 1) step = 1;
    int bestX = -1, bestY = -1, bestDist = rad;
    int minY = cy, maxY = cy;
    for (int x = cx - rad; x <= cx + rad; x += step) {
        for (int y = cy - rad; y <= cy + rad; y += step) {
            COLORREF c = g_capture.getPixel(x, y);
            int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
            if (math_utils::matchColor(r, g, b, g_config.refR, g_config.refG, g_config.refB, g_config.refTolerance)) {
                int dx = x - cx, dy = y - cy;
                int dist = (int)std::sqrt((float)(dx*dx + dy*dy));
                if (dist < bestDist) { bestDist = dist; bestX = x; bestY = y; }
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }
    if (bestX < 0) return false;
    outHeight = maxY - minY;
    outX = bestX;
    outY = bestY + getAimOffsetY(outHeight);
    return true;
}

// ============ ВВОД ============
static void sendMouseMove(float dx, float dy) {
    g_moveRemX += dx;
    g_moveRemY += dy;
    LONG mx = (LONG)g_moveRemX;
    LONG my = (LONG)g_moveRemY;
    g_moveRemX -= mx;
    g_moveRemY -= my;
    if (mx == 0 && my == 0) return;
    INPUT input = {};
    input.type = INPUT_MOUSE;
    input.mi.dx = mx;
    input.mi.dy = my;
    input.mi.dwFlags = MOUSEEVENTF_MOVE;
    SendInput(1, &input, sizeof(INPUT));
}

// ============ КАЛИБРОВКА ============
static void applyCalibration() {
    if (!g_config.calibrationEnabled || !g_primaryActive) return;
    if (g_detectedProfile == "default") {
        std::string p = detectProfile();
        if (!p.empty()) g_detectedProfile = p;
    }
    auto it = g_weapons.find(g_detectedProfile.empty() ? "default" : g_detectedProfile);
    const WeaponProfile& w = (it != g_weapons.end()) ? it->second : g_weapons["default"];
    float factor = 1.0f;
    if (g_config.adaptiveEnabled) {
        DWORD held = GetTickCount() - g_primaryStart;
        float t = math_utils::clamp((float)held / g_config.adaptiveRampMs, 0.0f, 1.0f);
        factor = g_config.adaptiveMinFactor + (1.0f - g_config.adaptiveMinFactor) * math_utils::humanCurve(t, g_config.humanCurve);
    }
    g_accX += 0.8f * w.horizontalBias * factor;
    g_accY -= 1.2f * w.verticalBias * factor;
    float dx = -g_accX, dy = -g_accY;
    if (g_config.jitterAmplitude > 0) {
        dx += math_utils::vary(-g_config.jitterAmplitude, g_config.jitterAmplitude);
        dy += math_utils::vary(-g_config.jitterAmplitude, g_config.jitterAmplitude);
    }
    dx = math_utils::clamp(dx, -(float)g_config.maxDelta, (float)g_config.maxDelta);
    dy = math_utils::clamp(dy, -(float)g_config.maxDelta, (float)g_config.maxDelta);
    if (std::fabs(dx) > 0.05f || std::fabs(dy) > 0.05f) sendMouseMove(dx, dy);
    g_accX *= w.decayFactor;
    g_accY *= w.decayFactor;
}

// ============ СГЛАЖИВАНИЕ ============
static void applySmoothing() {
    if (!g_config.smoothingEnabled || !g_smoothingActive) return;
    int tx, ty, h;
    if (!sampleProfile(tx, ty, h)) return;
    auto it = g_weapons.find(g_detectedProfile.empty() ? "default" : g_detectedProfile);
    const WeaponProfile& w = (it != g_weapons.end()) ? it->second : g_weapons["default"];
    int cx = g_capture.width() / 2, cy = g_capture.height() / 2;
    float dx = (tx - cx) * w.smoothingFactor;
    float dy = (ty - cy) * w.smoothingFactor;
    if (std::fabs(dx) < g_config.smoothingDeadzone * 0.1f && std::fabs(dy) < g_config.smoothingDeadzone * 0.1f) return;
    if (g_config.jitterAmplitude > 0) {
        dx += math_utils::vary(-0.3f, 0.3f);
        dy += math_utils::vary(-0.3f, 0.3f);
    }
    dx = math_utils::clamp(dx, -(float)w.smoothingMaxDelta, (float)w.smoothingMaxDelta);
    dy = math_utils::clamp(dy, -(float)w.smoothingMaxDelta, (float)w.smoothingMaxDelta);
    if (std::fabs(dx) > 0.05f || std::fabs(dy) > 0.05f) sendMouseMove(dx, dy);
}

// ============ WH ============
static void findEnemies() {
    g_enemies.clear();
    if (!g_capture.valid()) return;
    int sw = g_capture.width(), sh = g_capture.height();
    int step = 6;
    std::vector<std::pair<int, int>> points;
    points.reserve(2000);
    for (int y = 0; y < sh; y += step) {
        for (int x = 0; x < sw; x += step) {
            COLORREF c = g_capture.getPixel(x, y);
            int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
            if (math_utils::matchColor(r, g, b, g_config.refR, g_config.refG, g_config.refB, g_config.refTolerance)) {
                points.push_back({x, y});
                if (points.size() >= 2000) goto done_scan;
            }
        }
    }
done_scan:
    if (points.empty()) return;
    std::vector<bool> used(points.size(), false);
    for (size_t i = 0; i < points.size(); i++) {
        if (used[i]) continue;
        int minX = points[i].first, maxX = points[i].first;
        int minY = points[i].second, maxY = points[i].second;
        used[i] = true;
        for (size_t j = i + 1; j < points.size(); j++) {
            if (used[j]) continue;
            int dx = std::abs(points[j].first - points[i].first);
            int dy = std::abs(points[j].second - points[i].second);
            if (dx < 40 && dy < 60) {
                used[j] = true;
                if (points[j].first < minX) minX = points[j].first;
                if (points[j].first > maxX) maxX = points[j].first;
                if (points[j].second < minY) minY = points[j].second;
                if (points[j].second > maxY) maxY = points[j].second;
            }
        }
        int w = maxX - minX, h = maxY - minY;
        if (w > 10 && h > 20) {
            EnemyBox box;
            box.x = minX; box.y = minY; box.w = w; box.h = h;
            box.distance = (int)(1000.0f / (h + 1));
            g_enemies.push_back(box);
        }
    }
}

static void drawWH(HDC hdc) {
    if (!g_config.whEnabled) return;
    RECT rect = {0, 0, g_capture.width(), g_capture.height()};
    HBRUSH hBrush = CreateSolidBrush(RGB(0, 0, 0));
    FillRect(hdc, &rect, hBrush);
    DeleteObject(hBrush);
    HPEN hPen = CreatePen(PS_SOLID, 2, RGB(255, 0, 0));
    HPEN hOldPen = (HPEN)SelectObject(hdc, hPen);
    for (const auto& e : g_enemies) {
        Rectangle(hdc, e.x, e.y, e.x + e.w, e.y + e.h);
        Rectangle(hdc, e.x - 6, e.y, e.x - 2, e.y + e.h);
    }
    SelectObject(hdc, hOldPen);
    DeleteObject(hPen);
}

// ============ ОКНА ============
static LRESULT CALLBACK OverlayWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hWnd, &ps);
        drawWH(hdc);
        EndPaint(hWnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

static LRESULT CALLBACK MainWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        int y = 10;
        CreateWindow(L"STATIC", L"Mouse Calibration Utility v7.1",
            WS_VISIBLE | WS_CHILD, 10, y, 300, 20, hWnd, nullptr, nullptr, nullptr);
        y += 30;

        g_calCheck = CreateWindow(L"BUTTON", L"Калибровка (отдача)",
            WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX, 10, y, 250, 20,
            hWnd, (HMENU)101, nullptr, nullptr);
        SendMessage(g_calCheck, BM_SETCHECK, g_config.calibrationEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
        y += 25;

        g_smoothCheck = CreateWindow(L"BUTTON", L"Сглаживание (аим)",
            WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX, 10, y, 250, 20,
            hWnd, (HMENU)102, nullptr, nullptr);
        SendMessage(g_smoothCheck, BM_SETCHECK, g_config.smoothingEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
        y += 25;

        g_antiCheck = CreateWindow(L"BUTTON", L"Анти-детект",
            WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX, 10, y, 250, 20,
            hWnd, (HMENU)103, nullptr, nullptr);
        SendMessage(g_antiCheck, BM_SETCHECK, g_config.antiDetectEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
        y += 25;

        g_whCheck = CreateWindow(L"BUTTON", L"WH (визуализация)",
            WS_VISIBLE | WS_CHILD | BS_AUTOCHECKBOX, 10, y, 250, 20,
            hWnd, (HMENU)104, nullptr, nullptr);
        SendMessage(g_whCheck, BM_SETCHECK, g_config.whEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
        y += 35;

        CreateWindow(L"STATIC", L"Horizontal bias:",
            WS_VISIBLE | WS_CHILD, 10, y, 150, 20, hWnd, nullptr, nullptr, nullptr);
        CreateWindow(L"EDIT", L"70",
            WS_VISIBLE | WS_CHILD | WS_BORDER | ES_NUMBER, 170, y, 60, 20,
            hWnd, (HMENU)201, nullptr, nullptr);
        y += 25;

        CreateWindow(L"STATIC", L"Vertical bias:",
            WS_VISIBLE | WS_CHILD, 10, y, 150, 20, hWnd, nullptr, nullptr, nullptr);
        CreateWindow(L"EDIT", L"110",
            WS_VISIBLE | WS_CHILD | WS_BORDER | ES_NUMBER, 170, y, 60, 20,
            hWnd, (HMENU)202, nullptr, nullptr);
        y += 25;

        CreateWindow(L"STATIC", L"Max delta:",
            WS_VISIBLE | WS_CHILD, 10, y, 150, 20, hWnd, nullptr, nullptr, nullptr);
        CreateWindow(L"EDIT", L"5",
            WS_VISIBLE | WS_CHILD | WS_BORDER | ES_NUMBER, 170, y, 60, 20,
            hWnd, (HMENU)203, nullptr, nullptr);
        y += 25;

        CreateWindow(L"STATIC", L"Smoothing factor:",
            WS_VISIBLE | WS_CHILD, 10, y, 150, 20, hWnd, nullptr, nullptr, nullptr);
        CreateWindow(L"EDIT", L"12",
            WS_VISIBLE | WS_CHILD | WS_BORDER | ES_NUMBER, 170, y, 60, 20,
            hWnd, (HMENU)204, nullptr, nullptr);
        y += 25;

        CreateWindow(L"STATIC", L"Smoothing radius:",
            WS_VISIBLE | WS_CHILD, 10, y, 150, 20, hWnd, nullptr, nullptr, nullptr);
        CreateWindow(L"EDIT", L"90",
            WS_VISIBLE | WS_CHILD | WS_BORDER | ES_NUMBER, 170, y, 60, 20,
            hWnd, (HMENU)205, nullptr, nullptr);
        y += 30;

        CreateWindow(L"BUTTON", L"Применить",
            WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON, 10, y, 100, 30,
            hWnd, (HMENU)301, nullptr, nullptr);
        CreateWindow(L"BUTTON", L"Сброс",
            WS_VISIBLE | WS_CHILD | BS_PUSHBUTTON, 120, y, 100, 30,
            hWnd, (HMENU)302, nullptr, nullptr);
        y += 40;

        g_statusLabel = CreateWindow(L"STATIC", L"Статус: готов",
            WS_VISIBLE | WS_CHILD, 10, y, 300, 20, hWnd, nullptr, nullptr, nullptr);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id == 101) g_config.calibrationEnabled = (SendMessage(g_calCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);
        if (id == 102) g_config.smoothingEnabled = (SendMessage(g_smoothCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);
        if (id == 103) g_config.antiDetectEnabled = (SendMessage(g_antiCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);
        if (id == 104) {
            g_config.whEnabled = (SendMessage(g_whCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);
            if (g_overlayWnd) ShowWindow(g_overlayWnd, g_config.whEnabled ? SW_SHOW : SW_HIDE);
        }
        if (id == 301) {
            wchar_t buf[32];
            GetWindowText(GetDlgItem(hWnd, 201), buf, 32);
            g_config.horizontalBias = (float)wcstol(buf, nullptr, 10) / 100.0f;
            GetWindowText(GetDlgItem(hWnd, 202), buf, 32);
            g_config.verticalBias = (float)wcstol(buf, nullptr, 10) / 100.0f;
            GetWindowText(GetDlgItem(hWnd, 203), buf, 32);
            g_config.maxDelta = (int)wcstol(buf, nullptr, 10);
            GetWindowText(GetDlgItem(hWnd, 204), buf, 32);
            g_config.smoothingFactor = (float)wcstol(buf, nullptr, 10) / 100.0f;
            GetWindowText(GetDlgItem(hWnd, 205), buf, 32);
            g_config.smoothingRadius = (int)wcstol(buf, nullptr, 10);
            SetWindowText(g_statusLabel, L"Статус: применено");
        }
        if (id == 302) {
            g_config.horizontalBias = 0.7f;
            g_config.verticalBias = 1.1f;
            g_config.maxDelta = 5;
            g_config.smoothingFactor = 0.12f;
            g_config.smoothingRadius = 90;
            SetWindowText(GetDlgItem(hWnd, 201), L"70");
            SetWindowText(GetDlgItem(hWnd, 202), L"110");
            SetWindowText(GetDlgItem(hWnd, 203), L"5");
            SetWindowText(GetDlgItem(hWnd, 204), L"12");
            SetWindowText(GetDlgItem(hWnd, 205), L"90");
            SetWindowText(g_statusLabel, L"Статус: сброшено");
        }
        return 0;
    }
