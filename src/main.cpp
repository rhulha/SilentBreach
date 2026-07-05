#include "Window.h"
#include "Renderer.h"
#include "Game.h"
#include "Input.h"
#include <chrono>
#include <fstream>
#include <thread>

std::ofstream g_debugLog("DirectXFPS_debug.log");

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
            pThis->captureMouse();
            return 0;
        case WM_KILLFOCUS:
            pThis->releaseMouse();
            return 0;
    }

    return DefWindowProc(hwnd, msg, wparam, lparam);
}

Window::Window(int w, int h, const std::string& title) : width(w), height(h) {
    const wchar_t CLASS_NAME[] = L"DirectXFPS";

    WNDCLASS wc = {};
    wc.lpfnWndProc = windowProc;
    wc.lpszClassName = CLASS_NAME;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    RegisterClass(&wc);

    std::wstring wtitle(title.begin(), title.end());

    hwnd = CreateWindowEx(0, CLASS_NAME, wtitle.c_str(), WS_OVERLAPPEDWINDOW | WS_VISIBLE,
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

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    try {
        g_debugLog << "Starting app..." << std::endl << std::flush;
        OutputDebugStringA("Creating window...\n");
        Window window(1280, 720, "DirectX 12 FPS");
        g_debugLog << "Window created" << std::endl << std::flush;

        g_debugLog << "Creating renderer..." << std::endl << std::flush;
        OutputDebugStringA("Creating renderer...\n");
        Renderer renderer(window.getWidth(), window.getHeight(), window.getHandle());
        g_debugLog << "Renderer created" << std::endl << std::flush;

        g_debugLog << "Initializing input..." << std::endl << std::flush;
        Input input;
        g_debugLog << "Input initialized" << std::endl << std::flush;

        g_debugLog << "Creating game..." << std::endl << std::flush;
        Game game(renderer);
        g_debugLog << "Game created" << std::endl << std::flush;

        g_debugLog << "Registering window..." << std::endl << std::flush;
        input.registerWindow(window.getHandle());
        window.captureMouse();
        g_debugLog << "Window registered, entering game loop" << std::endl << std::flush;

        auto lastTime = std::chrono::high_resolution_clock::now();
        g_debugLog << "Game loop: starting" << std::endl << std::flush;

        int frameCount = 0;
        while (true) {
            frameCount++;
            if (frameCount <= 5) {
                g_debugLog << "Frame " << frameCount << ": processMessages..." << std::endl << std::flush;
            }

            bool shouldExit = false;
            MSG msg = {};
            while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    g_debugLog << "WM_QUIT received at frame " << frameCount << std::endl << std::flush;
                    shouldExit = true;
                    break;
                }

                if (msg.message == WM_INPUT) {
                    input.processRawInput(msg.lParam);
                    continue;
                }

                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }

            if (shouldExit) {
                break;
            }

            if (frameCount <= 5) {
                g_debugLog << "Frame " << frameCount << ": update/render..." << std::endl << std::flush;
            }

            auto now = std::chrono::high_resolution_clock::now();
            float dt = std::chrono::duration<float>(now - lastTime).count();
            lastTime = now;

            try {
                game.update(dt, input);
                game.render();
                input.resetMouseDelta();
            } catch (const std::exception& e) {
                g_debugLog << "Exception in game loop: " << e.what() << std::endl << std::flush;
                throw;
            }

            if (input.isKeyPressed(VK_ESCAPE)) {
                g_debugLog << "Escape pressed, exiting" << std::endl << std::flush;
                break;
            }

            if (input.isKeyPressed(VK_F11)) {
                window.toggleFullscreen();
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }

            if (frameCount <= 5) {
                g_debugLog << "Frame " << frameCount << ": done" << std::endl << std::flush;
            }
        }

        g_debugLog << "Game loop ended, total frames: " << frameCount << std::endl << std::flush;
        return 0;
    } catch (const std::exception& e) {
        std::string msg = std::string("EXCEPTION: ") + e.what();
        g_debugLog << msg << std::endl << std::flush;
        OutputDebugStringA(msg.c_str());
        OutputDebugStringA("\n");
        MessageBoxA(nullptr, e.what(), "DirectXFPS Error", MB_OK | MB_ICONERROR);
        return 1;
    } catch (...) {
        g_debugLog << "UNKNOWN EXCEPTION CAUGHT" << std::endl << std::flush;
        OutputDebugStringA("Unknown exception caught\n");
        MessageBoxA(nullptr, "Unknown error occurred", "DirectXFPS Error", MB_OK | MB_ICONERROR);
        return 1;
    }
}
