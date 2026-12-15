#pragma once

// Small previews of image files for the Project panel. A picture is decoded on demand (one per frame, so scrolling a
// folder full of big images never stalls), shrunk to at most 128 px, handed to the renderer through `upload`, and
// remembered until the file changes. The renderer owns the textures; this class only holds their ids.

#include "imgui.h"
#include <stb_image.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Sage {

    class ThumbnailCache {
    public:
        struct Thumb { ImTextureID id = 0; int w = 0, h = 0; };   // the size of the original picture; id is 0 while it is loading or failed

        // Makes a texture out of w*h RGBA pixels and returns its id (0 if it could not).
        std::function<ImTextureID(const uint8_t* rgba, int w, int h)> upload;

        // Call once per frame before drawing.
        void BeginFrame() { m_budget = 1; }

        // The preview for a file, or an empty Thumb while it is not ready (it will be on a later frame).
        Thumb Get(const std::filesystem::path& file) {
            if (!upload) return {};
            const std::string key = file.string();
            std::error_code ec;
            const auto stamp = std::filesystem::last_write_time(file, ec);
            const long long mtime = ec ? 0 : static_cast<long long>(stamp.time_since_epoch().count());
            auto it = m_cache.find(key);
            if (it != m_cache.end() && it->second.mtime == mtime) return it->second.thumb;
            if (m_budget <= 0) return it != m_cache.end() ? it->second.thumb : Thumb{};
            --m_budget;
            Entry e; e.mtime = mtime;
            int w = 0, h = 0, n = 0;
            unsigned char* px = stbi_load(key.c_str(), &w, &h, &n, 4);
            if (px && w > 0 && h > 0) {
                const int maxSide = 128;
                const float k = std::min(1.0f, static_cast<float>(maxSide) / static_cast<float>(std::max(w, h)));
                const int tw = std::max(1, static_cast<int>(w * k + 0.5f)), th = std::max(1, static_cast<int>(h * k + 0.5f));
                std::vector<uint8_t> small(static_cast<size_t>(tw) * th * 4);
                for (int y = 0; y < th; ++y)
                    for (int x = 0; x < tw; ++x) {   // box filter: average the source pixels that fall in this one
                        const int x0 = x * w / tw, x1 = std::max(x0 + 1, (x + 1) * w / tw), y0 = y * h / th, y1 = std::max(y0 + 1, (y + 1) * h / th);
                        unsigned sum[4] = { 0, 0, 0, 0 }; unsigned count = 0;
                        for (int sy = y0; sy < y1 && sy < h; ++sy)
                            for (int sx = x0; sx < x1 && sx < w; ++sx) {
                                const unsigned char* s = px + (static_cast<size_t>(sy) * w + sx) * 4;
                                const unsigned a = s[3];   // weight colour by alpha so transparent pixels do not darken the edges
                                sum[0] += s[0] * a; sum[1] += s[1] * a; sum[2] += s[2] * a; sum[3] += a; ++count;
                            }
                        uint8_t* d = &small[(static_cast<size_t>(y) * tw + x) * 4];
                        if (sum[3] > 0) { d[0] = static_cast<uint8_t>(sum[0] / sum[3]); d[1] = static_cast<uint8_t>(sum[1] / sum[3]); d[2] = static_cast<uint8_t>(sum[2] / sum[3]); }
                        else d[0] = d[1] = d[2] = 0;
                        d[3] = static_cast<uint8_t>(count ? sum[3] / count : 0);
                    }
                e.thumb.id = upload(small.data(), tw, th);
                e.thumb.w = w; e.thumb.h = h;
            }
            if (px) stbi_image_free(px);
            m_cache[key] = e;
            return e.thumb;
        }

    private:
        struct Entry { long long mtime = 0; Thumb thumb; };
        std::unordered_map<std::string, Entry> m_cache;
        int m_budget = 1;
    };

} // namespace Sage
