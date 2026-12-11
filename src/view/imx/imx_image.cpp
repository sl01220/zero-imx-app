#include "imx_api.h"

#include "lvgl.h"

#include <algorithm>
#include <cstdio>
#include <string>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#endif
#include "stb_image.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace imx {

lv_draw_buf_t* load_picture(const std::string& path, int max_w, int max_h) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return nullptr;
    std::string bytes;
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
        bytes.append(buf, n);
        if (bytes.size() > (24u << 20)) break;
    }
    std::fclose(f);
    int w = 0, h = 0, ch = 0;
    unsigned char* px = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()), &w, &h, &ch, 4);
    if (!px || w <= 0 || h <= 0) {
        if (px) stbi_image_free(px);
        return nullptr;
    }
    int tw = std::min(w, max_w), th = static_cast<int>(static_cast<int64_t>(h) * tw / w);
    if (th > max_h) {
        th = max_h;
        tw = static_cast<int>(static_cast<int64_t>(w) * th / h);
    }
    tw = std::max(tw, 1);
    th = std::max(th, 1);
    lv_draw_buf_t* out = lv_draw_buf_create(static_cast<uint32_t>(tw), static_cast<uint32_t>(th), LV_COLOR_FORMAT_ARGB8888, 0);
    if (!out) {
        stbi_image_free(px);
        return nullptr;
    }
    const uint32_t stride = out->header.stride / 4;
    auto* o = reinterpret_cast<uint32_t*>(out->data);
    for (int y = 0; y < th; ++y) {
        const int y0 = static_cast<int>(static_cast<int64_t>(y) * h / th);
        const int y1 = std::max(y0 + 1, static_cast<int>(static_cast<int64_t>(y + 1) * h / th));
        for (int x = 0; x < tw; ++x) {
            const int x0 = static_cast<int>(static_cast<int64_t>(x) * w / tw);
            const int x1 = std::max(x0 + 1, static_cast<int>(static_cast<int64_t>(x + 1) * w / tw));
            uint32_t r = 0, g = 0, b = 0, cnt = 0;   // average the source pixels under this one
            for (int sy = y0; sy < y1 && sy < h; ++sy) {
                for (int sx = x0; sx < x1 && sx < w; ++sx) {
                    const unsigned char* p = px + (static_cast<size_t>(sy) * w + sx) * 4;
                    r += p[0]; g += p[1]; b += p[2]; ++cnt;
                }
            }
            if (!cnt) cnt = 1;
            o[y * stride + x] = 0xFF000000u | ((r / cnt) << 16) | ((g / cnt) << 8) | (b / cnt);
        }
    }
    stbi_image_free(px);
    return out;
}

}  // namespace imx
