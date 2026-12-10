// Keeps the game window rendering while Windows runs its modal move/resize loop (D42).
// Dragging or resizing a window makes DispatchMessage() block inside DefWindowProc until
// the mouse is released, so the raylib/GLFW main loop stops presenting. A subclassed
// window procedure starts a timer on WM_ENTERSIZEMOVE; each WM_TIMER calls back into the
// runtime to draw and swap one frame (without polling events, which would steal the
// modal loop's mouse messages). Kept separate from ps2_runtime.cpp: windows.h clashes
// with raylib's names.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace
{
    constexpr UINT_PTR kModalTimerId = 0x52454F31u; // 'REO1'
    WNDPROC g_prevProc = nullptr;
    void (*g_render)() = nullptr;
    bool g_inRender = false;
    bool g_fullscreenChord = false;
    WINDOWPLACEMENT g_windowedPlacement{sizeof(WINDOWPLACEMENT)};
    LONG_PTR g_windowedStyle = 0;
    bool g_havePlacement = false;
    bool g_cursorHidden = false;

    void restoreCursor()
    {
        if (g_cursorHidden)
        {
            SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
            g_cursorHidden = false;
        }
    }

    bool fullscreenClient(HWND hwnd)
    {
        if (GetForegroundWindow() != hwnd || IsIconic(hwnd) ||
            (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_OVERLAPPEDWINDOW)) return false;
        RECT bounds{};
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (!GetWindowRect(hwnd, &bounds) ||
            !GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
        return bounds.left <= monitor.rcMonitor.left && bounds.top <= monitor.rcMonitor.top &&
               bounds.right >= monitor.rcMonitor.right && bounds.bottom >= monitor.rcMonitor.bottom;
    }

    void updateCursor(HWND hwnd)
    {
        POINT point{};
        RECT client{};
        if (fullscreenClient(hwnd) && GetCursorPos(&point) && ScreenToClient(hwnd, &point) &&
            GetClientRect(hwnd, &client) && PtInRect(&client, point))
        {
            if (!g_cursorHidden)
            {
                TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&track);
            }
            SetCursor(nullptr);
            g_cursorHidden = true;
        }
        else restoreCursor();
    }

    void toggleBorderless(HWND hwnd)
    {
        const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        if (style & WS_OVERLAPPEDWINDOW)
        {
            g_windowedStyle = style;
            g_windowedPlacement.length = sizeof(g_windowedPlacement);
            g_havePlacement = GetWindowPlacement(hwnd, &g_windowedPlacement) != FALSE;
            MONITORINFO monitor{sizeof(MONITORINFO)};
            if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) return;
            SetWindowLongPtrW(hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(hwnd, HWND_TOP, monitor.rcMonitor.left, monitor.rcMonitor.top,
                monitor.rcMonitor.right - monitor.rcMonitor.left, monitor.rcMonitor.bottom - monitor.rcMonitor.top,
                SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
            std::fprintf(stderr, "[HOST-WINDOW] fullscreen=1 (Ctrl+Enter)\n");
        }
        else
        {
            SetWindowLongPtrW(hwnd, GWL_STYLE, g_havePlacement ? g_windowedStyle : style | WS_OVERLAPPEDWINDOW);
            if (g_havePlacement) SetWindowPlacement(hwnd, &g_windowedPlacement);
            else
            {
                auto dimension = [](const char* name, int fallback, int minimum, int maximum) {
                    const char* value = std::getenv(name);
                    return value ? std::clamp(std::atoi(value), minimum, maximum) : fallback;
                };
                RECT rect{0,0,dimension("REO_WINDOW_WIDTH",1024,320,8192),dimension("REO_WINDOW_HEIGHT",768,240,4320)};
                AdjustWindowRectExForDpi(&rect, static_cast<DWORD>(style | WS_OVERLAPPEDWINDOW), FALSE,
                    static_cast<DWORD>(GetWindowLongPtrW(hwnd,GWL_EXSTYLE)), GetDpiForWindow(hwnd));
                SetWindowPos(hwnd, nullptr, 80, 60, rect.right-rect.left, rect.bottom-rect.top, SWP_NOZORDER);
            }
            SetWindowPos(hwnd, nullptr, 0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);
            std::fprintf(stderr, "[HOST-WINDOW] fullscreen=0 (Ctrl+Enter)\n");
        }
    }

    LRESULT CALLBACK modalAwareProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        switch (msg)
        {
        case WM_KEYDOWN:
            if (wParam == VK_RETURN && (GetKeyState(VK_CONTROL) & 0x8000))
            {
                g_fullscreenChord = true;
                if (!(lParam & (1LL << 30))) toggleBorderless(hwnd);
                return 0;
            }
            break;
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && fullscreenClient(hwnd))
            {
                updateCursor(hwnd);
                if (g_cursorHidden) return TRUE;
            }
            else restoreCursor();
            break;
        case WM_KILLFOCUS:
            g_fullscreenChord = false;
            restoreCursor();
            break;
        case WM_ACTIVATEAPP:
            if (!wParam) restoreCursor();
            break;
        case WM_MOUSELEAVE:
        case WM_DESTROY:
            restoreCursor();
            break;
        case WM_KEYUP:
            if (wParam == VK_RETURN && g_fullscreenChord) { g_fullscreenChord = false; return 0; }
            break;
        case WM_ENTERSIZEMOVE:
            SetTimer(hwnd, kModalTimerId, USER_TIMER_MINIMUM, nullptr); // 10 ms
            break;
        case WM_EXITSIZEMOVE:
            KillTimer(hwnd, kModalTimerId);
            break;
        case WM_TIMER:
            if (wParam == kModalTimerId)
            {
                if (g_render && !g_inRender)
                {
                    g_inRender = true;
                    g_render();
                    g_inRender = false;
                }
                return 0;
            }
            break;
        default:
            break;
        }
        const auto result = CallWindowProcW(g_prevProc, hwnd, msg, wParam, lParam);
        if (msg == WM_WINDOWPOSCHANGED || msg == WM_STYLECHANGED || msg == WM_SIZE ||
            msg == WM_SETFOCUS || msg == WM_MOUSEMOVE || (msg == WM_ACTIVATEAPP && wParam))
            updateCursor(hwnd);
        return result;
    }
}

