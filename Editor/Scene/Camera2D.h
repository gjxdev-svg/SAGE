#pragma once

#include "Core/Math.h"

#include <cmath>

namespace Sage {

// 2D orthographic camera. World is Y-up. orthoHeight = how many world units are visible vertically;
// the width follows from the viewport's aspect ratio, so a window resize never stretches the picture.
struct Camera2D {
    Vec2  position{ 0.0f, 0.0f };
    float rotation = 0.0f;          // radians, counter-clockwise
    float orthoHeight = 10.0f;

    struct Bounds { Vec2 min; Vec2 max; };

    Vec2 HalfExtents(float aspect) const {
        const float h = orthoHeight * 0.5f;
        return Vec2(h * aspect, h);
    }

    // Axis-aligned box that contains everything visible (exact when rotation == 0).
    Bounds VisibleBounds(float aspect) const {
        const Vec2 he = HalfExtents(aspect);
        const float c = std::fabs(std::cos(rotation));
        const float s = std::fabs(std::sin(rotation));
        const Vec2 extent(he.x * c + he.y * s, he.x * s + he.y * c);
        return { position - extent, position + extent };
    }

    // Pixel coordinates: origin top-left, +y down (what SDL mouse positions use, in the same units as 'viewport').
    Vec2 ScreenToWorld(Vec2 pixel, Vec2 viewport) const {
        const Vec2 he = HalfExtents(viewport.x / viewport.y);
        const float lx = (pixel.x / viewport.x * 2.0f - 1.0f) * he.x;
        const float ly = (1.0f - pixel.y / viewport.y * 2.0f) * he.y;
        const float c = std::cos(rotation), s = std::sin(rotation);
        return position + Vec2(c * lx - s * ly, s * lx + c * ly);
    }

    Vec2 WorldToScreen(Vec2 world, Vec2 viewport) const {
        const Vec2 he = HalfExtents(viewport.x / viewport.y);
        const Vec2 d = world - position;
        const float c = std::cos(rotation), s = std::sin(rotation);
        const float lx = c * d.x + s * d.y;
        const float ly = -s * d.x + c * d.y;
        return Vec2((lx / he.x + 1.0f) * 0.5f * viewport.x, (1.0f - ly / he.y) * 0.5f * viewport.y);
    }

    // The camera as a 2x3 affine map from world position to clip space:
    //   clipX = row0[0]*x + row0[1]*y + row0[2]      clipY = row1[0]*x + row1[1]*y + row1[2]
    // (plain floats, so the shader needs no matrix layout conventions).
    void GetAffine(float aspect, float row0[4], float row1[4]) const {
        const Vec2 he = HalfExtents(aspect);
        const float c = std::cos(rotation), s = std::sin(rotation);
        row0[0] = c / he.x;  row0[1] = s / he.x;  row0[2] = -(c * position.x + s * position.y) / he.x;  row0[3] = 0.0f;
        row1[0] = -s / he.y; row1[1] = c / he.y;  row1[2] = (s * position.x - c * position.y) / he.y;   row1[3] = 0.0f;
    }

    // Frame-rate independent smoothing toward a target (sharpness ~ 5..15).
    void FollowSmooth(Vec2 target, float dt, float sharpness) {
        const float t = 1.0f - std::exp(-sharpness * dt);
        position = position + (target - position) * t;
    }

    // HUD camera: 1 world unit = 1 pixel, (0,0) bottom-left, y up.
    static Camera2D Screen(float width, float height) {
        Camera2D c;
        c.position = Vec2(width * 0.5f, height * 0.5f);
        c.orthoHeight = height;
        return c;
    }
};

} // namespace Sage