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
    for (auto* v : cueVoices) if (v) v->DestroyVoice();
    for (auto* v : voices) {
        if (v) v->DestroyVoice();
    }
    if (masterVoice) masterVoice->DestroyVoice();
}

bool Audio::loadWav(const std::string& relativePath) {
    if (!xaudio || !masterVoice) return false;

    // Resolve relative to the executable so cwd does not matter.
    char exe[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string dir(exe);
    size_t slash = dir.find_last_of("\\/");
    dir = (slash == std::string::npos) ? "." : dir.substr(0, slash);
    std::string full = dir + "\\" + relativePath;

    std::ifstream file(full, std::ios::binary);
    if (!file) {
        AudioLog("Could not open WAV: " + full);
        return false;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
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

    const WAVEFORMATEX* fmt = reinterpret_cast<const WAVEFORMATEX*>(formatBytes.data());
    for (int i = 0; i < kPool; i++) {
        if (FAILED(xaudio->CreateSourceVoice(&voices[i], fmt))) {
            AudioLog("CreateSourceVoice failed");
            return false;
        }
    }

    ready = true;
    AudioLog("Loaded WAV: " + full + " channels=" + std::to_string(fmt->nChannels) +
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

void Audio::playCue(int cue, float volume, float pan) {
    if (!masterVoice || cue<0 || cue>=static_cast<int>(cueSamples.size())) return;
    IXAudio2SourceVoice* voice=cueVoices[nextCueVoice];
    nextCueVoice=(nextCueVoice+1)%kPool;
    if (!voice) return;
    voice->Stop(); voice->FlushSourceBuffers();
    voice->SetVolume((std::clamp)(volume,0.0f,1.0f));
    XAUDIO2_VOICE_DETAILS details{}; masterVoice->GetVoiceDetails(&details);
    if (details.InputChannels==2) {
        pan=(std::clamp)(pan,-1.0f,1.0f);
        float levels[2]={0.7f*(1.0f-pan),0.7f*(1.0f+pan)};
        voice->SetOutputMatrix(masterVoice,1,2,levels);
    }
    const auto& samples=cueSamples[cue];
    XAUDIO2_BUFFER buffer{};
    buffer.AudioBytes=static_cast<UINT32>(samples.size()*sizeof(int16_t));
    buffer.pAudioData=reinterpret_cast<const BYTE*>(samples.data());
    buffer.Flags=XAUDIO2_END_OF_STREAM;
    voice->SubmitSourceBuffer(&buffer); voice->Start();
}
