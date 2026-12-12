#pragma once

// Turns one square PNG into the icon formats a packaged game needs. No dependencies: the PNG encoder writes stored
// (uncompressed) deflate blocks, which every PNG reader accepts, and the resize is an area average.
//
//   BuildIcns(rgba)  ->  the bytes of an .icns file (16 to 1024 pixels, as PNG entries), for a macOS app bundle
//   EncodePng(...)   ->  the bytes of a PNG
//   ResizeBox(...)   ->  a smaller copy of an RGBA image

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace Sage::Icon {

struct Image {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgba;   // width * height * 4, straight alpha
    bool Valid() const { return width > 0 && height > 0 && rgba.size() == size_t(width) * height * 4; }
};

// Centered square crop, then an area average down (or a bilinear-free nearest step up: icons are only ever shrunk).
inline Image ResizeBox(const Image& src, uint32_t size) {
    Image out;
    if (!src.Valid() || size == 0) return out;
    const uint32_t side = std::min(src.width, src.height);
    const uint32_t ox = (src.width - side) / 2, oy = (src.height - side) / 2;
    out.width = out.height = size;
    out.rgba.assign(size_t(size) * size * 4, 0);
    for (uint32_t y = 0; y < size; ++y) {
        const uint32_t y0 = oy + uint64_t(y) * side / size;
        const uint32_t y1 = std::max(y0 + 1, oy + uint32_t(uint64_t(y + 1) * side / size));
        for (uint32_t x = 0; x < size; ++x) {
            const uint32_t x0 = ox + uint64_t(x) * side / size;
            const uint32_t x1 = std::max(x0 + 1, ox + uint32_t(uint64_t(x + 1) * side / size));
            // average in premultiplied space so transparent pixels do not darken the edges
            uint64_t r = 0, g = 0, b = 0, a = 0, n = 0;
            for (uint32_t sy = y0; sy < y1; ++sy)
                for (uint32_t sx = x0; sx < x1; ++sx) {
                    const uint8_t* p = &src.rgba[(size_t(sy) * src.width + sx) * 4];
                    r += uint64_t(p[0]) * p[3]; g += uint64_t(p[1]) * p[3]; b += uint64_t(p[2]) * p[3]; a += p[3]; ++n;
                }
            uint8_t* q = &out.rgba[(size_t(y) * size + x) * 4];
            if (a > 0) { q[0] = uint8_t(r / a); q[1] = uint8_t(g / a); q[2] = uint8_t(b / a); }
            q[3] = uint8_t(a / n);
        }
    }
    return out;
}

namespace detail {

inline uint32_t Crc32(const uint8_t* data, size_t n, uint32_t crc = 0) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < n; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

inline void PutBE32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(uint8_t(x >> 24)); v.push_back(uint8_t(x >> 16)); v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x));
}

inline void PngChunk(std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& body) {
    PutBE32(out, uint32_t(body.size()));
    std::vector<uint8_t> td(type, type + 4);
    td.insert(td.end(), body.begin(), body.end());
    out.insert(out.end(), td.begin(), td.end());
    PutBE32(out, Crc32(td.data(), td.size()));
}

}  // namespace detail

inline std::vector<uint8_t> EncodePng(const Image& img) {
    using namespace detail;
    std::vector<uint8_t> out = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    if (!img.Valid()) return {};

    std::vector<uint8_t> ihdr;
    PutBE32(ihdr, img.width); PutBE32(ihdr, img.height);
    ihdr.insert(ihdr.end(), { 8, 6, 0, 0, 0 });   // 8 bit, RGBA, deflate, adaptive filter, no interlace
    PngChunk(out, "IHDR", ihdr);

    // scanlines with filter type 0, wrapped in stored deflate blocks (at most 65535 bytes each)
    std::vector<uint8_t> raw;
    raw.reserve(size_t(img.height) * (img.width * 4 + 1));
    for (uint32_t y = 0; y < img.height; ++y) {
        raw.push_back(0);
        raw.insert(raw.end(), img.rgba.begin() + size_t(y) * img.width * 4, img.rgba.begin() + size_t(y + 1) * img.width * 4);
    }
    std::vector<uint8_t> z = { 0x78, 0x01 };
    uint32_t a = 1, b = 0;
    for (uint8_t c : raw) { a = (a + c) % 65521; b = (b + a) % 65521; }
    for (size_t pos = 0; pos < raw.size() || pos == 0; ) {
        const size_t len = std::min<size_t>(65535, raw.size() - pos);
        const bool last = pos + len >= raw.size();
        z.push_back(last ? 1 : 0);
        z.push_back(uint8_t(len)); z.push_back(uint8_t(len >> 8));
        z.push_back(uint8_t(~len)); z.push_back(uint8_t((~len) >> 8));
        z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + len);
        pos += len;
        if (last) break;
    }
    PutBE32(z, (b << 16) | a);
    PngChunk(out, "IDAT", z);
    PngChunk(out, "IEND", {});
    return out;
}

// .icns: the "icns" header, then one entry per size holding a PNG. ic07 128, ic08 256, ic09 512, ic10 1024 (the 512 @2x),
// plus the small sizes ic11 (32, the 16 @2x), ic12 (64, the 32 @2x), ic13 (256 @2x) and ic14 (512 @2x).
inline std::vector<uint8_t> BuildIcns(const Image& source) {
    using namespace detail;
    if (!source.Valid()) return {};
    struct Entry { const char* type; uint32_t size; };
    static const Entry kEntries[] = {
        { "icp4", 16 }, { "ic11", 32 }, { "icp5", 32 }, { "ic12", 64 }, { "ic07", 128 }, { "ic13", 256 },
        { "ic08", 256 }, { "ic14", 512 }, { "ic09", 512 }, { "ic10", 1024 },
    };
    std::vector<uint8_t> body;
    for (const Entry& e : kEntries) {
        if (source.width < 128 && e.size > 256) continue;   // never blow a tiny source up into a large entry
        const std::vector<uint8_t> png = EncodePng(ResizeBox(source, e.size));
        body.insert(body.end(), e.type, e.type + 4);
        PutBE32(body, uint32_t(png.size() + 8));
        body.insert(body.end(), png.begin(), png.end());
    }
    std::vector<uint8_t> out = { 'i', 'c', 'n', 's' };
    PutBE32(out, uint32_t(body.size() + 8));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

}  // namespace Sage::Icon
