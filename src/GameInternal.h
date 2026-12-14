#pragma once
#include <fstream>

// Helpers shared by the Game implementation files (Game.cpp, GameScene.cpp,
// GameEnemies.cpp, GameHud.cpp).

inline void GameLogToFile(const char* msg) {
    std::ofstream log("DirectXFPS_game.log", std::ios::app);
    log << msg << std::endl;
    log.flush();
}
