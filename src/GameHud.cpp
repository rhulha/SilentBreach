// Mission HUD, rendered with procedural bitmap text and a tiny color palette.
// Edge anchors extend the 1280x720 reference canvas to fit the client area.
#include "Game.h"
#include "TextureGen.h"
#include <algorithm>
#include <cmath>
#include <string>

namespace {
constexpr float canvasWidth = 1280.0f, canvasHeight = 720.0f;
constexpr float panelDepth = 0.004f, detailDepth = 0.003f, textDepth = 0.001f;
enum Color { Panel, Ink, White, Green, Amber, Red, Muted, ColorCount };

uint32_t rgba(int r, int g, int b) {
    return 0xFF000000u | (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16);
}

void appendQuad(std::vector<Vertex>& vertices, std::vector<uint32_t>& indices,
                float x, float y, float width, float height, float depth,
                float u0, float v0, float u1, float v1) {
    float left = x * 2.0f / canvasWidth - 1.0f;
    float right = (x + width) * 2.0f / canvasWidth - 1.0f;
    float top = 1.0f - y * 2.0f / canvasHeight;
    float bottom = 1.0f - (y + height) * 2.0f / canvasHeight;
    uint32_t base = (uint32_t)vertices.size();
    vertices.push_back({{left, top, depth}, {u0, v0}});
    vertices.push_back({{right, top, depth}, {u1, v0}});
    vertices.push_back({{right, bottom, depth}, {u1, v1}});
    vertices.push_back({{left, bottom, depth}, {u0, v1}});
    indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

void appendRect(std::vector<Vertex>& vertices, std::vector<uint32_t>& indices,
                float x, float y, float width, float height, Color color,
                float depth = panelDepth) {
    if (width <= 0.0f || height <= 0.0f) return;
    float u = ((float)color + 0.5f) / (float)ColorCount;
    appendQuad(vertices, indices, x, y, width, height, depth, u, 0.5f, u, 0.5f);
}

void appendLine(std::vector<Vertex>& vertices, std::vector<uint32_t>& indices,
                float x0, float y0, float x1, float y1, float thickness,
                Color color, float depth) {
    float dx = x1 - x0, dy = y1 - y0;
    float length = sqrtf(dx * dx + dy * dy);
    if (length < 0.01f) return;
    float px = -dy / length * thickness * 0.5f;
    float py = dx / length * thickness * 0.5f;
    float u = ((float)color + 0.5f) / (float)ColorCount;
    uint32_t base = (uint32_t)vertices.size();
    auto vertex = [&](float x, float y) {
        vertices.push_back({{x * 2.0f / canvasWidth - 1.0f,
                              1.0f - y * 2.0f / canvasHeight, depth}, {u, 0.5f}});
    };
    vertex(x0 + px, y0 + py); vertex(x1 + px, y1 + py);
    vertex(x1 - px, y1 - py); vertex(x0 - px, y0 - py);
    indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

float textWidth(const std::string& text, float scale) { return text.size() * 14.0f * scale; }

void emitText(std::vector<Vertex>& vertices, std::vector<uint32_t>& indices,
              const std::string& text, float x, float y, float scale = 1.0f,
              float depth = textDepth) {
    for (unsigned char character : text) {
        if (character >= 'a' && character <= 'z') character -= 'a' - 'A';
        if (character < TextureGen::fontFirstChar ||
            character >= TextureGen::fontFirstChar + TextureGen::fontGlyphCount)
            character = '?';
        int glyph = character - TextureGen::fontFirstChar;
        if (character != ' ') {
            float u0 = (glyph % TextureGen::fontColumns) / (float)TextureGen::fontColumns;
            float v0 = (glyph / TextureGen::fontColumns) / (float)TextureGen::fontRows;
            appendQuad(vertices, indices, x, y, 14.0f * scale, 18.0f * scale, depth,
                       u0, v0, u0 + 1.0f / TextureGen::fontColumns,
                       v0 + 1.0f / TextureGen::fontRows);
        }
        x += 14.0f * scale;
    }
}
}

void Game::createHud() {
    auto createLayer = [&](const Texture& atlas) {
        Mesh layer;
        layer.material = renderer.createMaterial({renderer.createTexture(
            atlas.data.data(), atlas.width, atlas.height, Renderer::MipMode::None)});
        layer.vertexBuffer = renderer.createDynamicBuffer(kHudMaxQuads * 4 * sizeof(Vertex));
        layer.indexBuffer = renderer.createDynamicBuffer(kHudMaxQuads * 6 * sizeof(uint32_t));
        return layer;
    };
    hudText = createLayer(TextureGen::generateFontAtlas());

    const uint32_t colors[ColorCount] = {
        rgba(17, 28, 29), rgba(5, 9, 10), rgba(238, 245, 228), rgba(147, 201, 119),
        rgba(245, 188, 82), rgba(220, 68, 56), rgba(67, 85, 82)
    };
    // Each solid quad samples the middle of a color cell; no blending or new PSO.
    Texture palette;
    palette.width = ColorCount * 4;
    palette.height = 4;
    palette.data.resize((size_t)palette.width * palette.height);
    for (int y = 0; y < palette.height; ++y)
        for (int x = 0; x < palette.width; ++x)
            palette.data[(size_t)y * palette.width + x] = colors[x / 4];
    hudPanels = createLayer(palette);
}

void Game::drawHudText(float relativeAspect) {
    const float padX = canvasWidth * 0.5f * std::max(0.0f, relativeAspect - 1);
    const float padY = canvasHeight * 0.5f * std::max(0.0f, 1/relativeAspect - 1);
    XMFLOAT2 anchor{0, 0};
    std::vector<Vertex> textVertices, panelVertices;
    std::vector<uint32_t> textIndices, panelIndices;
    textVertices.reserve(1800);
    panelVertices.reserve(320);
    auto rect = [&](float x, float y, float w, float h, Color color, float z = panelDepth) {
        appendRect(panelVertices, panelIndices, x + anchor.x, y + anchor.y, w, h, color, z);
    };
    auto text = [&](const std::string& value, float x, float y, float scale = 1.0f) {
        emitText(textVertices, textIndices, value, x + anchor.x, y + anchor.y, scale);
    };
    auto centered = [&](const std::string& value, float x, float y, float scale = 1.0f) {
        text(value, x - textWidth(value, scale) * 0.5f, y, scale);
    };
    auto progressBar = [&](float x, float y, float width, float fraction, Color color) {
        // The shared renderer uses a strict LESS depth test, so each layer
        // must be closer than its background even within this HUD draw call.
        rect(x, y, width, 5.0f, Muted, 0.0035f);
        rect(x, y, width * std::clamp(fraction, 0.0f, 1.0f), 5.0f, color, detailDepth);
    };
    const bool finished = mission != MissionState::Playing;
    const bool scope = scoped() && !paused && !finished;
    if (scope) {
        // A circular aperture in uniformly scaled HUD space. Fill to beyond
        // all four corners, leaving the objective and ammo panels readable.
        constexpr int edges=128;
        float outer=std::hypot(640+padX,360+padY)+4;
        for(int i=0;i<edges;++i) {
            float a=XM_2PI*i/edges,b=XM_2PI*(i+1)/edges;
            uint32_t first=uint32_t(panelVertices.size());
            auto vertex=[&](float angle,float r) {
                panelVertices.push_back({{cosf(angle)*r/640,sinf(angle)*r/360,0.006f},
                    {(float(Ink)+0.5f)/float(ColorCount),0.5f}});
            };
            vertex(a,326); vertex(a,outer); vertex(b,outer); vertex(b,326);
            panelIndices.insert(panelIndices.end(),{first,first+1,first+2,first,first+2,first+3});
        }
        for (float sign : {-1.f,1.f}) {
            appendLine(panelVertices,panelIndices,640+sign*7,360,640+sign*326,360,1.6f,Ink,0.005f);
            appendLine(panelVertices,panelIndices,640,360+sign*7,640,360+sign*326,1.6f,Ink,0.005f);
            for (int i=1;i<=5;++i) {
                rect(639+sign*i*38,355,2,10,Ink);
                rect(635,359+sign*i*38,10,2,Ink);
            }
        }
        rect(638,358,4,4,Red,0.0007f);
        rect(754,536,84,34,Panel);
        centered(std::to_string(int(std::round(zoom)))+"X",796,541,1.05f);
        progressBar(764,561,64,(zoom-minZoom)/(maxZoom-minZoom),Green);
    }
    const int guardCount = (int)enemies.size();

    if (paused || finished) {
        Color accent = mission == MissionState::Dead ? Red : Green;
        rect(300, 185, 680, 350, Panel);
        rect(300, 185, 680, 4, accent, detailDepth);
        std::string title = paused ? "MISSION PAUSED" :
            (mission == MissionState::Won ? "MISSION COMPLETE" : "YOU WERE KILLED");
        centered(title, 640, 216, 1.65f);
        centered("OPERATION GREEN VEIL", 640, 259, 0.9f);
        if (mission == MissionState::Won) {
            centered("LAB OFFLINE. EXTRACTION COMPLETE.", 640, 313, 0.95f);
            centered("HEADSHOTS " + std::to_string(headshots) +
                     "    SILENT KILLS " + std::to_string(silentKills), 640, 351, 0.95f);
        } else if (mission == MissionState::Dead) {
            centered("USE COVER. CROUCH. BREAK LINE OF SIGHT.", 640, 313, 0.95f);
            centered("GUARDS ELIMINATED " + std::to_string(kills) + "/" +
                     std::to_string(guardCount), 640, 351, 0.95f);
        } else {
            centered(!levelData.camp ? "FREE ROAM" : extracting ? "RETURN TO THE YELLOW EXTRACTION RING." :
                     "CLEAR THE CAMP, DISABLE THE LAB AND RETURN.", 640, 310, 0.95f);
            centered(motionEnabled ? "[F6] CAMERA MOTION ON" : "[F6] CAMERA MOTION OFF", 640, 347, 0.85f);
        }
        rect(334, 395, 612, 1, Muted, detailDepth);
        if (paused) centered("[P] RESUME", 640, 416, 1.05f);
        centered(paused ? "[ENTER] RESTART ENCOUNTER" : "[ENTER] RETRY ENCOUNTER",
                 640, paused ? 452.0f : 426.0f, 1.05f);
        centered("[ESC] EXIT", 640, 493, 0.8f);
    } else {
        // Mission checklist remains readable over foliage without covering the approach.
        anchor = {-padX, -padY};
        rect(28, 26, 426, 108, Panel);
        rect(28, 26, 3, 108, alarmRaised && !arrived ? Red : Green, detailDepth);
        if (extracting) text("RETURN TO EXTRACTION",44,37,1.05f);
        else if (alarmRaised && !arrived)
            text("ALARM  INBOUND " + std::to_string(int(ceilf(arrivalTime-alarmTime))) + "S",44,37,1.05f);
        else text(levelData.custom ? "CUSTOM LEVEL" : "OPERATION GREEN VEIL", 44, 37, 1.05f);
        rect(47, 77, 7, 7, kills >= guardCount ? Green : Muted, detailDepth);
        text("GUARDS ELIMINATED " + std::to_string(kills) + "/" +
             std::to_string(guardCount), 65, 71, 0.9f);
        rect(47, 107, 7, 7, productionDisabled ? Green : Muted, detailDepth);
        text(!levelData.camp ? "FREE ROAM" : productionDisabled ? "PRODUCTION DISABLED" : "SHUT DOWN LAB PRODUCTION",
             65, 101, 0.9f);

        XMVECTOR position = camera.getPosition(), forward = camera.getForward();
        float dx = (extracting ? levelData.spawn.x : shutdownPoint.x) - XMVectorGetX(position);
        float dz = (extracting ? levelData.spawn.z : shutdownPoint.z) - XMVectorGetZ(position);
        int distance = (int)std::round(sqrtf(dx * dx + dz * dz));
        float heading = atan2f(XMVectorGetX(forward), XMVectorGetZ(forward));
        float degrees = heading * 180.0f / XM_PI;
        if (degrees < 0) degrees += 360.0f;
        int headingDegrees = ((int)std::round(degrees)) % 360;
        const char* directions[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
        const char* cardinal = directions[(int)((degrees + 22.5f) / 45.0f) % 8];
        float bearing = atan2f(dx, dz) - heading;
        bearing = atan2f(sinf(bearing), cosf(bearing));
        std::string bearingText;
        if (fabsf(bearing) > XM_PI * 0.75f) bearingText = "LAB BEHIND ";
        else if (bearing < -0.24f) bearingText = "< LAB ";
        else if (bearing > 0.24f) bearingText = "LAB > ";
        else bearingText = "^ LAB ";
        if (extracting) bearingText.replace(bearingText.find("LAB"),3,"EXIT");
        anchor = {0, -padY};
        rect(489, 26, 302, 68, Panel);
        centered(std::string(cardinal) + "  " + std::to_string(headingDegrees), 640, 36, 0.85f);
        centered(levelData.camp ? bearingText + std::to_string(distance) + "M" : "FREE ROAM", 640, 66, 0.9f);

        bool searching = false, combat = false;
        for (const Enemy& enemy : enemies) {
            if (enemy.health <= 0) continue;
            searching |= enemy.state == GuardState::Investigate || enemy.state == GuardState::Search;
            combat |= enemy.state == GuardState::Combat;
        }
        Color detectionColor = detection > 0.75f || combat ? Red :
            (detection > 0.01f || searching ? Amber : Green);
        std::string awareness = detection >= 0.99f ? "DETECTED" :
            combat ? "BREAK LINE OF SIGHT" : detection > 0.01f ? "BECOMING VISIBLE" :
            searching ? "GUARDS INVESTIGATING" : "UNSEEN";
        anchor = {padX, -padY};
        rect(936, 26, 316, 108, Panel);
        rect(1249, 26, 3, 108, detectionColor, detailDepth);
        text(awareness, 952, 37, 0.9f);
        progressBar(954, 73, 280, detection, detectionColor);
        text(crouched ? "CROUCHED / QUIET" : "STANDING", 952, 100, 0.85f);

        anchor = {-padX, padY};
        rect(28, 628, 246, 66, Panel);
        text("HEALTH", 43, 639, 0.85f);
        text(std::to_string(health), 165, 634, 1.35f);
        progressBar(46, 678, 208, health / 100.0f, health <= 30 ? Red : Green);

        anchor = {padX, padY};
        rect(988, 616, 264, 78, Panel);
        text(reloadTime > 0.0f ? "RELOADING" : rifleSelected ? "SILENCED SNIPER" : "SUPPRESSED PISTOL", 1002, 626, 0.85f);
        text(std::to_string(equipped.loaded) + " / " + std::to_string(equipped.reserve), 1003, 649, 1.55f);
        if (reloadTime > 0.0f)
            progressBar(1007, 684, 225, 1.0f - reloadTime / equipped.reloadSeconds, Amber);
        else if (equipped.loaded == 0)
            centered(equipped.reserve > 0 ? "[R] RELOAD" : stowed.loaded+stowed.reserve>0 ? "SWITCH SLOT" : "NO AMMO", 1120, 592, 0.8f);

        anchor = {0, padY};
        if (!scope) {
            centered("WASD MOVE   CTRL CROUCH   RMB AIM   LMB FIRE", 630, 644, 0.73f);
            centered("R RELOAD   F TAKEDOWN   E INTERACT   SPACE JUMP", 630, 666, 0.73f);
            centered("1 PISTOL   2 SNIPER   P PAUSE   ESC EXIT", 630, 698, 0.63f);
        }

        anchor = {0, 0};
        // Aim marks contract when aiming; hit feedback sits outside their arms.
        float gap = aiming ? 3.0f : 6.0f;
        float length = aiming ? 3.0f : 6.0f;
        gap += recoilTime * 25.0f;
        for (int pass = 0; !scope && pass < 2; ++pass) {
            float thickness = pass == 0 ? 4.0f : 2.0f;
            Color color = pass == 0 ? Ink : White;
            float depth = pass == 0 ? 0.0009f : 0.0008f;
            float extra = pass == 0 ? 1.0f : 0.0f;
            rect(640 - thickness / 2, 360 - gap - length - extra,
                 thickness, length + extra * 2, color, depth);
            rect(640 - thickness / 2, 360 + gap - extra,
                 thickness, length + extra * 2, color, depth);
            rect(640 - gap - length - extra, 360 - thickness / 2,
                 length + extra * 2, thickness, color, depth);
            rect(640 + gap - extra, 360 - thickness / 2,
                 length + extra * 2, thickness, color, depth);
        }
        if (hitMarker > 0.0f) {
            for (int sx : {-1, 1}) for (int sy : {-1, 1}) {
                appendLine(panelVertices, panelIndices, 640.0f + sx * 12, 360.0f + sy * 12,
                           640.0f + sx * 19, 360.0f + sy * 19, 5, Ink, 0.0007f);
                appendLine(panelVertices, panelIndices, 640.0f + sx * 12, 360.0f + sy * 12,
                           640.0f + sx * 19, 360.0f + sy * 19, 2, White, 0.0006f);
            }
        }
        if (damageFlash > 0.0f) {
            float width = 5.0f + 12.0f * std::clamp(damageFlash, 0.0f, 1.0f);
            const float w = canvasWidth + 2*padX, h = canvasHeight + 2*padY;
            rect(-padX, -padY, w, width, Red, 0.0005f);
            rect(-padX, h-padY-width, w, width, Red, 0.0005f);
            rect(-padX, width-padY, width, h-2*width, Red, 0.0005f);
            rect(w-padX-width, width-padY, width, h-2*width, Red, 0.0005f);
        }

        std::string interaction;
        if (takedownTime > 0.0f) interaction = "SILENT TAKEDOWN";
        else if (takedownTarget >= 0) interaction = "[F] SILENT TAKEDOWN";
        else if (canShutdown && !productionDisabled)
            interaction = shutdownProgress > 0.0f ? "DISABLING PRODUCTION..." : "HOLD [E] SHUT DOWN PRODUCTION";
        if (!interaction.empty()) {
            float width = textWidth(interaction, 1.0f) + 36;
            rect(640 - width / 2, 490, width, 59, Panel);
            centered(interaction, 640, 502);
            if (canShutdown && !productionDisabled && takedownTarget < 0 && takedownTime <= 0.0f)
                progressBar(640 - width / 2 + 20, 536, width - 40, shutdownProgress / 3.0f, Green);
        }
        if (notificationTime > 0.0f && !notification.empty()) {
            // Runtime messages wrap at word boundaries, with a hard upper bound
            // so a long notification cannot overflow either the canvas or buffers.
            std::string remaining = notification.substr(0, 112);
            float y = 567;
            for (int line = 0; line < 2 && !remaining.empty(); ++line) {
                size_t count = std::min<size_t>(56, remaining.size());
                if (count < remaining.size()) {
                    size_t space = remaining.rfind(' ', count);
                    if (space != std::string::npos && space > 0) count = space;
                }
                centered(remaining.substr(0, count), 640, y, 0.83f);
                remaining.erase(0, count);
                while (!remaining.empty() && remaining.front() == ' ') remaining.erase(0, 1);
                y += 21;
            }
        }
    }

    if (showPerformance) {
        anchor = {-padX, -padY};
        rect(28, 146, 264, 136, Panel);
        rect(28, 146, 3, 136, Green, detailDepth);
        text("FPS " + (fps ? std::to_string(fps) : std::string("--")), 44, 156);
        text("PLANTS " + std::to_string(plantStats.visible) + "  LOD " +
             std::to_string(plantStats.distant), 44, 184, 0.77f);
        text("DRAWS " + std::to_string(plantStats.draws) + "  TRIS " +
             std::to_string(plantStats.triangles/1000) + "K", 44, 208, 0.77f);
        text("GRASS " + std::to_string(grassTransforms.size()), 44, 232, 0.77f);
        text(std::to_string(renderer.getWidth()) + "X" + std::to_string(renderer.getHeight()) +
             (vsync ? "  VSYNC ON" : "  VSYNC OFF"), 44, 256, 0.77f);
    }

    auto draw = [&](Mesh& mesh, const std::vector<Vertex>& vertices,
                    const std::vector<uint32_t>& indices) {
        if (indices.empty()) return;
        // A notification can never turn into an unchecked GPU-buffer write.
        if (vertices.size() > kHudMaxQuads * 4 || indices.size() > kHudMaxQuads * 6) return;
        renderer.updateDynamicBuffer(mesh.vertexBuffer.Get(), vertices.data(), vertices.size() * sizeof(Vertex));
        renderer.updateDynamicBuffer(mesh.indexBuffer.Get(), indices.data(), indices.size() * sizeof(uint32_t));
        mesh.vertexCount = (uint32_t)vertices.size();
        mesh.indexCount = (uint32_t)indices.size();
        renderer.drawIndexedHud(mesh);
    };
    draw(hudPanels, panelVertices, panelIndices);
    draw(hudText, textVertices, textIndices);
}
