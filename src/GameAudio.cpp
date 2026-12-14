#include "Game.h"
#include "GameInternal.h"
#include "GameTextures.h"
#include <algorithm>
#include <cmath>

float Game::soundRandom() {
    soundSeed = soundSeed * 1664525u + 1013904223u;
    return static_cast<float>(soundSeed >> 8) / 16777216.0f;
}

void Game::createSounds() {
    if (!audio.loadAmbience("sounds\\choco.wav"))
        GameLogToFile("Jungle ambience unavailable");

    // Register the mono effects in SoundCue order. Only the field recording
    // is stereo. Synthesize once at startup, then vary pitch at playback.
    constexpr float rate = Audio::kCueSampleRate;
    for (int id = 0; id < static_cast<int>(SoundCue::Count); ++id) {
        const auto cue = static_cast<SoundCue>(id);
        float duration = 0.22f;
        if (cue == SoundCue::ZoomClick) duration = 0.045f;
        if (cue == SoundCue::Siren) duration = 1.25f;
        if (cue == SoundCue::Rotor) duration = 0.5f;
        if (cue == SoundCue::Shutdown) duration = 0.7f;
        if (cue == SoundCue::Alert) duration = 0.3f;
        if (cue == SoundCue::Frog || cue == SoundCue::Bird) duration = 0.95f;
        std::vector<int16_t> samples(static_cast<size_t>(duration * rate));
        float low = 0, mid = 0, phase = 0, crunch = 0;
        for (size_t i = 0; i < samples.size(); ++i) {
            const float t = static_cast<float>(i) / rate;
            const float noise = soundRandom() * 2 - 1;
            low += (noise - low) * 0.055f;
            mid += (noise - mid) * 0.18f;
            float value = 0;
            switch (cue) {
            case SoundCue::ZoomClick:
                value = (0.32f*(noise-mid)+0.4f*sinf(t*12700))*expf(-t*185);
                break;
            case SoundCue::Sniper:
                value = (0.65f*mid + 0.48f*sinf(t*640-1100*t*t))*expf(-t*26)
                      + 0.18f*(noise-mid)*expf(-fabsf(t-0.085f)*105);
                break;
            case SoundCue::Siren:
                phase += XM_2PI*(510+140*sinf(t*5))/rate;
                value = 0.2f*sinf(phase)*sinf(XM_PI*t/duration);
                break;
            case SoundCue::Rotor:
                value = (0.25f*sinf(358*t)+0.76f*low)*(0.58f+0.42f*cosf(88*t));
                break;
            case SoundCue::MudStep:
                value = (1.45f*low+0.16f*sinf(t*(470-1000*t)))*expf(-t*23)
                      + 0.36f*mid*expf(-fabsf(t-0.125f)*42);
                break;
            case SoundCue::StoneStep:
                value = (0.43f*mid+0.33f*sinf(t*880))*expf(-t*44);
                break;
            case SoundCue::GrassStep:
            case SoundCue::GravelStep: {
                const bool gravel = cue == SoundCue::GravelStep;
                // Heel, then a softer scuff with intermittent grit.
                const float heel = std::exp(-t * 31);
                const float toe = std::exp(-std::abs(t - 0.086f) * 35);
                crunch *= 0.94f;
                if (soundRandom() < 0.009f) crunch = gravel ? 0.48f : 0.12f;
                value = (1.3f * low + 0.22f * std::sin(t * 395)) * heel +
                        (0.32f * mid + (noise - mid) * (crunch + (gravel ? 0.10f : 0.04f))) *
                        (heel + toe * 0.72f);
                break;
            }
            case SoundCue::EnemyShot:
                value = (noise * 0.7f + std::sin(t * 550) * 0.3f) * std::exp(-t * 32);
                break;
            case SoundCue::Takedown:
                value = (mid * 0.7f + std::sin(t * 240) * 0.25f) * std::exp(-t * 24);
                break;
            case SoundCue::Shutdown:
                value = std::sin(t * (t < 0.3f ? 3600 : 4700)) * 0.12f * std::sin(t * XM_PI / duration);
                break;
            case SoundCue::Alert:
                value = std::sin(t * 2500) * 0.18f * std::exp(-t * 8);
                break;
            case SoundCue::Frog:
            case SoundCue::Bird: {
                const bool bird = cue == SoundCue::Bird;
                const float period = bird ? 0.26f : 0.44f;
                const float u = std::fmod(t, period) / (bird ? 0.155f : 0.21f);
                if (u >= 1 || t >= period * (bird ? 3 : 2)) break;
                const float envelope = std::sin(u * XM_PI);
                const float hz = bird ? 2450 + 840 * envelope - 460 * t
                                      : 920 + 205 * u + 33 * std::sin(t * 180);
                phase += XM_2PI * hz / rate;
                const float trill = bird ? 1 : 0.7f + 0.3f * std::sin(t * 250);
                value = 0.27f * envelope * envelope * trill *
                        (std::sin(phase) + 0.32f * std::sin(2 * phase));
                break;
            }
            default: break;
            }
            const float fade = std::min({1.0f, t * 500, (duration - t) * 100});
            samples[i] = static_cast<int16_t>(std::clamp(value, -1.0f, 1.0f) * fade * 22000);
        }
        audio.addCue(std::move(samples));
    }
}

