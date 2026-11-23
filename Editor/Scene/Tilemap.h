#pragma once

#include "Core/Math.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Sage {

struct Rect2D {
    Vec2 center;
    Vec2 halfSize;
};

// Tile grid. Row 0 is the TOP row (the way levels are written as text); world Y grows upward.
struct TilemapData {
    int width = 0;
    int height = 0;
    std::vector<uint16_t> tiles;   // 0 = empty, anything else is solid

    uint16_t At(int x, int y) const {
        return (x < 0 || y < 0 || x >= width || y >= height) ? 0 : tiles[static_cast<size_t>(y) * width + x];
    }
    Vec2 TileCenter(int x, int y, float tileSize) const {
        return Vec2((static_cast<float>(x) + 0.5f) * tileSize,
                    (static_cast<float>(height - 1 - y) + 0.5f) * tileSize);
    }
};

// Merges solid tiles into as few boxes as possible (horizontal runs, then stacked vertically),
// so a level needs tens of collision shapes instead of thousands.
void MergeSolidTiles(const TilemapData& map, float tileSize, std::vector<Rect2D>& out);

// Tile ids used by ParseLevel (cells of the placeholder atlas).
constexpr uint16_t kTileDirt = 1;
constexpr uint16_t kTileGrass = 2;
constexpr uint16_t kTileBrick = 3;

struct LevelSpawn {
    char symbol;
    int  column;
    int  row;       // 0 = top row
};

struct Level {
    TilemapData tilemap;
    std::vector<LevelSpawn> spawns;
};

// Text levels, one character per tile. Blank lines and lines starting with ';' are ignored.
//   .  empty        #  ground (grass on top, dirt below)        b  brick
//   P  player start (exactly one or more; the first is used)
//   o  coin     ^  spike     c  crate     F  goal flag
bool ParseLevel(std::string_view text, Level& out, std::string* error = nullptr);

} // namespace Sage