void ps2InstallModalRender(void *nativeWindow, void (*render)())
{
    HWND hwnd = static_cast<HWND>(nativeWindow);
    if (!hwnd || g_prevProc)
        return;
    g_render = render;
    g_prevProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&modalAwareProc)));
}

namespace
{
    HWND g_presentWindow = nullptr;
    int g_presentWidth = 0, g_presentHeight = 0;

    // Input passes through to the raylib window underneath.
    LRESULT CALLBACK presentProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        if (msg == WM_NCHITTEST) return HTTRANSPARENT;
        if (msg == WM_ERASEBKGND) return 1;
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

// Newer NVIDIA and AMD drivers can present the raylib window's OpenGL context through
// their own DXGI swap chain; a second flip-model swap chain on that window then fails
// with E_ACCESSDENIED. The resident GPU presenter therefore draws into a child window
// that OpenGL never touches, sized to the parent's client area. Call on the window thread.
void *ps2PresentationWindow(void *nativeWindow, int width, int height)
{
    HWND parent = static_cast<HWND>(nativeWindow);
    if (!parent)
        return nullptr;
    if (!g_presentWindow)
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = presentProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"REOPresentation";
        RegisterClassW(&wc);
        SetWindowLongPtrW(parent, GWL_STYLE, GetWindowLongPtrW(parent, GWL_STYLE) | WS_CLIPCHILDREN);
        g_presentWindow = CreateWindowExW(WS_EX_NOPARENTNOTIFY, wc.lpszClassName, L"",
            WS_CHILD | WS_VISIBLE | WS_DISABLED | WS_CLIPSIBLINGS, 0, 0, std::max(width, 1),
            std::max(height, 1), parent, nullptr, wc.hInstance, nullptr);
        if (!g_presentWindow)
        {
            std::fprintf(stderr, "[HOST-WINDOW] presentation child unavailable (%lu); using main window\n",
                GetLastError());
            return parent;
        }
        g_presentWidth = width;
        g_presentHeight = height;
        std::fprintf(stderr, "[HOST-WINDOW] presentation child=%p parent=%p size=%dx%d\n",
            static_cast<void *>(g_presentWindow), static_cast<void *>(parent), width, height);
    }
    if (width > 0 && height > 0 && (width != g_presentWidth || height != g_presentHeight))
    {
        SetWindowPos(g_presentWindow, nullptr, 0, 0, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        g_presentWidth = width;
        g_presentHeight = height;
    }
    return g_presentWindow;
}
#elif defined(__APPLE__) && defined(REO_MACOS_METAL_PRESENT)
void* reoMetalLayerForWindow(void* nativeWindow, int width, int height);
void ps2InstallModalRender(void *, void (*)()) {}
void *ps2PresentationWindow(void *nativeWindow, int width, int height) {
    return reoMetalLayerForWindow(nativeWindow, width, height);
}
#else
void ps2InstallModalRender(void *, void (*)()) {}
void *ps2PresentationWindow(void *nativeWindow, int, int) { return nativeWindow; }
#endif
