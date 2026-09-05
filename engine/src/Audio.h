#pragma once
#include <xaudio2.h>
#include <wrl/client.h>
#include <vector>
#include <string>
#include <cstdint>

// Loads a PCM WAV once and plays it through a small pool of XAudio2 source
// voices so rapid shots can overlap instead of cutting each other off.
// Short in-memory cues (mono 16-bit at kCueSampleRate) share a second pool.
class Audio {
public:
    static constexpr int kCueSampleRate = 22050;

    Audio();
    ~Audio();

    bool loadWav(const std::string& relativePath);
    void play();
    int addCue(std::vector<int16_t> samples);
    void playCue(int cue, float volume = 1.0f, float pan = 0.0f);

private:
    Microsoft::WRL::ComPtr<IXAudio2> xaudio;
    IXAudio2MasteringVoice* masterVoice = nullptr;
    std::vector<uint8_t> audioBytes;
    std::vector<uint8_t> formatBytes;

    static const int kPool = 8;
    IXAudio2SourceVoice* voices[kPool] = {};
    int nextVoice = 0;
    bool ready = false;
    std::vector<std::vector<int16_t>> cueSamples;
    IXAudio2SourceVoice* cueVoices[kPool] = {};
    int nextCueVoice = 0;
};
