#include "Window.h"
#include "Input.h"
#include <stdexcept>
#include <algorithm>

LRESULT CALLBACK Window::windowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto* window = reinterpret_cast<Window*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        window = static_cast<Window*>(reinterpret_cast<CREATESTRUCT*>(lparam)->lpCreateParams);
        window->hwnd = hwnd;
        SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (!window) return DefWindowProc(hwnd, msg, wparam, lparam);

    switch (msg) {
        case WM_DESTROY:
        case WM_CLOSE:
            PostQuitMessage(0);
            return 0;
        case WM_GETMINMAXINFO:
            // Off-screen render checks can request a client larger than the
            // desktop. Keep the system's normal drag limits for visible windows.
            if (!IsWindowVisible(hwnd)) {
                auto* limits = reinterpret_cast<MINMAXINFO*>(lparam);
                limits->ptMaxTrackSize = {16384, 16384};
                return 0;
            }
            break;
        case WM_SIZE:
            // Remember only the most recent client size. DXGI resizes after
            // message dispatch, never from a nested Win32 callback.
            window->width = wparam == SIZE_MINIMIZED ? 0 : LOWORD(lparam);
            window->height = wparam == SIZE_MINIMIZED ? 0 : HIWORD(lparam);
            window->refreshMouse();
            return 0;
        case WM_ENTERSIZEMOVE:
            window->sizing = true;
            window->releaseMouse();
            return 0;
        case WM_EXITSIZEMOVE:
            window->sizing = false;
            window->refreshMouse();
            return 0;
        case WM_MOVE:
        case WM_SETFOCUS:
            window->refreshMouse();
            return 0;
        case WM_KILLFOCUS:
            window->releaseMouse();
            return 0;
        case WM_SETCURSOR:
            if (window->captured && LOWORD(lparam) == HTCLIENT) {
                SetCursor(nullptr);
                return TRUE;
            }
            break;
        case WM_DISPLAYCHANGE:
            if (window->isFullscreen) window->fitMonitor();
            break;
        case WM_DPICHANGED: {
            const RECT& r = *reinterpret_cast<const RECT*>(lparam);
            if (window->isFullscreen) window->fitMonitor();
            else SetWindowPos(hwnd, nullptr, r.left, r.top, r.right-r.left, r.bottom-r.top,
                              SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_SYSCHAR:
            if (wparam == VK_RETURN) return 0;
            break;
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (wparam == VK_F11 || (wparam == VK_RETURN && (lparam & (1L << 29)))) {
                if (!(lparam & (1L << 30))) window->toggleFullscreen();
                return 0;
            }
            break;
    }
    return DefWindowProc(hwnd, msg, wparam, lparam);
}

Window::Window(int w, int h, const std::string& title, bool visible, bool fullscreen)
    : width(w), height(h) {
    const wchar_t CLASS_NAME[] = L"EngineWindow";

    WNDCLASS wc = {};
    wc.lpfnWndProc = windowProc;
    wc.lpszClassName = CLASS_NAME;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClass(&wc);

    std::wstring wtitle(title.begin(), title.end());

    // Create hidden so the initial fullscreen transition never flashes a
    // decorated window. The requested dimensions are client pixels.
    hwnd = CreateWindowEx(0, CLASS_NAME, wtitle.c_str(), WS_OVERLAPPEDWINDOW,
                          CW_USEDEFAULT, CW_USEDEFAULT, w, h, nullptr, nullptr,
                          GetModuleHandle(nullptr), this);
    if (!hwnd) throw std::runtime_error("Failed to create window");

    RECT frame{0, 0, w, h};
    AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, 0, GetDpiForWindow(hwnd));
    MONITORINFO monitor{sizeof(MONITORINFO)};
    GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& work = monitor.rcWork;
    int outerW = frame.right-frame.left, outerH = frame.bottom-frame.top;
    if (visible) {
        outerW = (std::min)(outerW, int(work.right-work.left));
        outerH = (std::min)(outerH, int(work.bottom-work.top));
    }
    SetWindowPos(hwnd, nullptr, (work.left+work.right-outerW)/2, (work.top+work.bottom-outerH)/2,
                 outerW, outerH, SWP_NOACTIVATE | SWP_NOZORDER);
    if (fullscreen) toggleFullscreen();
    if (visible) ShowWindow(hwnd, SW_SHOWNORMAL);
    RECT client{};
    GetClientRect(hwnd, &client);
    width = client.right;
    height = client.bottom;
}

Window::~Window() {
    releaseMouse();
    if (hwnd) DestroyWindow(hwnd);
}

bool Window::processMessages(Input& input) {
    input.resetMouseDelta();
    MSG msg = {};
    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        // The foreground WM_INPUT message must still reach DefWindowProc for cleanup.
        if (msg.hwnd == hwnd && msg.message == WM_INPUT) input.processRawInput(msg.lParam);
        if (msg.hwnd == hwnd && msg.message == WM_MOUSEWHEEL)
            input.addWheelDelta(GET_WHEEL_DELTA_WPARAM(msg.wParam));
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return true;
}

void Window::refreshMouse() {
    if (!gameplayCapture || sizing || !width || !height || GetForegroundWindow() != hwnd) {
        releaseMouse();
        return;
    }
    RECT clip{};
    GetClientRect(hwnd, &clip);
    MapWindowPoints(hwnd, nullptr, reinterpret_cast<POINT*>(&clip), 2);
    ClipCursor(&clip);
    SetCursor(nullptr);
    captured = true;
}

void Window::releaseMouse() {
    if (!captured) return;
    ClipCursor(nullptr);
    SetCursor(LoadCursor(nullptr, IDC_ARROW));
    captured = false;
}

void Window::setGameplayCapture(bool enabled) {
    if (gameplayCapture == enabled) return;
    gameplayCapture = enabled;
    refreshMouse();
}

void Window::fitMonitor() {
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    const auto& r = monitor.rcMonitor;
    SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right-r.left, r.bottom-r.top,
                 SWP_FRAMECHANGED | SWP_NOACTIVATE);
}

void Window::toggleFullscreen() {
    releaseMouse();
    if (!isFullscreen) {
        if (!GetWindowPlacement(hwnd, &windowPlacement)) return;
        if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
        isFullscreen = true;
        const LONG style = GetWindowLong(hwnd, GWL_STYLE);
        SetWindowLong(hwnd, GWL_STYLE, (style & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        fitMonitor();
    } else {
        isFullscreen = false;
        const LONG style = GetWindowLong(hwnd, GWL_STYLE);
        SetWindowLong(hwnd, GWL_STYLE, (style & ~WS_POPUP) | WS_OVERLAPPEDWINDOW);
        // Startup enters fullscreen before the first ShowWindow call.
        if (!IsWindowVisible(hwnd)) windowPlacement.showCmd = SW_HIDE;
        else if (windowPlacement.showCmd == SW_HIDE) windowPlacement.showCmd = SW_SHOWNORMAL;
        SetWindowPlacement(hwnd, &windowPlacement);
        SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE |
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    refreshMouse();
}
