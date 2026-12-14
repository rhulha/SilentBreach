#include "Audio.h"
#include <windows.h>
#include <fstream>
#include <cstring>
#include <cmath>
#include <algorithm>

#pragma comment(lib, "xaudio2.lib")

static void AudioLog(const std::string& msg) {
    std::ofstream log("DirectXFPS_audio.log", std::ios::app);
    log << msg << std::endl;
}

static uint32_t readU32(const uint8_t* p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24);
}

Audio::Audio() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(XAudio2Create(&xaudio, 0, XAUDIO2_DEFAULT_PROCESSOR))) {
        AudioLog("XAudio2Create failed");
        return;
    }
    if (FAILED(xaudio->CreateMasteringVoice(&masterVoice))) {
        AudioLog("CreateMasteringVoice failed");
    }
    if (masterVoice) {
        XAUDIO2_VOICE_DETAILS details{};
        masterVoice->GetVoiceDetails(&details);
        channels = details.InputChannels;
        WAVEFORMATEX format{};
        format.wFormatTag=WAVE_FORMAT_PCM; format.nChannels=1; format.nSamplesPerSec=kCueSampleRate;
        format.wBitsPerSample=16; format.nBlockAlign=2; format.nAvgBytesPerSec=kCueSampleRate*2;
        for (auto& voice : cueVoices) xaudio->CreateSourceVoice(&voice,&format);
    }
}

int Audio::addCue(std::vector<int16_t> samples) {
    cueSamples.push_back(std::move(samples));
    return static_cast<int>(cueSamples.size())-1;
}

Audio::~Audio() {
    if (ambience) ambience->DestroyVoice();
    for (auto* v : cueVoices) if (v) v->DestroyVoice();
    for (auto* v : voices) {
        if (v) v->DestroyVoice();
    }
    if (masterVoice) masterVoice->DestroyVoice();
}

static bool readWav(const std::string& relativePath, std::vector<uint8_t>& formatBytes,
                    std::vector<uint8_t>& audioBytes) {

    // Resolve relative to the executable so cwd does not matter.
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string dir(exe);
    size_t slash = dir.find_last_of("\\/");
    dir = (slash == std::string::npos) ? "." : dir.substr(0, slash);
    std::string full = dir + "\\" + relativePath;

    std::ifstream file(full, std::ios::binary | std::ios::ate);
    if (!file) {
        AudioLog("Could not open WAV: " + full);
        return false;
    }
    const std::streamoff length = file.tellg();
    if (length < 12 || length > XAUDIO2_MAX_BUFFER_BYTES) return false;
    std::vector<uint8_t> bytes(static_cast<size_t>(length));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), length)) return false;
    audioBytes.clear();

    if (std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
        AudioLog("Not a RIFF/WAVE file: " + full);
        return false;
    }

    // Walk the RIFF chunks for "fmt " and "data".
    size_t pos = 12;
    while (pos + 8 <= bytes.size()) {
        const uint8_t* id = bytes.data() + pos;
        uint32_t size = readU32(bytes.data() + pos + 4);
        size_t body = pos + 8;
        if (body + size > bytes.size()) break;

        if (std::memcmp(id, "fmt ", 4) == 0) {
            size_t fmtSize = size < sizeof(WAVEFORMATEX) ? sizeof(WAVEFORMATEX) : size;
            formatBytes.assign(fmtSize, 0);
            std::memcpy(formatBytes.data(), bytes.data() + body, size);
        } else if (std::memcmp(id, "data", 4) == 0) {
            audioBytes.assign(bytes.data() + body, bytes.data() + body + size);
        }
        pos = body + size + (size & 1); // chunks are word-aligned
    }

    if (formatBytes.empty() || audioBytes.empty()) {
        AudioLog("Missing fmt/data chunk: " + full);
        return false;
    }

    return true;
}

bool Audio::loadAmbience(const std::string& path) {
    std::vector<uint8_t> format;
    if (ambience || !masterVoice || !readWav(path, format, ambienceBytes)) return false;
    const auto* fmt = reinterpret_cast<const WAVEFORMATEX*>(format.data());
    if (FAILED(xaudio->CreateSourceVoice(&ambience, fmt))) return false;
    XAUDIO2_BUFFER loop{};
    loop.AudioBytes = static_cast<UINT32>(ambienceBytes.size());
    loop.pAudioData = ambienceBytes.data();
    loop.LoopCount = XAUDIO2_LOOP_INFINITE;
    ambience->SetVolume(0);
    if (FAILED(ambience->SubmitSourceBuffer(&loop)) || FAILED(ambience->Start())) {
        ambience->DestroyVoice();
        ambience = nullptr;
        return false;
    }
    AudioLog("Looping ambience: " + path + " output channels=" + std::to_string(channels));
    return true;
}

void Audio::setAmbienceVolume(float volume) {
    if (ambience) ambience->SetVolume(std::clamp(volume, 0.0f, 1.0f));
}

void Audio::setPaused(bool pause) {
    if (!masterVoice || paused == pause) return;
    if (pause) xaudio->StopEngine();
    else if (FAILED(xaudio->StartEngine())) return;
    paused = pause;
}

