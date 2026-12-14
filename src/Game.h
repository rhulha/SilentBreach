#pragma once
#include "Renderer.h"
#include "Level.h"
#include "Camera.h"
#include "Input.h"
#include "ScreenCapture.h"
#include "Heightmap.h"
#include "TextureGen.h"
#include "Audio.h"
#include "ModelLoader.h"
#include "WorldCollision.h"
#include "Mesh.h"
#include <directxmath.h>
#include <DirectXCollision.h>
#include <array>
#include <vector>
#include <string>

using namespace DirectX;

struct Tree {
    float x, z, radius, height;
};

enum class GuardState { Patrol, Investigate, Combat, Search };
enum class MissionState { Playing, Won, Dead };
enum class SoundCue { GrassStep, GravelStep, EnemyShot, Takedown, Shutdown, Alert, Frog, Bird, MudStep, StoneStep, Siren, Rotor, Sniper, ZoomClick, Count };

struct Enemy {
    float x, z;    // world position on the terrain
    float yaw;     // facing (radians); model forward is +Z at yaw 0
    int health = 100;
    float stepDistance = 0;
    float fallTime = 0.0f; // non-looping death clock
    std::vector<GltfLocalPose> deathSourcePose; // pose at the moment of death
    bool deathPoseUploaded = false;
    float groundOffset = 0.0f;
    bool lookout = false;
    int animIndex = -1;
    float animTime = 0.0f;
    std::vector<GltfLocalPose> transitionPose;
    float blendTime = 0, blendDuration = 0;
    bool proneDeath = false, braceTransition = false;
    float deathStart = 0;
    // Local collision anchors follow low stances even between rendered frames.
    XMFLOAT3 head{0,1.98f,0}, chest{0,1.42f,0}, hips{0,1.1f,0}, hand{};
    std::array<XMFLOAT3,4> legs{};
    float lowWeight = 0, startLowWeight = 0;
    WorldPoint worldPoint(XMFLOAT3 local, float ground) const {
        const float c = cosf(yaw), s = sinf(yaw);
        return {x + local.x*c + local.z*s, ground + local.y + groundOffset, z - local.x*s + local.z*c};
    }
    WorldPoint eyePosition(float ground) const {
        auto eye = worldPoint(head, ground);
        eye.y -= 0.13f - 0.09f*lowWeight;
        return eye;
    }
    GuardState state = GuardState::Patrol;
    float suspicion = 0.0f, stateTime = 0.0f, attackCooldown = 0.0f;
    float lostSightTime = 0.0f, repathTime = 0.0f, patrolWait = 0.0f;
    WorldPoint lastKnown{};
    std::vector<WorldPoint> patrol, path;
    size_t waypoint = 0, pathIndex = 0;
    uint32_t seenBodies = 0;
};

class Window;

class Game {
public:
    Game(Renderer& renderer, const std::filesystem::path& path = {});
    bool previewLevel();

