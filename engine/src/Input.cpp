#include "Input.h"

void Input::registerWindow(HWND hwnd) {
    window = hwnd;
    RAWINPUTDEVICE rid;
    rid.usUsagePage = 0x01;
    rid.usUsage = 0x02;
    rid.dwFlags = 0; // receive mouse input only while the window is focused
    rid.hwndTarget = hwnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));
}

void Input::processRawInput(LPARAM lparam) {
    RAWINPUT raw{};
    UINT size = sizeof(raw);
    const UINT bytes = GetRawInputData(reinterpret_cast<HRAWINPUT>(lparam), RID_INPUT,
                                       &raw, &size, sizeof(RAWINPUTHEADER));
    if (bytes == UINT(-1) || bytes < sizeof(RAWINPUTHEADER) + sizeof(RAWMOUSE) ||
        raw.header.dwType != RIM_TYPEMOUSE) return;
    mouseDeltaX += raw.data.mouse.lLastX;
    mouseDeltaY += raw.data.mouse.lLastY;
}

bool Input::isKeyPressed(int vk) const {
    return window && GetForegroundWindow() == window && (GetAsyncKeyState(vk) & 0x8000) != 0;
}
