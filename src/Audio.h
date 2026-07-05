#pragma once
#include <xaudio2.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <cstdint>

// Loads a PCM WAV once and plays it through a small pool of XAudio2 source
// voices so rapid shots can overlap instead of cutting each other off.
class Audio {
public:
    Audio();
    ~Audio();

    bool loadWav(const std::string& relativePath);
    void play();

private:
    Microsoft::WRL::ComPtr<IXAudio2> xaudio;
    IXAudio2MasteringVoice* masterVoice = nullptr;
    std::vector<uint8_t> audioBytes;
    std::vector<uint8_t> formatBytes;

    static const int kPool = 8;
    IXAudio2SourceVoice* voices[kPool] = {};
    int nextVoice = 0;
    bool ready = false;
};