    void update(float dt, const Input& input);
    void render(bool allowVsync = true);
    bool benchmarkVegetation();
    bool runEncounterChecks(Window& window);
    bool capturesMouse() const { return !paused && mission == MissionState::Playing; }

private:
    void createTerrain();
    void createGrass();
    void updateGrass();
    void drawStaticWorld(bool shadowPass);
    void drawWindShadows();
    WindMotion plantWind(size_t batch, size_t part) const;
    void advanceWind(float dt);
    double windSeconds = 0;
    void drawEnemies();
    bool staticShadowsReady = false;
    void createTrees();
    void createEnemies();
    void createCamp();
    bool loadCompound(float level);
    void createFallbackCamp(float level);
    bool compoundLoaded = false;
    void resetEncounter();
    void resetEnemies();
    void updateEnemies(float dt);
    void updateEnemyDeaths(float dt);
    void advanceGuardMotion(Enemy& guard, int clip, float dt, float distance);
    void sampleGuardMotion(const Enemy& guard, std::vector<GltfLocalPose>& pose) const;
    void poseEnemy(const Enemy& enemy, std::vector<GltfMat>& globals) const;
    void emitNoise(WorldPoint position, float radius);
    void killEnemy(size_t index);
    void damagePlayer(int amount);
    void fireEquipped();
    void updateInteractions(float dt, bool interact, bool takedown);
    void updateMission();
    void createDetails();
    void drawAirborne();
    void drawHands(float reloadPhase);
    void drawArrival();
    WorldPoint aircraftPosition() const;
    void updateAlarm(float dt);
    void raiseAlarm(WorldPoint report);
    bool extracting = false, alarmRaised = false, arrived = false;
    float alarmTime = 0, sirenTimer = 0, rotorTimer = 0;
    WorldPoint alarmReport{};
    static constexpr int patrolGuards = 6, reliefGuards = 2;
    int initialGuards = patrolGuards;
    WorldPoint towerDeck{};
    float guardFloor(const Enemy& guard) const {
        return guard.lookout ? towerDeck.y : heightmap.heightAt(guard.x,guard.z);
    }
    static constexpr float arrivalTime = 14;
    Mesh helicopter, rotor, beacon, marker, airborne, glove, sleeve, reachingHand;
    float stridePhase = 0, walkAmount = 0, breath = 0, landingDip = 0, consoleReach = 0;
    bool motionEnabled = true, previousMotion = false;
    void createSky();
    void createWeapon();
    void createHud();
    void updateEnemySkinning();
    void drawHudText(float relativeAspect);
    void createSounds();
    void updateSoundscape(float dt);
    void playAt(SoundCue cue, WorldPoint source, float volume, float range, float pitch = 1);
    void playStep(WorldPoint feet, bool player);
    float ambienceLevel = 0, callTimer = 0;
    uint32_t soundSeed = 7139;
    float soundRandom();

    Renderer& renderer;
    Camera camera;
    ScreenCapture screenCapture;
    Audio audio;
    Level levelData;
    size_t campStart=0, campEnd=0;
    Heightmap heightmap;
    WorldCollision world;
    std::vector<Mesh> meshes;
    Mesh skyMesh;
    double cloudPhase = 0;

    // A single crossed-card mesh is reused for every visible clump.
    Mesh grassMesh;
    ComPtr<ID3D12Resource> grassBuffer;
    std::vector<XMFLOAT4X4> grassTransforms;
    struct GrassCell {
        float x, y, z, widthX, widthZ, height;
    };
    std::vector<GrassCell> grassCells;
    int grassHalfGrid = 0;

    std::vector<Tree> trees;
    enum Plant { Palm, Ceiba, Heliconia, Fern, PlantCount };
    struct PlantInstance {
        Plant kind;
        XMFLOAT4X4 transform;
        BoundingSphere bounds;
        bool distant = false;
    };
    // First half holds full meshes, second half shares their textures at lower detail.
    static constexpr int plantBatchCount = 2 * PlantCount;
    std::array<std::vector<Mesh>, plantBatchCount> vegetation;
    std::vector<PlantInstance> plants;
    std::array<std::vector<XMFLOAT4X4>, plantBatchCount> plantBatches;
    ComPtr<ID3D12Resource> visibleTransforms, shadowTransforms;
    std::array<uint32_t, PlantCount> shadowCounts{};
    struct VegetationStats {
        unsigned visible = 0, draws = 0, triangles = 0;
        unsigned distant = 0;
    } plantStats, shadowStats;
    bool showPerformance = false, previousPerformance = false;
    bool vsync = true, previousVsync = false;
    float fpsTime = 0;
    int fpsFrames = 0, fps = 0;

