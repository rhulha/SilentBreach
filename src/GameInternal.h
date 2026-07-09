#pragma once
#include <fstream>

// Helpers shared by the Game implementation files (Game.cpp, GameScene.cpp,
// GameEnemies.cpp, GameHud.cpp).

inline void GameLogToFile(const char* msg) {
    std::ofstream log("DirectXFPS_game.log", std::ios::app);
    log << msg << std::endl;
    log.flush();
}

// Deterministic per-index random in [0,1) — placement stays identical across runs.
inline float hashRand(int i) {
    int n = i * 1103515245 + 12345;
    n = (n ^ (n >> 15)) * 668265263;
    n = n ^ (n >> 13);
    return (n & 0x7fffffff) / float(0x7fffffff);
}
