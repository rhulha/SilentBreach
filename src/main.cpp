#include "Window.h"
#include "Renderer.h"
#include "Game.h"
#include "Input.h"
#include <chrono>
#include <fstream>
#include <string_view>

std::ofstream g_debugLog("DirectXFPS_debug.log");

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR arguments, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const std::string_view options(arguments);
    const bool windowed = options.find("--windowed") != std::string_view::npos;
    const bool benchmark = options.find("--benchmark-vegetation") != std::string_view::npos;
    const bool selfTest = options.find("--self-test") != std::string_view::npos;
    try {
        g_debugLog << "Starting app..." << std::endl;
        OutputDebugStringA("Creating window...\n");
        Window window(1280, 720, "Silent Breach - Jungle Lab", !selfTest && !benchmark,
                      !selfTest && !windowed);
        g_debugLog << "Window created " << window.getWidth() << "x" << window.getHeight() << std::endl;

        g_debugLog << "Creating renderer..." << std::endl;
        OutputDebugStringA("Creating renderer...\n");
        Renderer renderer(window.getWidth(), window.getHeight(), window.getHandle());
        g_debugLog << "Renderer created" << std::endl;

        g_debugLog << "Creating game..." << std::endl;
        Game game(renderer);
        g_debugLog << "Game created" << std::endl;
        if (benchmark) return game.benchmarkVegetation() ? 0 : 2;
        if (selfTest) return game.runEncounterChecks(window) ? 0 : 2;

        Input input;
        input.registerWindow(window.getHandle());
        using Clock = std::chrono::steady_clock;
        auto lastTime = Clock::now();
        int frameCount = 0;
        while (window.processMessages(input)) {
            const auto now = Clock::now();
            const float dt = std::chrono::duration<float>(now - lastTime).count();
            lastTime = now;

            game.update(dt, input);
            window.setGameplayCapture(game.capturesMouse());
            if (!window.getWidth() || !window.getHeight()) {
                WaitMessage();
                lastTime = Clock::now();
                continue;
            }

            renderer.resize(window.getWidth(), window.getHeight());
            game.render();
            ++frameCount;
            if (input.isKeyPressed(VK_ESCAPE)) break;
        }
        g_debugLog << "Game loop ended, total frames: " << frameCount << std::endl;
        return 0;
    } catch (const std::exception& e) {
        std::string msg = std::string("EXCEPTION: ") + e.what();
        g_debugLog << msg << std::endl;
        OutputDebugStringA(msg.c_str());
        OutputDebugStringA("\n");
        if (!selfTest && !benchmark) MessageBoxA(nullptr, e.what(), "DirectXFPS Error", MB_OK | MB_ICONERROR);
        return 1;
    } catch (...) {
        g_debugLog << "UNKNOWN EXCEPTION CAUGHT" << std::endl;
        OutputDebugStringA("Unknown exception caught\n");
        if (!selfTest && !benchmark) MessageBoxA(nullptr, "Unknown error occurred", "DirectXFPS Error", MB_OK | MB_ICONERROR);
        return 1;
    }
}