    std::vector<Mesh> enemyParts;          // shared index buffers/textures per model mesh
    std::vector<std::vector<ComPtr<ID3D12Resource>>> enemyVertexBuffers; // [enemy][part] dynamic VBs, re-skinned per enemy
    std::vector<Enemy> enemies;            // per-enemy AI state
    SkinnedModel enemyModel;               // source geometry + skeleton + animations
    int enemyWalkAnim = -1;
    int enemyIdleAnim = -1;
    int enemyDeathAnim = -1;
    int runClip = -1, sneakClip = -1, crawlClip = -1;
    int aimClip = -1, fireClip = -1, proneRestClip = -1;
    std::array<int,4> legNodes{};
    std::vector<GltfLocalPose> bracePose;
    int headNode = -1, chestNode = -1, hipNode = -1, handNode = -1;
    float enemyScale = 1.0f, enemyCx = 0.0f, enemyCz = 0.0f, enemyMinY = 0.0f;
    const float enemySpeed = 3.0f;
    const float enemyStopDistance = 2.5f;
    const int shotDamage = 34;             // 3 body shots with the pistol
    const float enemyHitRadius = 0.45f;    // body capsule radius
    float enemyFallDuration = 0.7f; // replaced by the authored Death clip duration
    const float enemyDeathBlendDuration = 0.18f;

    std::vector<Mesh> weaponParts; // imported Blender pistol, one draw per material
    bool weaponModelLoaded = false;
    const float weaponScale = 1.5f;
    const XMFLOAT3 weaponOffset{0.24f, -0.19f, 0.42f};
    const float weaponSightHeight = 0.052f;
    const float weaponMuzzleForward = 0.370f;
    const float weaponBoreHeight = 0.013f;
    Mesh flashMesh;
    Mesh hudText;
    Mesh hudPanels;
    float fireCooldown = 0.0f;
    float recoilTime = 0.0f;
    float flashTime = 0.0f;

    int health = 100;
    struct Loadout {
        int loaded, reserve, capacity;
        float interval, reloadSeconds;
    };
    static constexpr Loadout pistolStart{12,48,12,0.18f,1.1f};
    static constexpr Loadout rifleStart{5,15,5,0.95f,1.9f};
    Loadout equipped=pistolStart, stowed=rifleStart;
    Mesh rifleModel;
    bool rifleSelected=false;
    void selectRifle(bool select);
    static constexpr int minZoom=4, maxZoom=16, defaultZoom=6;
    int zoomTarget=defaultZoom, wheelRemainder=0;
    float zoom=defaultZoom;
    float updateAim(float dt, bool held, int wheelDelta=0);
    bool scoped() const { return rifleSelected && aimBlend > 0.6f; }
    float reloadTime = 0.0f;

    MissionState mission = MissionState::Playing;
    bool paused = false, crouched = false, aiming = false;
    bool productionDisabled = false, canShutdown = false;
    float detection = 0.0f, shutdownProgress = 0.0f;
    float damageFlash = 0.0f, hitMarker = 0.0f, takedownTime = 0.0f;
    float footstepTime = 0.0f, aimBlend = 0.0f;
    float currentEyeHeight = 1.7f;
    int kills = 0, headshots = 0, silentKills = 0;
    int takedownTarget = -1;
    WorldPoint shutdownPoint{8.0f, 0.0f, 51.0f};
    std::string notification;
    float notificationTime = 0.0f;
    bool previousFire = false, previousReload = false, previousJump = false;
    bool previousTakedown = false, previousPause = false, previousRestart = false;
    bool previousCapture = false;

    float verticalVelocity = 0.0f;
    bool onGround = true;

    const float eyeHeight = 1.7f;
    const float jumpSpeed = 6.0f;
    const float gravity = 18.0f;
    const float recoilDuration = 0.12f;
    const float flashDuration = 0.05f;
    static const int kHudMaxQuads = 2048;

    static const int kGrassMaxClumps = 7000; // visible instance capacity
    const float grassSpacing = 0.6f;   // jittered placement grid, ~2.8 clumps/m²
    const float grassMaxDist = 36.0f;  // nothing is generated past this
    const float grassFadeStart = 24.0f;// clumps shrink to nothing between here and grassMaxDist
};
