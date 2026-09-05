#include "Window.h"
#include <stdexcept>

Window* Window::instance = nullptr;

LRESULT CALLBACK Window::windowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    Window* pThis = nullptr;
    if (msg == WM_CREATE) {
        CREATESTRUCT* pCreate = reinterpret_cast<CREATESTRUCT*>(lparam);
        pThis = reinterpret_cast<Window*>(pCreate->lpCreateParams);
        SetWindowLongPtr(hwnd, GWLP_USERDATA, (LONG_PTR)pThis);
    } else {
        pThis = reinterpret_cast<Window*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
    }

    if (!pThis && msg != WM_CREATE) return DefWindowProc(hwnd, msg, wparam, lparam);

    switch (msg) {
        case WM_DESTROY:
            pThis->shouldClose = true;
            PostQuitMessage(0);
            return 0;
        case WM_CLOSE:
            pThis->shouldClose = true;
            PostQuitMessage(0);
            return 0;
        case WM_SETFOCUS:
            if (pThis->gameplayCapture) pThis->captureMouse();
            return 0;
        case WM_KILLFOCUS:
            pThis->releaseMouse();
            return 0;
    }

    return DefWindowProc(hwnd, msg, wparam, lparam);
}

Window::Window(int w, int h, const std::string& title, bool visible) : width(w), height(h) {
    const wchar_t CLASS_NAME[] = L"EngineWindow";

    WNDCLASS wc = {};
    wc.lpfnWndProc = windowProc;
    wc.lpszClassName = CLASS_NAME;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClass(&wc);

    std::wstring wtitle(title.begin(), title.end());

    hwnd = CreateWindowEx(0, CLASS_NAME, wtitle.c_str(), WS_OVERLAPPEDWINDOW | (visible ? WS_VISIBLE : 0),
                          CW_USEDEFAULT, CW_USEDEFAULT, width, height, nullptr, nullptr,
                          GetModuleHandle(nullptr), this);

    if (!hwnd) throw std::runtime_error("Failed to create window");

    instance = this;

    RECT rect;
    GetClientRect(hwnd, &rect);
    width = rect.right - rect.left;
    height = rect.bottom - rect.top;
}

Window::~Window() {
    releaseMouse();
    if (hwnd) DestroyWindow(hwnd);
}

bool Window::processMessages() {
    MSG msg = {};
    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return !shouldClose;
}

void Window::captureMouse() {
    RECT rect;
    GetClientRect(hwnd, &rect);
    POINT tl = {rect.left, rect.top};
    POINT br = {rect.right, rect.bottom};
    ClientToScreen(hwnd, &tl);
    ClientToScreen(hwnd, &br);
    RECT clip = {tl.x, tl.y, br.x, br.y};
    ClipCursor(&clip);
    while (ShowCursor(FALSE) >= 0) {}
}

void Window::releaseMouse() {
    ClipCursor(nullptr);
    while (ShowCursor(TRUE) < 0) {}
}

void Window::setGameplayCapture(bool enabled) {
    if (gameplayCapture == enabled) return;
    gameplayCapture=enabled;
    if (enabled && GetForegroundWindow()==hwnd) captureMouse();
    else releaseMouse();
}

void Window::toggleFullscreen() {
    DWORD style = GetWindowLong(hwnd, GWL_STYLE);
    if (isFullscreen) {
        SetWindowLong(hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(hwnd, &windowPlacement);
        isFullscreen = false;
    } else {
        GetWindowPlacement(hwnd, &windowPlacement);
        SetWindowLong(hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
        SetWindowPos(hwnd, HWND_TOP, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), SWP_NOZORDER | SWP_FRAMECHANGED);
        isFullscreen = true;
    }
    captureMouse();
}
