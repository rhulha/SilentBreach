#pragma once
#include <string>

class ScreenCapture {
public:
    ScreenCapture(const std::string& outputDir = "screenshots");

    void update(float dt);
    void requestCapture(const std::string& filename = "") { requestedFilename = filename; capturePending = true; ++captureCount; }
    bool takePendingCapture(std::string& filename);

private:
    std::string buildFilename() const;

    std::string outputDir;
    std::string requestedFilename;
    float timeSinceLastCapture = 0.0f;
    const float captureInterval = 2.0f;
    int captureCount = 0;
    bool capturePending = false;
};
