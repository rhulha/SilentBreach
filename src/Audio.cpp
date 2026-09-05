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
        format.wFormatTag=WAVE_FORMAT_PCM; format.nChannels=1; format.nSamplesPerSec=22050;
        format.wBitsPerSample=16; format.nBlockAlign=2; format.nAvgBytesPerSec=44100;
        for (auto& voice : cueVoices) xaudio->CreateSourceVoice(&voice,&format);
        uint32_t random=87123;
        for (int cue=0;cue<static_cast<int>(Cue::Count);++cue) {
            float duration=cue==3 ? 0.7f : (cue==4 ? 0.3f : 0.18f);
            auto& samples=cueSamples[cue]; samples.resize(static_cast<size_t>(duration*22050));
            float filtered=0;
            for (size_t i=0;i<samples.size();++i) {
                float t=static_cast<float>(i)/22050.0f;
                random=random*1664525u+1013904223u;
                float noise=static_cast<float>((random>>8)&65535)/32768.0f-1.0f;
                filtered=filtered*0.82f+noise*0.18f;
                float value=0;
                if (cue==0) value=(filtered*0.55f+std::sin(t*360.0f)*0.10f)*std::exp(-t*32.0f);
                if (cue==1) value=(noise*0.65f+std::sin(t*550.0f)*0.3f)*std::exp(-t*40.0f);
                if (cue==2) value=(filtered*0.7f+std::sin(t*240.0f)*0.25f)*std::exp(-t*24.0f);
                if (cue==3) value=std::sin(t*(t<0.3f ? 3600.0f : 4700.0f))*0.12f*std::sin(t/duration*3.141593f);
                if (cue==4) value=std::sin(t*2400.0f)*0.10f*std::sin(t/duration*3.141593f);
                samples[i]=static_cast<int16_t>(value*22000.0f);
            }
        }
    }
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

void Audio::playCue(Cue cue, float volume, float pan) {
    const int index=static_cast<int>(cue);
    if (!masterVoice || index<0 || index>=static_cast<int>(Cue::Count)) return;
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
    const auto& samples=cueSamples[index];
    XAUDIO2_BUFFER buffer{};
    buffer.AudioBytes=static_cast<UINT32>(samples.size()*sizeof(int16_t));
    buffer.pAudioData=reinterpret_cast<const BYTE*>(samples.data());
    buffer.Flags=XAUDIO2_END_OF_STREAM;
    voice->SubmitSourceBuffer(&buffer); voice->Start();
}
