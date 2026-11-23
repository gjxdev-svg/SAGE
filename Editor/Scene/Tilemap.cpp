#include "Scene/Tilemap.h"

#include <algorithm>
#include <utility>

namespace Sage {

void MergeSolidTiles(const TilemapData& map, float tileSize, std::vector<Rect2D>& out) {
    struct Open { int x0, x1, firstRow; };   // x1 exclusive
    std::vector<Open> open;

    auto emit = [&](const Open& o, int endRow) {   // rows [firstRow, endRow)
        const float width  = static_cast<float>(o.x1 - o.x0) * tileSize;
        const float height = static_cast<float>(endRow - o.firstRow) * tileSize;
        const float left   = static_cast<float>(o.x0) * tileSize;
        const float top    = static_cast<float>(map.height - o.firstRow) * tileSize;
        out.push_back({ Vec2(left + width * 0.5f, top - height * 0.5f), Vec2(width * 0.5f, height * 0.5f) });
    };

    for (int y = 0; y <= map.height; ++y) {
        std::vector<std::pair<int, int>> runs;
        if (y < map.height) {
            for (int x = 0; x < map.width;) {
                if (map.At(x, y) == 0) { ++x; continue; }
                const int start = x;
                while (x < map.width && map.At(x, y) != 0) ++x;
                runs.emplace_back(start, x);
            }
        }

        std::vector<Open> next;
        std::vector<bool> used(runs.size(), false);
        for (const Open& o : open) {
            bool continued = false;
            for (size_t i = 0; i < runs.size(); ++i) {
                if (!used[i] && runs[i].first == o.x0 && runs[i].second == o.x1) {
                    used[i] = true;
                    next.push_back(o);
                    continued = true;
                    break;
                }
            }
            if (!continued) emit(o, y);
        }
        for (size_t i = 0; i < runs.size(); ++i)
            if (!used[i]) next.push_back({ runs[i].first, runs[i].second, y });
        open = std::move(next);
    }
}

bool ParseLevel(std::string_view text, Level& out, std::string* error) {
    auto fail = [&](const std::string& message) {
        if (error) *error = message;
        return false;
    };

    std::vector<std::string> rows;
    std::vector<int> lineNumbers;
    size_t pos = 0;
    int lineNo = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        std::string_view line = text.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
        pos = (nl == std::string_view::npos) ? text.size() + 1 : nl + 1;
        ++lineNo;

        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const size_t first = line.find_first_not_of(" \t");
        if (first == std::string_view::npos || line[first] == ';') continue;   // blank or comment
        rows.emplace_back(line);
        lineNumbers.push_back(lineNo);
    }
    if (rows.empty()) return fail("the level has no rows");

    size_t width = 0;
    for (const std::string& r : rows) width = std::max(width, r.size());
    for (std::string& r : rows) r.resize(width, '.');

    Level level;
    level.tilemap.width  = static_cast<int>(width);
    level.tilemap.height = static_cast<int>(rows.size());
    level.tilemap.tiles.assign(width * rows.size(), 0);

    for (size_t y = 0; y < rows.size(); ++y) {
        for (size_t x = 0; x < width; ++x) {
            const char c = rows[y][x];
            uint16_t& tile = level.tilemap.tiles[y * width + x];
            switch (c) {
                case '.': break;
                case '#': {
                    const char above = (y > 0) ? rows[y - 1][x] : '.';
                    tile = (above == '#' || above == 'b') ? kTileDirt : kTileGrass;
                    break;
                }
                case 'b': tile = kTileBrick; break;
                case 'P': case 'o': case '^': case 'c': case 'F':
                    level.spawns.push_back({ c, static_cast<int>(x), static_cast<int>(y) });
                    break;
                default:
                    return fail(std::string("unknown symbol '") + c + "' on line " + std::to_string(lineNumbers[y]));
            }
        }
    }

    bool hasPlayer = false;
    for (const LevelSpawn& s : level.spawns) hasPlayer |= (s.symbol == 'P');
    if (!hasPlayer) return fail("the level needs a player start 'P'");

    out = std::move(level);
    return true;
}

} // namespace Sage