#pragma once
#include <windows.h>

class Input {
public:
    Input();
    ~Input();

    void registerWindow(HWND hwnd);
    void processRawInput(LPARAM lparam);

    bool isKeyPressed(int vk) const;
    bool isFocused() const { return window && GetForegroundWindow() == window; }
    int getMouseDeltaX() const { return mouseDeltaX; }
    int getMouseDeltaY() const { return mouseDeltaY; }
    void resetMouseDelta() { mouseDeltaX = mouseDeltaY = 0; }

private:
    int mouseDeltaX = 0, mouseDeltaY = 0;
    HWND window = nullptr;
};
