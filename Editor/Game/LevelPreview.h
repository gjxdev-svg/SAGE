#pragma once

// Builds a text map into real scene objects, so the level is visible and editable in the Scene view without pressing Play.
// Everything is created under one parent called "Level Preview". When the game starts it replaces that object with the live
// level (see Game.Restart in the sample), so nothing is doubled.

#include "Game/PlaceholderArt.h"
#include "Scene/Components.h"
#include "Scene/Components2D.h"
#include "Scene/Scene.h"

#include <algorithm>
#include <sstream>
#include <string>
#include <vector>

namespace Sage {

    inline constexpr const char* kLevelPreviewName = "Level Preview";

    // Returns the parent object, or an invalid entity when the map has no rows.
    inline flecs::entity BuildLevelPreview(Scene& scene, const std::string& text, const Guid& atlas) {
        std::vector<std::string> rows;
        {
            std::istringstream in(text);
            std::string line;
            while (std::getline(in, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty() && line[0] != ';') rows.push_back(line);
            }
        }
        if (rows.empty()) return flecs::entity{};

        const int height = static_cast<int>(rows.size());
        auto at = [&](int col, int row) -> char {
            if (row < 0 || row >= height || col < 0 || col >= static_cast<int>(rows[row].size())) return '.';
            return rows[row][col];
        };
        auto solid = [](char c) { return c == '#' || c == 'b'; };

        flecs::entity root = scene.CreateEntity(kLevelPreviewName);
        root.set<Transform>(Transform{ Vec3(0, 0, 0), Quat(1, 0, 0, 0), Vec3(1, 1, 1) });

        auto make = [&](const char* name, float x, float y, float w, float h, int cell, int layer) {
            flecs::entity e = scene.CreateEntity(name, root);
            e.set<Transform>(Transform{ Vec3(x, y, 0.0f), Quat(1, 0, 0, 0), Vec3(1, 1, 1) });
            e.set<Sprite>(Sprite{ atlas, Vec2(w, h), PlaceholderArt::CellUV(cell), Vec4(1, 1, 1, 1), layer, false });
            return e;
        };

        for (int row = 0; row < height; ++row) {
            for (int col = 0; col < static_cast<int>(rows[row].size()); ++col) {
                const float x = col + 0.5f, y = height - 1 - row + 0.5f;
                switch (rows[row][col]) {
                    case '#': make("Tile", x, y, 1, 1, solid(at(col, row - 1)) ? PlaceholderArt::Dirt : PlaceholderArt::Grass, 0); break;
                    case 'b': make("Tile", x, y, 1, 1, PlaceholderArt::Brick, 0); break;
                    case 'P': make("Player Start", x, y, 0.9f, 0.9f, PlaceholderArt::Player, 5); break;
                    case 'o': make("Coin", x, y, 0.8f, 0.8f, PlaceholderArt::Coin, 2); break;
                    case '^': case 'v': make("Spike", x, y, 1, 1, PlaceholderArt::Spike, 1); break;
                    case 'c': make("Crate", x, y, 1, 1, PlaceholderArt::Crate, 3); break;
                    case 'e': make("Slime", x, y, 0.9f, 0.9f, PlaceholderArt::Player, 4); break;
                    case 'u': make("Lift", x, y, 2.5f, 0.4f, PlaceholderArt::Brick, 1); break;
                    case 'F': make("Goal", x, y, 1, 1, PlaceholderArt::Flag, 1); break;
                    default: break;
                }
            }
        }
        scene.UpdateTransforms();
        return root;
    }

} // namespace Sage
