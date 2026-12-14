#pragma once
#include "WorldCollision.h"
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
    Audio(const Audio&) = delete;
    Audio& operator=(const Audio&) = delete;

    bool loadWav(const std::string& relativePath);
    void play();
    bool loadAmbience(const std::string& path);
    void setAmbienceVolume(float volume);
    void setPaused(bool paused);
    void resetEffects();
    struct Mix { float gain, pan; };
    static Mix spatialMix(WorldPoint listener, WorldPoint forward, WorldPoint source, float range);
    void setListener(WorldPoint position, WorldPoint forward);
    void playAt(int cue, WorldPoint source, float volume, float range, float pitch = 1.0f);
    int addCue(std::vector<int16_t> samples);
    void playCue(int cue, float volume = 1.0f, float pan = 0.0f, float pitch = 1.0f);

private:
    Microsoft::WRL::ComPtr<IXAudio2> xaudio;
    IXAudio2MasteringVoice* masterVoice = nullptr;
    std::vector<uint8_t> audioBytes;
    std::vector<uint8_t> ambienceBytes;
    IXAudio2SourceVoice* ambience = nullptr;
    bool paused = false;
    UINT32 channels = 0;
    WorldPoint listener{}, facing{0, 0, 1};
    struct Emitter {
        WorldPoint source{};
        float volume = 0, range = 0;
    };
    void applyMix(IXAudio2SourceVoice* voice, float volume, float pan);
    void startCue(int cue, float volume, float pan, float pitch, Emitter emitter);

    static const int kPool = 8;
    IXAudio2SourceVoice* voices[kPool] = {};
    int nextVoice = 0;
    bool ready = false;
    std::vector<std::vector<int16_t>> cueSamples;
    static constexpr int kCuePool = 16;
    IXAudio2SourceVoice* cueVoices[kCuePool] = {};
    Emitter emitters[kCuePool] = {};
    int nextCueVoice = 0;
};
