#include "Window.h"
#include "Renderer.h"
#include "Game.h"
#include "Input.h"
#include <chrono>
#include <fstream>
#include <thread>

std::ofstream g_debugLog("DirectXFPS_debug.log");

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR arguments, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool windowed = std::string(arguments).find("--windowed") != std::string::npos;
    const bool benchmark = std::string(arguments).find("--benchmark-vegetation") != std::string::npos;
    const bool selfTest = std::string(arguments).find("--self-test") != std::string::npos;
    try {
        g_debugLog << "Starting app..." << std::endl << std::flush;
        OutputDebugStringA("Creating window...\n");
        Window window(1280, 720, "Silent Breach - Jungle Lab", !selfTest && !benchmark,
                      !selfTest && !windowed);
        g_debugLog << "Window created " << window.getWidth() << "x" << window.getHeight() << std::endl;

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
        if (benchmark) return game.benchmarkVegetation() ? 0 : 2;
        if (selfTest) return game.runEncounterChecks(window) ? 0 : 2;

        g_debugLog << "Registering window..." << std::endl << std::flush;
        input.registerWindow(window.getHandle());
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
                window.setGameplayCapture(game.capturesMouse());
                if (window.getWidth() == 0 || window.getHeight() == 0) {
                    input.resetMouseDelta();
                    WaitMessage();
                    lastTime = std::chrono::high_resolution_clock::now();
                    continue;
                }
                renderer.resize(window.getWidth(), window.getHeight());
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
        if (!selfTest && !benchmark) MessageBoxA(nullptr, e.what(), "DirectXFPS Error", MB_OK | MB_ICONERROR);
        return 1;
    } catch (...) {
        g_debugLog << "UNKNOWN EXCEPTION CAUGHT" << std::endl << std::flush;
        OutputDebugStringA("Unknown exception caught\n");
        if (!selfTest && !benchmark) MessageBoxA(nullptr, "Unknown error occurred", "DirectXFPS Error", MB_OK | MB_ICONERROR);
        return 1;
    }
}
