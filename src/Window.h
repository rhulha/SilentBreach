#pragma once
#include <windows.h>
#include <string>

class Window {
public:
    Window(int width, int height, const std::string& title);
    ~Window();

    bool processMessages();
    void toggleFullscreen();
    void captureMouse();
    void releaseMouse();
    HWND getHandle() const { return hwnd; }
    int getWidth() const { return width; }
    int getHeight() const { return height; }

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

    HWND hwnd = nullptr;
    int width, height;
    bool shouldClose = false;
    bool isFullscreen = false;
    WINDOWPLACEMENT windowPlacement = {};

    static Window* instance;
};
