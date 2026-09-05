#include "Input.h"

Input::Input() = default;

Input::~Input() = default;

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
    HRAWINPUT hRawInput = (HRAWINPUT)lparam;
    RAWINPUT raw;
    UINT size = sizeof(raw);

    if (GetRawInputData(hRawInput, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) > 0) {
        if (raw.header.dwType == RIM_TYPEMOUSE) {
            mouseDeltaX += raw.data.mouse.lLastX;
            mouseDeltaY += raw.data.mouse.lLastY;
        }
    }
    PRAWINPUT pRaw = &raw;
    DefRawInputProc(&pRaw, 1, sizeof(RAWINPUTHEADER));
}

bool Input::isKeyPressed(int vk) const {
    return window && GetForegroundWindow() == window && (GetAsyncKeyState(vk) & 0x8000) != 0;
}
