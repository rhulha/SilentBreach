#include "ScreenCapture.h"
#include <windows.h>
#include <chrono>
#include <iomanip>
#include <sstream>

ScreenCapture::ScreenCapture(const std::string& dir) : outputDir(dir) {
    CreateDirectoryA(outputDir.c_str(), nullptr);
}

void ScreenCapture::update(float dt) {
    timeSinceLastCapture += dt;

    if (timeSinceLastCapture >= captureInterval) {
        timeSinceLastCapture -= captureInterval;
        captureCount++;
        capturePending = true;
    }
}

bool ScreenCapture::takePendingCapture(std::string& filename) {
    if (!capturePending) {
        return false;
    }

    capturePending = false;
    filename = requestedFilename.empty() ? buildFilename() : requestedFilename;
    requestedFilename.clear();
    return true;
}

std::string ScreenCapture::buildFilename() const {
    auto now = std::chrono::system_clock::now();
    auto time = std::chrono::system_clock::to_time_t(now);
    std::tm timeInfo;
    localtime_s(&timeInfo, &time);

    std::ostringstream stream;
    stream << outputDir << "\\screenshot_"
           << std::put_time(&timeInfo, "%Y%m%d_%H%M%S") << "_"
           << captureCount << ".bmp";
    return stream.str();
}