void Game::playAt(SoundCue cue, WorldPoint source, float volume, float range, float pitch) {
    audio.playAt(static_cast<int>(cue), source, volume, range, pitch);
}

void Game::playStep(WorldPoint feet, bool player) {
    // Match the camp's gravel rectangle in createCamp().
    float x=feet.x-levelData.offset.x, z=feet.z-levelData.offset.z;
    const bool gravel = levelData.camp && std::abs(x)<=20 && z>=26 && z<=66;
    auto trail = GameTextures::trailAt(feet.x,feet.z);
    const bool lab = gravel && x>0 && x<16 && z>45 && z<59;
    auto surface=levelData.custom ? levelData.at(feet.x,feet.z) : Level::Grass;
    const auto cue = lab ? SoundCue::StoneStep : gravel ? SoundCue::GravelStep :
        surface==Level::Stone ? SoundCue::StoneStep :
        (levelData.custom ? surface!=Level::Grass : std::max(trail.road,trail.footpath)>0.4f) ? SoundCue::MudStep : SoundCue::GrassStep;
    const float pitch = 0.90f + soundRandom() * 0.20f;
    constexpr float stepGain = 0.2f; // -14 dB for all footsteps
    if (player) audio.playCue(static_cast<int>(cue), stepGain * (crouched ? 0.14f : 0.45f), 0, pitch);
    else playAt(cue, feet, stepGain * 0.65f, 17, pitch);
}

void Game::updateSoundscape(float dt) {
    XMFLOAT3 p, f;
    XMStoreFloat3(&p, camera.getPosition());
    XMStoreFloat3(&f, camera.getForward());
    audio.setListener({p.x, p.y, p.z}, {f.x, f.y, f.z});

    // Ease between the open forest and the interior of the shed.
    float x=p.x-levelData.offset.x, z=p.z-levelData.offset.z;
    const bool indoors = levelData.camp && x>0 && x<16 && z>45 && z<59 &&
                         p.y < heightmap.heightAt(p.x, p.z) + 3.5f;
    const float target = indoors ? 0.14f : 0.46f;
    ambienceLevel += (target - ambienceLevel) * (1 - std::exp(-dt * 3));
    audio.setAmbienceVolume(ambienceLevel);

    callTimer -= dt;
    if (callTimer > 0) return;
    callTimer = 4 + 8 * soundRandom();
    // Reservoir sample nearby trees. Calls stay anchored as the camera turns.
    const Tree* tree = nullptr;
    int count = 0;
    for (const Tree& candidate : trees) {
        const float distance = std::hypot(candidate.x - p.x, candidate.z - p.z);
        if (distance <= 6 || distance >= 33) continue;
        ++count;
        if (soundRandom() * count < 1) tree = &candidate;
    }
    if (!tree) return;
    const bool bird = soundRandom() < 0.4f;
    const float y = heightmap.heightAt(tree->x, tree->z) + (bird ? 7.0f : 0.65f);
    playAt(bird ? SoundCue::Bird : SoundCue::Frog, {tree->x, y, tree->z},
           indoors ? 0.04f : 0.13f, 45, 0.8f + 0.35f * soundRandom());
}
