#pragma once
#include <windows.h>

class Input {
public:
    void registerWindow(HWND hwnd);
    void processRawInput(LPARAM lparam);

    bool isKeyPressed(int vk) const;
    bool isFocused() const { return window && GetForegroundWindow() == window; }
    int getMouseDeltaX() const { return mouseDeltaX; }
    int getMouseDeltaY() const { return mouseDeltaY; }
    void addWheelDelta(int delta) { wheelDelta += delta; }
    int getWheelDelta() const { return wheelDelta; }
    void resetMouseDelta() { mouseDeltaX = mouseDeltaY = wheelDelta = 0; }

private:
    int mouseDeltaX = 0, mouseDeltaY = 0, wheelDelta = 0;
    HWND window = nullptr;
};