void Audio::resetEffects() {
    auto clear = [](IXAudio2SourceVoice* voice) {
        if (voice) {
            voice->Stop();
            voice->FlushSourceBuffers();
        }
    };
    for (auto* voice : voices) clear(voice);
    for (auto* voice : cueVoices) clear(voice);
    for (auto& emitter : emitters) emitter = {};
}

bool Audio::loadWav(const std::string& relativePath) {
    std::vector<uint8_t> formatBytes;
    if (!masterVoice || ready || !readWav(relativePath, formatBytes, audioBytes)) return false;
    const WAVEFORMATEX* fmt = reinterpret_cast<const WAVEFORMATEX*>(formatBytes.data());
    for (int i = 0; i < kPool; i++) {
        if (FAILED(xaudio->CreateSourceVoice(&voices[i], fmt))) {
            AudioLog("CreateSourceVoice failed");
            return false;
        }
    }

    ready = true;
    AudioLog("Loaded WAV: " + relativePath + " channels=" + std::to_string(fmt->nChannels) +
             " rate=" + std::to_string(fmt->nSamplesPerSec) + " bits=" + std::to_string(fmt->wBitsPerSample) +
             " dataBytes=" + std::to_string(audioBytes.size()));
    return true;
}

void Audio::play() {
    if (!ready) return;

    IXAudio2SourceVoice* voice = voices[nextVoice];
    nextVoice = (nextVoice + 1) % kPool;

    voice->Stop(0);
    voice->FlushSourceBuffers();

    XAUDIO2_BUFFER buffer = {};
    buffer.AudioBytes = static_cast<UINT32>(audioBytes.size());
    buffer.pAudioData = audioBytes.data();
    buffer.Flags = XAUDIO2_END_OF_STREAM;

    voice->SubmitSourceBuffer(&buffer);
    voice->Start(0);
}

Audio::Mix Audio::spatialMix(WorldPoint listener, WorldPoint forward, WorldPoint source, float range) {
    const float x = source.x - listener.x, y = source.y - listener.y, z = source.z - listener.z;
    const float distance = std::sqrt(x*x + y*y + z*z);
    if (distance >= range) return {};
    // Project onto camera right, ignoring pitch. Vertical or very close sounds
    // stay near the center, with a little crossfeed even at the sides.
    const float horizontal = std::hypot(forward.x, forward.z);
    const float side = (x*forward.z - z*forward.x) /
                       (std::max(horizontal, 0.001f) * std::max(distance, 1.0f));
    const float t = distance / range;
    const float gain = (1 - t*t) / (1 + 4*t*t);
    return {gain, 0.92f * side};
}

void Audio::applyMix(IXAudio2SourceVoice* voice, float volume, float pan) {
    voice->SetVolume(std::clamp(volume, 0.0f, 1.0f));
    if (channels < 2) return;
    // Equal-power stereo. Use the front pair on surround endpoints.
    pan = std::clamp(pan, -1.0f, 1.0f);
    float levels[XAUDIO2_MAX_AUDIO_CHANNELS] = {};
    levels[0] = std::sqrt(0.5f * (1 - pan));
    levels[1] = std::sqrt(0.5f * (1 + pan));
    voice->SetOutputMatrix(masterVoice, 1, channels, levels);
}

void Audio::setListener(WorldPoint position, WorldPoint forward) {
    listener = position;
    facing = forward;
    for (int i = 0; i < kCuePool; ++i) {
        auto& emitter = emitters[i];
        if (emitter.range <= 0) continue;
        XAUDIO2_VOICE_STATE state{};
        cueVoices[i]->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (!state.BuffersQueued) {
            emitter = {};
            continue;
        }
        const Mix mix = spatialMix(listener, facing, emitter.source, emitter.range);
        applyMix(cueVoices[i], emitter.volume * mix.gain, mix.pan);
    }
}

void Audio::playAt(int cue, WorldPoint source, float volume, float range, float pitch) {
    const Mix mix = spatialMix(listener, facing, source, range);
    if (mix.gain > 0) startCue(cue, volume * mix.gain, mix.pan, pitch, {source, volume, range});
}

void Audio::playCue(int cue, float volume, float pan, float pitch) {
    startCue(cue, volume, pan, pitch, {});
}

void Audio::startCue(int cue, float volume, float pan, float pitch, Emitter emitter) {
    if (!masterVoice || cue < 0 || cue >= static_cast<int>(cueSamples.size())) return;
    const int slot = nextCueVoice;
    nextCueVoice = (nextCueVoice + 1) % kCuePool;
    auto* voice = cueVoices[slot];
    if (!voice) return;
    voice->Stop();
    voice->FlushSourceBuffers();
    emitters[slot] = emitter;
    applyMix(voice, volume, pan);
    voice->SetFrequencyRatio(std::clamp(pitch, 0.5f, 2.0f));
    const auto& samples = cueSamples[cue];
    XAUDIO2_BUFFER buffer{};
    buffer.AudioBytes = static_cast<UINT32>(samples.size() * sizeof(int16_t));
    buffer.pAudioData = reinterpret_cast<const BYTE*>(samples.data());
    buffer.Flags = XAUDIO2_END_OF_STREAM;
    voice->SubmitSourceBuffer(&buffer);
    voice->Start();
}
