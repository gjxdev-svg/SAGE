#pragma once

#include "Core/Math.h"

#include <cmath>
#include <cstdint>
#include <vector>

// Pixel art drawn in code, so the game runs without any image files. Drop real art into Assets/ later:
// PNGs load through the asset system (texture assets) and Sprite components refer to them by GUID.
namespace PlaceholderArt {

constexpr int kCell = 16;
constexpr int kColumns = 8;
constexpr int kRows = 4;
constexpr int kAtlasWidth = kCell * kColumns;
constexpr int kAtlasHeight = kCell * kRows;

enum Cell { Empty = 0, Dirt = 1, Grass = 2, Brick = 3, Spike = 4, Coin = 5, Player = 6, Flag = 7, Crate = 8 };

// UV rectangle of a cell, inset by half a texel so neighbouring cells never bleed in.
inline Sage::Vec4 CellUV(int id) {
    const int col = id % kColumns, row = id / kColumns;
    const float iu = 0.5f / kAtlasWidth, iv = 0.5f / kAtlasHeight;
    return Sage::Vec4(static_cast<float>(col) / kColumns + iu, static_cast<float>(row) / kRows + iv,
                      static_cast<float>(col + 1) / kColumns - iu, static_cast<float>(row + 1) / kRows - iv);
}

inline std::vector<uint8_t> BuildAtlas() {
    std::vector<uint8_t> px(static_cast<size_t>(kAtlasWidth) * kAtlasHeight * 4, 0);

    auto put = [&](int cell, int x, int y, int r, int g, int b, int a = 255) {
        if (x < 0 || y < 0 || x >= kCell || y >= kCell) return;
        const int ax = (cell % kColumns) * kCell + x;
        const int ay = (cell / kColumns) * kCell + y;
        uint8_t* p = &px[(static_cast<size_t>(ay) * kAtlasWidth + ax) * 4];
        p[0] = static_cast<uint8_t>(r < 0 ? 0 : (r > 255 ? 255 : r));
        p[1] = static_cast<uint8_t>(g < 0 ? 0 : (g > 255 ? 255 : g));
        p[2] = static_cast<uint8_t>(b < 0 ? 0 : (b > 255 ? 255 : b));
        p[3] = static_cast<uint8_t>(a);
    };
    auto hash = [](int x, int y, int seed) {
        uint32_t h = static_cast<uint32_t>(x * 374761393 + y * 668265263 + seed * 2147483647);
        h = (h ^ (h >> 13)) * 1274126177u;
        return static_cast<float>((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
    };
    auto fillRect = [&](int cell, int x0, int y0, int x1, int y1, int r, int g, int b) {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) put(cell, x, y, r, g, b);
    };
    auto dirt = [&](int cell, int y0) {
        for (int y = y0; y < kCell; ++y)
            for (int x = 0; x < kCell; ++x) {
                const float n = hash(x, y, 1);
                const int d = static_cast<int>((n - 0.5f) * 28.0f);
                if (n > 0.93f) put(cell, x, y, 150, 120, 90);
                else           put(cell, x, y, 116 + d, 78 + d, 48 + d);
            }
    };

    dirt(Dirt, 0);

    dirt(Grass, 4);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < kCell; ++x) {
            const float n = hash(x, y, 2);
            const bool ragged = (y == 3 && n < 0.5f);
            const int d = static_cast<int>((n - 0.5f) * 30.0f);
            if (ragged) put(Grass, x, y, 116, 78, 48);
            else        put(Grass, x, y, 74 + d, 164 + d, 64 + d);
        }

    for (int y = 0; y < kCell; ++y)
        for (int x = 0; x < kCell; ++x) {
            const int rowIndex = y / 4;
            const bool mortar = (y % 4 == 3) || (((rowIndex % 2) == 0) ? (x % 8 == 7) : (x % 8 == 3));
            const int d = static_cast<int>((hash(x, y, 3) - 0.5f) * 20.0f);
            if (mortar) put(Brick, x, y, 205, 195, 185);
            else        put(Brick, x, y, 176 + d, 72 + d, 58 + d);
        }

    for (int y = 6; y < kCell; ++y) {
        const float t = static_cast<float>(y - 6) / 9.0f;
        const float half = 0.5f + t * 2.2f;
        for (int tooth = 0; tooth < 3; ++tooth) {
            const float cx = 2.6f + static_cast<float>(tooth) * 5.4f;
            for (int x = static_cast<int>(std::floor(cx - half)); x <= static_cast<int>(std::ceil(cx + half)); ++x) {
                const float dx = std::fabs(static_cast<float>(x) + 0.5f - cx);
                if (dx > half) continue;
                const bool edge = dx > half - 0.9f;
                put(Spike, x, y, edge ? 120 : 190, edge ? 125 : 195, edge ? 140 : 210);
            }
        }
    }

    for (int y = 0; y < kCell; ++y)
        for (int x = 0; x < kCell; ++x) {
            const float dx = static_cast<float>(x) - 7.5f, dy = static_cast<float>(y) - 7.5f;
            const float d = std::sqrt(dx * dx + dy * dy);
            if (d > 6.2f) continue;
            if (d > 5.0f)                   put(Coin, x, y, 205, 150, 20);
            else if (d < 3.2f && x < 8 && y < 8) put(Coin, x, y, 255, 236, 130);
            else if ((x == 7 || x == 8) && y >= 5 && y <= 10) put(Coin, x, y, 220, 170, 30);
            else                            put(Coin, x, y, 250, 206, 40);
        }

    fillRect(Player, 4, 12, 6, 15, 40, 50, 110);        // legs
    fillRect(Player, 9, 12, 11, 15, 40, 50, 110);
    fillRect(Player, 3, 7, 12, 11, 60, 110, 220);       // torso
    fillRect(Player, 2, 8, 2, 10, 240, 200, 160);       // arms
    fillRect(Player, 13, 8, 13, 10, 240, 200, 160);
    fillRect(Player, 4, 1, 11, 6, 240, 200, 160);       // head
    fillRect(Player, 4, 1, 11, 2, 90, 55, 30);          // hair
    put(Player, 8, 4, 30, 30, 40);                      // eyes (facing right)
    put(Player, 10, 4, 30, 30, 40);

    fillRect(Flag, 3, 1, 3, 15, 200, 200, 205);         // pole
    for (int y = 2; y <= 8; ++y) {
        const int len = 9 - 2 * std::abs(y - 5);
        fillRect(Flag, 4, y, 4 + len, y, 225, 55, 55);
    }

    fillRect(Crate, 0, 0, 15, 15, 165, 118, 62);
    for (int i = 0; i < kCell; ++i) {
        put(Crate, i, 0, 95, 65, 30);  put(Crate, i, 15, 95, 65, 30);
        put(Crate, 0, i, 95, 65, 30);  put(Crate, 15, i, 95, 65, 30);
        put(Crate, i, i, 120, 84, 40); put(Crate, i, 15 - i, 120, 84, 40);
    }

    return px;
}

} // namespace PlaceholderArt