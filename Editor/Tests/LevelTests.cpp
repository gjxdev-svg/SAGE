#include "Tests/TestFramework.h"

#include "Game/DefaultLevel.h"
#include "Scene/Camera2D.h"
#include "Scene/Tilemap.h"

#include <cmath>

using namespace Sage;

namespace {
bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) < eps; }
}

TEST(Camera2D_ScreenWorldRoundTrip) {
    Camera2D cam;
    cam.position = Vec2(3.0f, -2.0f);
    cam.orthoHeight = 8.0f;
    cam.rotation = 0.6f;
    const Vec2 viewport(1280.0f, 720.0f);

    for (const Vec2 p : { Vec2(0.0f, 0.0f), Vec2(640.0f, 360.0f), Vec2(1279.0f, 5.0f), Vec2(33.0f, 700.0f) }) {
        const Vec2 world = cam.ScreenToWorld(p, viewport);
        const Vec2 back = cam.WorldToScreen(world, viewport);
        CHECK(Near(back.x, p.x, 0.05f) && Near(back.y, p.y, 0.05f));
    }
    const Vec2 centre = cam.ScreenToWorld(Vec2(640.0f, 360.0f), viewport);
    CHECK(Near(centre.x, 3.0f) && Near(centre.y, -2.0f));   // the screen centre is the camera position
}

TEST(Camera2D_BoundsKeepAspectRatio) {
    Camera2D cam;
    cam.orthoHeight = 10.0f;
    Camera2D::Bounds b = cam.VisibleBounds(2.0f);   // 2:1 window
    CHECK(Near(b.min.x, -10.0f) && Near(b.max.x, 10.0f) && Near(b.min.y, -5.0f) && Near(b.max.y, 5.0f));

    cam.rotation = 1.5707963f;   // 90 degrees: width and height swap
    b = cam.VisibleBounds(2.0f);
    CHECK(Near(b.max.x, 5.0f, 0.01f) && Near(b.max.y, 10.0f, 0.01f));
}

TEST(Camera2D_AffineMapsViewToClipSpace) {
    Camera2D cam;
    cam.position = Vec2(10.0f, 4.0f);
    cam.orthoHeight = 6.0f;
    cam.rotation = 0.4f;
    const float aspect = 16.0f / 9.0f;
    float r0[4], r1[4];
    cam.GetAffine(aspect, r0, r1);

    auto apply = [&](Vec2 p) { return Vec2(r0[0] * p.x + r0[1] * p.y + r0[2], r1[0] * p.x + r1[1] * p.y + r1[2]); };
    const Vec2 centre = apply(cam.position);
    CHECK(Near(centre.x, 0.0f) && Near(centre.y, 0.0f));

    // the world point that the screen's top-right corner shows must land on clip (1, 1)
    const Vec2 corner = cam.ScreenToWorld(Vec2(1600.0f, 0.0f), Vec2(1600.0f, 900.0f));
    const Vec2 clip = apply(corner);
    CHECK(Near(clip.x, 1.0f) && Near(clip.y, 1.0f));
}

TEST(Camera2D_FollowSmoothConverges) {
    Camera2D cam;
    for (int i = 0; i < 300; ++i) cam.FollowSmooth(Vec2(10.0f, 5.0f), 1.0f / 60.0f, 8.0f);
    CHECK(Near(cam.position.x, 10.0f, 0.01f) && Near(cam.position.y, 5.0f, 0.01f));
}

TEST(Level_ParsesTilesAndSpawns) {
    const char* text =
        "; comment\n"
        "\n"
        "..F..\n"
        ".P.o.\n"
        "##b##\n"
        "#####\n";
    Level level;
    std::string error;
    CHECK(ParseLevel(text, level, &error));
    CHECK(level.tilemap.width == 5 && level.tilemap.height == 4);
    CHECK(level.tilemap.At(0, 2) == kTileGrass);   // exposed top of the ground
    CHECK(level.tilemap.At(0, 3) == kTileDirt);    // buried
    CHECK(level.tilemap.At(2, 2) == kTileBrick);
    CHECK(level.tilemap.At(2, 3) == kTileDirt);
    CHECK(level.tilemap.At(1, 1) == 0);            // spawn cells are empty tiles
    CHECK(level.tilemap.At(-1, 0) == 0 && level.tilemap.At(99, 99) == 0);
    CHECK(level.spawns.size() == 3);

    // row 0 is the top: tile (x=1, y=1) of a 4-row map sits at world y = 2.5
    const Vec2 c = level.tilemap.TileCenter(1, 1, 1.0f);
    CHECK(Near(c.x, 1.5f) && Near(c.y, 2.5f));
}

TEST(Level_RejectsBadInput) {
    Level level;
    std::string error;
    CHECK(!ParseLevel("", level, &error));
    CHECK(!ParseLevel(";only a comment\n", level, &error));
    CHECK(!ParseLevel("..#..\n", level, &error));                      // no player
    CHECK(error.find("player") != std::string::npos);
    CHECK(!ParseLevel("P.X\n###\n", level, &error));                   // unknown symbol
    CHECK(error.find("'X'") != std::string::npos && error.find("line 1") != std::string::npos);
}

TEST(Level_RaggedRowsArePadded) {
    Level level;
    CHECK(ParseLevel("P\n.#...\n", level));
    CHECK(level.tilemap.width == 5);
    CHECK(level.tilemap.At(4, 0) == 0);
}

TEST(Tilemap_MergeBuildsFewBoxes) {
    Level level;
    CHECK(ParseLevel("P....\n#####\n#####\n#####\n", level));   // a solid 5x3 block
    std::vector<Rect2D> boxes;
    MergeSolidTiles(level.tilemap, 1.0f, boxes);
    CHECK(boxes.size() == 1);
    CHECK(Near(boxes[0].halfSize.x, 2.5f) && Near(boxes[0].halfSize.y, 1.5f));
    CHECK(Near(boxes[0].center.x, 2.5f) && Near(boxes[0].center.y, 1.5f));   // bottom edge at y = 0
}

TEST(Tilemap_MergeCoversExactlyTheSolidTiles) {
    Level level;
    std::string error;
    CHECK(ParseLevel(kDefaultLevelText, level, &error));

    int solid = 0;
    for (uint16_t t : level.tilemap.tiles) solid += (t != 0);

    for (const float tileSize : { 1.0f, 0.5f }) {
        std::vector<Rect2D> boxes;
        MergeSolidTiles(level.tilemap, tileSize, boxes);
        float area = 0.0f;
        for (const Rect2D& r : boxes) area += 4.0f * r.halfSize.x * r.halfSize.y;
        CHECK(Near(area, static_cast<float>(solid) * tileSize * tileSize, 0.01f));   // nothing missing, nothing doubled
        CHECK(static_cast<int>(boxes.size()) < solid / 4);                            // and far fewer boxes than tiles
    }
}

TEST(Level_DefaultLevelIsValid) {
    Level level;
    std::string error;
    CHECK(ParseLevel(kDefaultLevelText, level, &error));
    int players = 0, coins = 0, flags = 0, crates = 0, spikes = 0;
    for (const LevelSpawn& s : level.spawns) {
        players += (s.symbol == 'P'); coins += (s.symbol == 'o');
        flags += (s.symbol == 'F');   crates += (s.symbol == 'c'); spikes += (s.symbol == '^');
    }
    CHECK(players == 1 && flags == 1 && coins >= 5 && crates >= 1 && spikes >= 1);
    CHECK(level.tilemap.width == 40 && level.tilemap.height == 14);
}