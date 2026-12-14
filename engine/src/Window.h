#pragma once
#include <windows.h>
#include <string>

class Input;

class Window {
public:
    Window(int width, int height, const std::string& title, bool visible = true, bool fullscreen = false);
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    bool processMessages(Input& input);
    void toggleFullscreen();
    bool fullscreen() const { return isFullscreen; }
    void setGameplayCapture(bool enabled);
    HWND getHandle() const { return hwnd; }
    int getWidth() const { return width; }
    int getHeight() const { return height; }

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

    void refreshMouse();
    void releaseMouse();
    void fitMonitor();

    HWND hwnd = nullptr;
    int width, height;
    bool gameplayCapture = true;
    bool captured = false, sizing = false;
    bool isFullscreen = false;
    WINDOWPLACEMENT windowPlacement{sizeof(WINDOWPLACEMENT)};
};
