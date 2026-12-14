#pragma once

// Puts a game's own icon into a Windows .exe, without a Windows toolchain (the editor exports Windows games on a Mac or
// Linux machine too).
//
// The player kit's exe carries SAGE's icon as plain bitmap images (Resources/player.ico: 16, 32, 48 and 256 px, 32-bit).
// A bitmap icon image has a fixed size for a given edge length, so the game's icon can overwrite those bytes in place:
// nothing in the file moves, and no section or checksum has to change. Explorer, the taskbar, Alt-Tab and shortcuts all
// read these images.
//
//   ReplaceIcons(exe, icon, &error)  ->  how many icon images were replaced (0: none could be, see 'error')

#include "Export/IconWriter.h"

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace Sage::PeIcon {

namespace detail {

struct Reader {
    std::vector<uint8_t>& d;
    bool ok(size_t at, size_t n) const { return at <= d.size() && n <= d.size() - at; }
    uint16_t u16(size_t at) const { if (!ok(at, 2)) return 0; return uint16_t(d[at] | (d[at + 1] << 8)); }
    uint32_t u32(size_t at) const { if (!ok(at, 4)) return 0; return uint32_t(d[at]) | (uint32_t(d[at + 1]) << 8) | (uint32_t(d[at + 2]) << 16) | (uint32_t(d[at + 3]) << 24); }
};

struct Section { uint32_t rva = 0, virtualSize = 0, rawOffset = 0, rawSize = 0; };

// The bytes of a 32-bit bitmap icon image of 'edge' pixels (BITMAPINFOHEADER, bottom-up BGRA pixels, empty AND mask).
inline std::vector<uint8_t> DibImage(const Icon::Image& icon, uint32_t edge) {
    const Icon::Image s = Icon::ResizeBox(icon, edge);
    const uint32_t maskRow = ((edge + 31) / 32) * 4;
    std::vector<uint8_t> out(40 + size_t(edge) * edge * 4 + size_t(maskRow) * edge, 0);
    auto put32 = [&](size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) out[at + i] = uint8_t(v >> (8 * i)); };
    put32(0, 40); put32(4, edge); put32(8, edge * 2);
    out[12] = 1; out[14] = 32;                                  // planes, bit count
    put32(20, uint32_t(size_t(edge) * edge * 4 + size_t(maskRow) * edge));
    size_t at = 40;
    for (uint32_t y = 0; y < edge; ++y) {                       // bottom row first
        const uint8_t* row = &s.rgba[size_t(edge - 1 - y) * edge * 4];
        for (uint32_t x = 0; x < edge; ++x, at += 4) {
            out[at] = row[x * 4 + 2]; out[at + 1] = row[x * 4 + 1]; out[at + 2] = row[x * 4]; out[at + 3] = row[x * 4 + 3];
        }
    }
    return out;
}

} // namespace detail

inline int ReplaceIcons(const std::filesystem::path& exe, const Icon::Image& icon, std::string* error = nullptr) {
    using namespace detail;
    auto fail = [&](const std::string& why) { if (error) *error = why; return 0; };
    if (!icon.Valid()) return fail("the icon could not be read");

    std::vector<uint8_t> data;
    {
        std::ifstream in(exe, std::ios::binary);
        if (!in) return fail("cannot read the exe");
        data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    Reader r{ data };
    if (data.size() < 0x100 || data[0] != 'M' || data[1] != 'Z') return fail("not a Windows program");
    const size_t pe = r.u32(0x3C);
    if (!r.ok(pe, 24) || std::memcmp(&data[pe], "PE\0\0", 4) != 0) return fail("not a Windows program");
    const size_t coff = pe + 4;
    const uint16_t sectionCount = r.u16(coff + 2), optSize = r.u16(coff + 16);
    const size_t opt = coff + 20;
    const uint16_t magic = r.u16(opt);
    size_t dirs;                                                // data directories
    if (magic == 0x20B) dirs = opt + 112; else if (magic == 0x10B) dirs = opt + 96; else return fail("unknown executable format");
    const uint32_t resRva = r.u32(dirs + 2 * 8), resSize = r.u32(dirs + 2 * 8 + 4);
    if (resRva == 0 || resSize == 0) return fail("the program has no resources");

    std::vector<Section> sections;
    const size_t table = opt + optSize;
    for (uint16_t i = 0; i < sectionCount && i < 96; ++i) {
        const size_t at = table + size_t(i) * 40;
        if (!r.ok(at, 40)) break;
        sections.push_back({ r.u32(at + 12), r.u32(at + 8), r.u32(at + 20), r.u32(at + 16) });
    }
    auto toOffset = [&](uint32_t rva, size_t& out) {
        for (const Section& s : sections) {
            const uint32_t span = s.rawSize > s.virtualSize ? s.rawSize : s.virtualSize;
            if (rva >= s.rva && rva - s.rva < span && rva - s.rva < s.rawSize) { out = size_t(s.rawOffset) + (rva - s.rva); return true; }
        }
        return false;
    };
    size_t root = 0;
    if (!toOffset(resRva, root) || !r.ok(root, 16)) return fail("the resource table is out of range");

    // entries of the directory at 'dir' (relative to the start of the resource table)
    struct Entry { uint32_t id; uint32_t target; bool isDir; bool named; };
    auto entries = [&](uint32_t dir) {
        std::vector<Entry> v;
        const size_t at = root + dir;
        if (!r.ok(at, 16)) return v;
        const uint32_t count = uint32_t(r.u16(at + 12)) + r.u16(at + 14), named = r.u16(at + 12);
        for (uint32_t i = 0; i < count && i < 1024; ++i) {
            const size_t e = at + 16 + size_t(i) * 8;
            if (!r.ok(e, 8)) break;
            const uint32_t name = r.u32(e), off = r.u32(e + 4);
            v.push_back({ name & 0x7FFFFFFFu, off & 0x7FFFFFFFu, (off & 0x80000000u) != 0, i < named });
        }
        return v;
    };

    int replaced = 0;
    for (const Entry& type : entries(0)) {
        if (type.named || type.id != 3 || !type.isDir) continue;                        // RT_ICON
        for (const Entry& id : entries(type.target)) {
            if (!id.isDir) continue;
            for (const Entry& lang : entries(id.target)) {
                if (lang.isDir) continue;
                const size_t leaf = root + lang.target;                                 // IMAGE_RESOURCE_DATA_ENTRY
                if (!r.ok(leaf, 16)) continue;
                const uint32_t rva = r.u32(leaf), size = r.u32(leaf + 4);
                size_t at = 0;
                if (!toOffset(rva, at) || !r.ok(at, size) || size < 40) continue;
                // only plain 32-bit bitmap images of the exact size we write (PNG-compressed or other sizes stay as they are)
                const uint32_t edge = r.u32(at + 4);
                if (r.u32(at) != 40 || edge < 16 || edge > 256 || r.u32(at + 8) != edge * 2) continue;
                if (r.u16(at + 12) != 1 || r.u16(at + 14) != 32 || r.u32(at + 16) != 0) continue;
                const uint32_t maskRow = ((edge + 31) / 32) * 4;
                if (size != 40 + edge * edge * 4 + maskRow * edge) continue;
                const std::vector<uint8_t> image = DibImage(icon, edge);
                if (image.size() != size) continue;
                std::memcpy(&data[at], image.data(), image.size());
                ++replaced;
            }
        }
    }
    if (replaced == 0) return fail("this player kit has no replaceable icon (it was built before game icons were supported)");

    std::ofstream out(exe, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    out.close();
    if (!out) return fail("cannot write the exe");
    return replaced;
}

} // namespace Sage::PeIcon
