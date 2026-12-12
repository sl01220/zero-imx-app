// v1.6 daily-drop badges as animated 16x12 pixel icons (all original drawings: the gadget ones show
// the device doing its thing, no logos or mascots). The same drawings as the web sheet's icons.js.
#pragma once

#include <cmath>
#include <cstdint>
#include <string>

namespace imx {

struct IconPainter {
    // fill(x, y, w, h, colour) in screen pixels; supplied by the caller
    void (*fill)(void* user, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t col);
    void* user;
    int32_t x0, y0, s;
    static constexpr int W = 16, H = 12;
    static constexpr uint32_t kClear = 0x01000000u;   // see-through (or the background, where there is one)

    void px(int x, int y, uint32_t c) const {
        if (x < 0 || y < 0 || x >= W || y >= H) return;
        fill(user, x0 + x * s, y0 + y * s, s, s, c);
    }
    void rect(int x, int y, int w, int h, uint32_t c) const { for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) px(x + i, y + j, c); }
    void body(int x, int y, int w, int h, uint32_t c) const {
        rect(x, y, w, h, c);
        px(x, y, kClear); px(x + w - 1, y, kClear); px(x, y + h - 1, kClear); px(x + w - 1, y + h - 1, kClear);
    }
    void line(int x0_, int y0_, int x1, int y1, uint32_t c) const {
        const int n = std::max(1, std::max(std::abs(x1 - x0_), std::abs(y1 - y0_)));
        for (int i = 0; i <= n; ++i) px(static_cast<int>(std::lround(x0_ + (x1 - x0_) * double(i) / n)),
                                       static_cast<int>(std::lround(y0_ + (y1 - y0_) * double(i) / n)), c);
    }
    void ring(int cx, int cy, double r, uint32_t c) const {
        for (int a = 0; a < 64; ++a) px(static_cast<int>(std::lround(cx + std::cos(a / 64.0 * 6.283) * r)),
                                        static_cast<int>(std::lround(cy + std::sin(a / 64.0 * 6.283) * r)), c);
    }
    void disc(int cx, int cy, int r, uint32_t c) const {
        for (int y = -r; y <= r; ++y) for (int x = -r; x <= r; ++x) if (x * x + y * y <= r * r + r * 0.6) px(cx + x, cy + y, c);
    }
};

inline uint32_t dim_rgb(uint32_t c, double a) {        // a colour at `a` over black
    auto ch = [&](int sh) { return static_cast<uint32_t>(((c >> sh) & 0xff) * a) << sh; };
    return ch(16) | ch(8) | ch(0);
}
inline uint32_t ihash(uint32_t a) { a ^= a >> 16; a *= 0x7feb352d; a ^= a >> 15; a *= 0x846ca68b; a ^= a >> 16; return a; }

// v1.11 message reactions as 16x12 pixel emoji (the fonts have no emoji): rx_heart rx_like rx_laugh
// rx_celebrate rx_wow. Original drawings, still (no animation).
inline bool draw_reaction_icon(const IconPainter& P, const std::string& id) {
    auto rows = [&](const char* const* shape, int n, int ox, int oy, uint32_t c) {
        for (int y = 0; y < n; ++y) for (int x = 0; shape[y][x]; ++x) if (shape[y][x] == '1') P.px(ox + x, oy + y, c);
    };
    const uint32_t face = 0xffc83d, ink = 0x3a2a00;
    if (id == "rx_heart") {
        static const char* const sh[] = {"01100110", "11111111", "11111111", "11111111", "01111110", "00111100", "00011000"};
        rows(sh, 7, 4, 2, 0xff3b5c);
        P.px(5, 3, 0xffb3c1);
    } else if (id == "rx_like") {
        static const char* const sh[] = {"0001100", "0001100", "0011000", "1111111", "1111111", "1111110", "1111110", "1111100"};
        rows(sh, 8, 5, 2, face);
        P.rect(2, 5, 2, 5, 0x4a90e2);                      // the cuff
        P.line(8, 6, 11, 6, ink); P.line(8, 8, 11, 8, ink);
    } else if (id == "rx_laugh" || id == "rx_wow") {
        P.disc(8, 6, 5, face);
        if (id == "rx_laugh") {
            P.line(5, 4, 6, 5, ink); P.line(6, 5, 7, 4, ink); P.line(9, 4, 10, 5, ink); P.line(10, 5, 11, 4, ink);
            P.rect(5, 7, 6, 2, ink); P.rect(6, 9, 4, 1, ink); P.rect(6, 8, 4, 1, 0xff6b81);
        } else {
            P.rect(6, 4, 1, 2, ink); P.rect(10, 4, 1, 2, ink);
            P.rect(7, 7, 3, 3, ink); P.px(8, 8, 0x7a4a00);
        }
    } else if (id == "rx_celebrate") {
        P.line(3, 11, 7, 4, 0xffc83d); P.line(4, 11, 8, 5, 0xffa000); P.line(3, 10, 8, 7, 0xffa000);   // the cone
        P.px(10, 2, 0xff3b5c); P.px(12, 4, 0x3fb950); P.px(9, 5, 0x4a90e2); P.px(13, 7, 0xff3b5c);
        P.px(11, 9, 0xffc83d); P.px(7, 1, 0x9b4dff); P.px(14, 2, 0x4a90e2); P.line(10, 7, 12, 6, 0x9b4dff);
    } else {
        return false;
    }
    return true;
}

// draws icon `id` at time t (ms since it appeared); returns false for an id that has no icon
inline bool draw_drop_icon(const IconPainter& P, const std::string& id, double t) {
    if (id.compare(0, 3, "rx_") == 0) return draw_reaction_icon(P, id);
    const int ft = static_cast<int>(t);
    auto rows = [&](const char* const* shape, int n, int ox, int oy, uint32_t c) {
        for (int y = 0; y < n; ++y) for (int x = 0; shape[y][x]; ++x) if (shape[y][x] == '1') P.px(ox + x, oy + y, c);
    };
    if (id == "pixel") {
        static const char* const sh[] = {"0011100", "0111110", "1111111", "1101011", "1111111", "1011101", "1000001"};
        const int n = (ft / 70) % 90;
        int k = 0;
        for (int y = 0; y < 7; ++y) for (int x = 0; x < 7; ++x) if (sh[y][x] == '1' && k++ < n) P.px(4 + x, 2 + y, 0x8fd3ff);
        if (n > 60) for (int i = 0; i < 3; ++i) { const int h = (i * 7919 + ft / 180) % 49; P.px(4 + h % 7, 2 + h / 7, 0xffffff); }
    } else if (id == "byte") {
        P.body(3, 2, 10, 8, 0x1d2a44);
        for (int i = 0; i < 4; ++i) { P.px(4 + i * 2, 1, 0x9aa6b8); P.px(4 + i * 2, 10, 0x9aa6b8); }
        for (int i = 0; i < 8; ++i) {
            const bool bit = ((ft / 120) * 7 + i * 13) % 5 < 2;
            P.px(4 + i, 5, bit ? 0x7fb2ff : 0x2e4a7a); P.px(4 + i, 6, bit ? 0x7fb2ff : 0x2e4a7a);
        }
    } else if (id == "ping") {
        P.ring(8, 6, 5, 0x1f4a45); P.ring(8, 6, 2, 0x1f4a45); P.px(8, 6, 0x6fe0d0);
        const double a = std::fmod(t / 900.0, 1.0) * 6.283;
        P.line(8, 6, static_cast<int>(std::lround(8 + std::cos(a) * 5)), static_cast<int>(std::lround(6 + std::sin(a) * 5)), 0x6fe0d0);
        const double since = std::fmod(a - 0.9 + 6.283, 6.283);
        if (since < 1.6) P.px(11, 4, since < 0.5 ? 0xffffff : 0x6fe0d0);
    } else if (id == "pi") {
        P.body(1, 2, 14, 9, 0x1f7a3a);
        for (int i = 0; i < 6; ++i) P.px(3 + i * 2, 3, 0xe8c860);
        P.rect(6, 5, 4, 4, 0x111111); P.px(7, 6, 0x444444);
        P.px(13, 8, 0xff3b3b);
        P.px(13, 9, ihash(ft / 90) % 100 < 55 ? 0x3dff6c : 0x0d3a1a);
        P.rect(1, 6, 1, 2, 0xc0c0c0);
    } else if (id == "mesh") {
        const int nx[3] = {2, 8, 13}, ny[3] = {9, 4, 8};
        P.line(2, 9, 8, 4, 0x245c3a); P.line(8, 4, 13, 8, 0x245c3a);
        for (int i = 0; i < 3; ++i) { P.rect(nx[i] - 1, ny[i] - 1, 3, 3, 0x67ea94); P.px(nx[i], ny[i] - 2, 0x67ea94); }
        const double u = std::fmod(t / 1400.0, 2.0);
        const int a = u < 1 ? 0 : 1;
        const double f = u < 1 ? u : u - 1, e = f * f * (3 - 2 * f);
        P.px(static_cast<int>(std::lround(nx[a] + (nx[a + 1] - nx[a]) * e)), static_cast<int>(std::lround(ny[a] + (ny[a + 1] - ny[a]) * e)) - 1, 0xffffff);
    } else if (id == "cipher") {
        const double k = std::fmod(t / 1800.0, 1.0);
        const int open = (k > 0.55 && k < 0.85) ? 2 : 0;
        P.rect(5, 3 - open, 1, 4, 0xc9b8ff); P.rect(10, 3, 1, 3, 0xc9b8ff); P.rect(5, 3 - open, 6, 1, 0xc9b8ff);
        P.body(3, 5, 10, 6, 0xa98bff);
        for (int i = 0; i < 4; ++i) P.px(5 + i * 2, 8, open ? 0x2b1b5c : ((ft / 90 + i * 3) % 4 < 2 ? 0xffffff : 0x2b1b5c));
    } else if (id == "ghost") {
        static const char* const sh[] = {"0001110000", "0011111000", "0111111100", "0111111100", "0111111110",
                                         "0011111111", "0001111111", "0000011110", "0000000111", "0000000010"};
        const int bob = static_cast<int>(std::lround(std::sin(t / 380.0)));
        const int sway = static_cast<int>(std::lround(std::sin(t / 520.0)));
        const uint32_t c = dim_rgb(0xdcdcf5, 0.5 + 0.45 * std::sin(t / 700.0));
        for (int y = 0; y < 10; ++y) for (int x = 0; sh[y][x]; ++x) if (sh[y][x] == '1') P.px(3 + x + (y > 6 ? sway : 0), 1 + y + bob, c);
        P.px(5, 4 + bob, 0); P.px(7, 4 + bob, 0); P.px(6, 6 + bob, 0);
    } else if (id == "tdeck") {
        P.body(1, 0, 14, 12, 0x1c1c1c);
        P.rect(3, 1, 10, 4, 0x0a2a4a); P.rect(3 + (ft / 300) % 9, 2, 2, 1, 0x3fa9f5);
        P.px(8, 6, 0xbbbbbb);
        const int lit = (ft / 140) % 17;
        for (int r = 0; r < 3; ++r) for (int c2 = 0; c2 < 6; ++c2) P.px(2 + c2 * 2 + (r % 2), 8 + r, (r * 6 + c2) == lit ? 0xffffff : 0x4a4a4a);
    } else if (id == "cardputer") {
        P.body(0, 1, 16, 10, 0x9aa0a6);
        P.rect(2, 2, 7, 4, 0x101418);
        const int n = (ft / 160) % 12;
        for (int i = 0; i < std::min(n, 5); ++i) P.px(3 + i, 3, 0x7dffb0);
        if ((ft / 400) % 2 && n >= 5) P.px(3 + std::min(n, 5), 3, 0x7dffb0);
        P.px(11, 3, 0xe05a2a); P.px(13, 3, 0x3a3f45);
        for (int r = 0; r < 3; ++r) for (int c2 = 0; c2 < 7; ++c2) P.px(2 + c2 * 2, 7 + r, (n % 21) == r * 7 + c2 ? 0xffffff : 0x4c5258);
    } else if (id == "flipper") {             // an orange handheld (no logo): screen signal, round d-pad, IR, waves
        P.body(0, 3, 16, 9, 0xff8200);
        P.rect(2, 5, 7, 5, 0x2b1400);
        const double ph = t / 160.0;
        for (int x = 0; x < 7; ++x) P.px(2 + x, 7 + static_cast<int>(std::lround(std::sin(ph + x * 0.9) * 1.4)), 0xffb24d);
        P.ring(12, 7, 2, 0xc25e00); P.px(12, 7, 0x2b1400);
        const int ir = (ft / 110) % 12;
        P.px(1, 3, ir < 4 && ir % 2 == 0 ? 0xff1e1e : 0x7a2a00);
        const int w = (ft / 220) % 3;
        for (int i = 0; i <= w; ++i) { P.px(12 - i, i == 0 ? 2 : 1, 0xffb24d); P.px(13 + i, i == 0 ? 2 : 1, 0xffb24d); }
    } else if (id == "highboy") {
        // a chunky purple handheld, upright (drawn from highboy.com.br's photos): a screen with a menu on top,
        // a darker lower half with a round black D-pad, a small back button and a status LED
        P.body(4, 0, 9, 12, 0x6a2ee0);
        P.px(5, 0, 0x5524b8); P.px(11, 0, 0x5524b8); P.px(4, 1, 0x5524b8); P.px(12, 1, 0x5524b8);   // the bevelled corners
        P.rect(5, 1, 7, 5, 0x0b1020);                                                              // the screen
        const int sel = (ft / 600) % 3;                                                            // its menu, scrolling
        for (int r = 0; r < 3; ++r) P.rect(6, 2 + r, r == sel ? 5 : 4, 1, r == sel ? 0xe8f2ff : 0x3d78c8);
        P.rect(5, 7, 7, 4, 0x5a25c4);                                                              // the lower half
        P.rect(7, 8, 3, 3, 0x111111); P.px(7, 8, 0x5a25c4); P.px(9, 8, 0x5a25c4);
        P.px(7, 10, 0x5a25c4); P.px(9, 10, 0x5a25c4);                                              // the round D-pad ...
        P.px(8, 9, 0x3a3a3a);
        const int pr = (ft / 300) % 8;                                                             // ... a thumb on it
        if (pr == 1) P.px(8, 8, 0x8a8a8a); else if (pr == 3) P.px(9, 9, 0x8a8a8a); else if (pr == 5) P.px(8, 10, 0x8a8a8a);
        P.px(11, 8, 0x111111);                                                                     // back
        P.px(5, 8, (ft / 700) % 2 ? 0x3dff9c : 0x1d5a3c);                                          // the LED
    } else if (id == "kode") {
        // an upright cream handheld: black screen with the time on top, a D-pad bottom left,
        // a blue and a red round button bottom right, a yellow corner (drawn from the real device's front)
        P.body(3, 0, 10, 12, 0xe4ded0);
        P.px(11, 0, 0xffd400); P.px(12, 0, 0xffd400); P.px(12, 1, 0xffd400);
        P.px(4, 11, 0x3a3a3a);
        P.rect(4, 1, 8, 6, 0x1e1e1e);
        P.px(4, 1, 0xe4ded0); P.px(11, 1, 0xe4ded0); P.px(4, 6, 0xe4ded0); P.px(11, 6, 0xe4ded0);
        P.rect(5, 3, 2, 1, 0xf4efe4); P.rect(8, 3, 2, 1, 0xf4efe4);            // the time ...
        if ((ft / 500) % 2 == 0) P.px(7, 3, 0x8a867c);                       // ... its colon blinking
        const int sec = (ft / 300) % 8;                                       // the seconds filling in
        for (int i = 0; i < 6 && i < sec; ++i) P.px(5 + i, 5, 0x2a9fe0);
        const int press = (ft / 350) % 6;                                     // someone playing on it
        const uint32_t pad = 0x1a1a1a, hit = 0x7a7a7a;
        P.px(5, 8, press == 0 ? hit : pad); P.px(4, 9, press == 1 ? hit : pad); P.px(5, 9, pad);
        P.px(6, 9, press == 2 ? hit : pad); P.px(5, 10, pad);
        P.px(10, 8, press == 3 ? 0x9fd4ff : 0x1e7be0);
        P.px(9, 10, press == 4 ? 0xff9a9a : 0xe01e1e);
    } else if (id == "void") {
        for (int i = 0; i < 24; ++i) {
            const double a = i / 24.0 * 6.283 + t / 500.0;
            const uint32_t g = (i % 6) < 2 ? 0xffffff : (i % 6) < 4 ? 0x7a3cff : 0x2a1050;
            P.px(static_cast<int>(std::lround(8 + std::cos(a) * 5)), static_cast<int>(std::lround(6 + std::sin(a) * 3.5)), g);
        }
        P.disc(8, 6, 2, 0x000000);
        for (int k = 0; k < 3; ++k) {
            const double u = std::fmod(t / 900.0 + k / 3.0, 1.0), a = k * 2.1;
            P.px(static_cast<int>(std::lround(8 + std::cos(a) * 7 * (1 - u))), static_cast<int>(std::lround(6 + std::sin(a) * 5 * (1 - u))), u > 0.85 ? 0x7a3cff : 0xffffff);
        }
    } else if (id == "zeroday") {              // an original bug under an alarm light
        if ((ft / 150) % 4 < 2) { P.rect(0, 0, 16, 1, 0xff2b2b); P.rect(0, 11, 16, 1, 0xff2b2b); }
        const int step = (ft / 160) % 2, dx = static_cast<int>(std::lround(std::sin(t / 600.0) * 2));
        P.body(5 + dx, 4, 6, 6, 0xff2b2b); P.line(8 + dx, 4, 8 + dx, 9, 0x5a0000);
        P.rect(6 + dx, 2, 4, 2, 0xff6b6b); P.px(6 + dx, 1, 0xff6b6b); P.px(9 + dx, 1, 0xff6b6b);
        for (int i = 0; i < 3; ++i) {
            const int o = step ^ (i % 2);
            P.px(4 + dx - o, 5 + i * 2, 0xff9b9b); P.px(11 + dx + o, 5 + i * 2, 0xff9b9b);
        }
    } else if (id == "root") {                 // a gold crown with a root prompt, light running over, sparks rising
        const int pts[5][2] = {{1, 3}, {4, 6}, {8, 1}, {12, 6}, {15, 3}};
        for (int x = 1; x <= 15; ++x) for (int y = 3; y <= 10; ++y) {
            int top = 99;
            for (int i = 0; i < 4; ++i)
                if (x >= pts[i][0] && x <= pts[i + 1][0])
                    top = static_cast<int>(std::lround(pts[i][1] + double(pts[i + 1][1] - pts[i][1]) * (x - pts[i][0]) / (pts[i + 1][0] - pts[i][0])));
            if (y >= std::max(top, 3) || y >= 7) {
                const double band = std::fmod(x + y - t / 60.0 + 1400.0, 14.0);
                P.px(x, y, band > 0 && band < 2.2 ? 0xfff6c8 : (y > 8 ? 0xb8860b : 0xffc928));
            }
        }
        P.px(8, 0, 0xffffff);
        if ((ft / 500) % 2) { P.px(7, 8, 0x5a3a00); P.px(9, 8, 0x5a3a00); P.px(8, 7, 0x5a3a00); P.px(8, 9, 0x5a3a00); }
        for (int k = 0; k < 2; ++k) {
            const double u = std::fmod(t / 1200.0 + k / 2.0, 1.0);
            P.px(k ? 13 : 3, static_cast<int>(std::lround(3 - u * 4)), u < 0.7 ? 0xffffff : 0xffc928);
        }
    // ---- v1.7 additions
    } else if (id == "wifi") {
        const int lv = (ft / 280) % 5;
        const double rs[3] = {2.6, 4.6, 6.6};
        for (int k = 0; k < 3; ++k) for (int a = 0; a <= 24; ++a) {
            const double ang = 3.14159265 * (1.22 + 0.56 * a / 24.0);
            P.px(static_cast<int>(std::lround(8 + std::cos(ang) * rs[k])), static_cast<int>(std::lround(10 + std::sin(ang) * rs[k])), k < lv ? 0x5fb8ff : 0x1d3a55);
        }
        P.px(8, 10, 0xffffff);
    } else if (id == "solder") {
        P.rect(1, 9, 5, 2, 0x2f6fd0); P.rect(6, 9, 1, 2, 0x1a1a1a);
        P.rect(7, 9, 4, 1, 0xc0c8d0); P.px(11, 9, 0xc0c8d0); P.px(12, 10, 0xff8a2a);
        P.rect(11, 11, 4, 1, 0x3a7a3a); P.px(13, 11, 0xe0e4e8);
        for (int k = 0; k < 4; ++k) {
            const int y = 9 - ((ft / 130 + k * 3) % 10);
            if (y < 0 || y > 8) continue;
            const int x = 12 + static_cast<int>(std::lround(std::sin(y * 0.9 + t / 300.0)));
            P.px(x, y, y > 5 ? 0x9aa0a8 : y > 2 ? 0x6a7078 : 0x43474d);
        }
    } else if (id == "led") {
        static const uint32_t cols[4] = {0xff4b4b, 0x4bff7a, 0x4b9bff, 0xffd84b};
        const uint32_t c = cols[(ft / 450) % 4];
        const bool on = ft % 450 < 340;
        if (on) { P.px(5, 3, 0x2e2e2e); P.px(10, 3, 0x2e2e2e); P.px(7, 0, 0x2e2e2e); P.px(8, 0, 0x2e2e2e); }
        P.rect(7, 1, 2, 1, on ? c : 0x444444); P.rect(6, 2, 4, 4, on ? c : 0x444444);
        if (on) P.px(7, 2, 0xffffff);
        P.rect(5, 6, 6, 1, on ? c : 0x333333);
        for (int y = 7; y <= 11; ++y) P.px(7, y, 0xa0a6ae);
        for (int y = 7; y <= 10; ++y) P.px(9, y, 0xa0a6ae);
    } else if (id == "batt") {
        P.rect(2, 3, 11, 1, 0xc8d0d8); P.rect(2, 8, 11, 1, 0xc8d0d8); P.rect(2, 3, 1, 6, 0xc8d0d8); P.rect(12, 3, 1, 6, 0xc8d0d8);
        P.rect(13, 5, 1, 2, 0xc8d0d8);
        const int lv = (ft / 380) % 6;
        const bool full = lv == 5;
        for (int i = 0; i < 4; ++i) if (i < lv && !(full && (ft / 190) % 2)) P.rect(3 + i * 2, 4, 2, 4, 0x7dff8a);
        if (!full) { P.px(8, 4, 0xffe14d); P.px(7, 5, 0xffe14d); P.px(8, 5, 0xffe14d); P.px(8, 6, 0xffe14d); P.px(7, 6, 0xffe14d); P.px(7, 7, 0xffe14d); }   // charging
    } else if (id == "term") {
        P.body(1, 1, 14, 10, 0x1c2b22); P.rect(2, 2, 12, 8, 0x050a06);
        P.px(3, 3, 0x9dffb0); P.px(4, 4, 0x9dffb0); P.px(3, 5, 0x9dffb0);
        const int n = (ft / 160) % 14, m = std::min(n, 7);
        for (int i = 0; i < m; ++i) if (i != 3) P.px(6 + i, 4, 0x9dffb0);
        if ((ft / 400) % 2) P.rect(6 + m, 3, 1, 2, 0xe8ffe8);
        for (int i = 0; i < 9; ++i) if ((i * 5 + 3) % 4) P.px(3 + i, 7, 0x2f6a3c);
        P.px(3, 8, 0x2f6a3c); P.px(4, 8, 0x2f6a3c);
    } else if (id == "shutter") {
        const int ph = ft % 2000;
        const double open = ph < 1500 ? 3 : ph < 1650 ? 3 - (ph - 1500) / 50.0 : ph < 1750 ? 0 : std::min(3.0, (ph - 1750) / 80.0);
        P.disc(8, 6, 5, 0x3a3f48);
        P.disc(8, 6, 4, 0xaab2be);
        for (int k = 0; k < 6; ++k) {
            const double a = k / 6.0 * 6.283 + 0.4;
            P.line(static_cast<int>(std::lround(8 + std::cos(a) * open)), static_cast<int>(std::lround(6 + std::sin(a) * open)),
                   static_cast<int>(std::lround(8 + std::cos(a + 1) * 4)), static_cast<int>(std::lround(6 + std::sin(a + 1) * 4)), 0x7a8290);
        }
        if (open >= 0.6) { P.disc(8, 6, std::max(0, static_cast<int>(std::lround(open)) - 1), 0x05070a); P.px(7, 5, 0x3a4a66); }
        if (ph >= 1650 && ph < 1750) { P.px(2, 1, 0xffffff); P.px(14, 1, 0xffffff); }
    } else if (id == "qr") {
        P.rect(3, 1, 10, 10, 0xe8e8e8);
        const int fin[3][2] = {{3, 1}, {10, 1}, {3, 8}};
        for (const auto& f : fin) { P.rect(f[0], f[1], 3, 3, 0x111111); P.px(f[0] + 1, f[1] + 1, 0xe8e8e8); }
        for (int y = 1; y <= 10; ++y) for (int x = 3; x <= 12; ++x) {
            if ((x < 6 && y < 4) || (x > 9 && y < 4) || (x < 6 && y > 7)) continue;
            if (ihash(static_cast<uint32_t>(x * 31 + y * 7)) % 100 < 45) P.px(x, y, 0x111111);
        }
        const int sy = 1 + (ft / 90) % 12;
        if (sy <= 10) P.rect(2, sy, 12, 1, 0xff4a5a);
    } else if (id == "sd") {
        P.rect(4, 1, 8, 11, 0x2a5fb0); P.px(10, 1, IconPainter::kClear); P.px(11, 1, IconPainter::kClear); P.px(11, 2, IconPainter::kClear);
        for (int i = 0; i < 4; ++i) P.px(5 + i, 2, 0xe8c860);
        P.rect(5, 5, 6, 4, 0xe8eefc);
        P.rect(6, 6, 3, 1, 0x2a5fb0); P.rect(6, 7, 4, 1, 0x9ab0d8);
        P.px(10, 10, ihash(static_cast<uint32_t>(ft / 70)) % 100 < 50 ? 0xffb02a : 0x5a3a10);
    } else if (id == "key") {
        const bool down = ft % 900 < 160;
        const int o = down ? 1 : 0;
        P.rect(3, 9, 10, 2, 0x8f866f);
        P.rect(3, 3 + o, 10, 6 - o, 0xcfc4ad);
        P.rect(4, 2 + o, 8, 6, 0xf0e6d2);
        P.px(7, 4 + o, 0x5a5448); P.px(8, 4 + o, 0x5a5448); P.px(6, 5 + o, 0x5a5448); P.px(9, 5 + o, 0x5a5448);
        P.rect(6, 6 + o, 4, 1, 0x5a5448);
        if (down) { P.px(1, 3, 0xffffff); P.px(14, 3, 0xffffff); P.px(2, 1, 0xc8c8c8); P.px(13, 1, 0xc8c8c8); }
    } else if (id == "antenna") {
        P.rect(5, 10, 5, 2, 0x3a3f48);
        for (int y = 3; y <= 9; ++y) P.px(7, y, 0x8a9099);
        P.px(6, 6, 0x8a9099); P.px(8, 6, 0x8a9099); P.px(5, 8, 0x8a9099); P.px(9, 8, 0x8a9099);
        P.px(7, 2, (ft / 350) % 2 ? 0xff4b4b : 0x7a1a1a);
        for (int k = 0; k < 2; ++k) {
            const double r = 2 + std::fmod(t / 110.0 + k * 3, 6.0);
            const uint32_t col = r < 4 ? 0x8ad0ff : r < 6 ? 0x4a86b0 : 0x24445a;
            for (int a = -3; a <= 3; ++a) {
                const double ang = a * 0.16;
                const int yy = static_cast<int>(std::lround(2 + std::sin(ang) * r * 0.8));
                P.px(static_cast<int>(std::lround(7 + std::cos(ang) * r)), yy, col);
                P.px(static_cast<int>(std::lround(7 - std::cos(ang) * r)), yy, col);
            }
        }
    } else if (id == "crt") {
        P.body(1, 0, 14, 10, 0xc8c0a8); P.rect(2, 1, 12, 8, 0x8f8875);
        P.rect(3, 2, 10, 6, 0x0b2a20); P.px(3, 2, 0x8f8875); P.px(12, 2, 0x8f8875); P.px(3, 7, 0x8f8875); P.px(12, 7, 0x8f8875);
        for (int y = 3; y <= 6; ++y) { const int w = 3 + static_cast<int>(ihash(static_cast<uint32_t>(y * 13 + ft / 900)) % 6); for (int x = 0; x < w; ++x) P.px(4 + x, y, 0x3fa07a); }
        P.rect(3, 2 + (ft / 110) % 6, 10, 1, 0x5fd0a8);
        P.rect(6, 10, 4, 1, 0xa8a08a); P.rect(4, 11, 8, 1, 0xc8c0a8);
        P.px(12, 9, 0x7dff6a);
    } else if (id == "night") {
        P.disc(6, 6, 4, 0xf5f0c8);
        for (int y = 0; y < 12; ++y) for (int x = 0; x < 16; ++x) { const double dx = x - 8, dy = y - 4.6; if (dx * dx + dy * dy <= 13) P.px(x, y, IconPainter::kClear); }
        P.px(4, 5, 0xd8d2a8); P.px(5, 8, 0xd8d2a8);
        const int st[6][3] = {{12, 2, 0}, {14, 7, 1}, {10, 10, 2}, {2, 1, 3}, {13, 4, 4}, {9, 1, 5}};
        for (const auto& s : st) {
            const double tw = std::fmod(t / 600.0 + s[2] * 0.37, 1.0);
            P.px(s[0], s[1], tw < 0.2 ? 0xffffff : tw < 0.6 ? 0x8a90b8 : 0x3a3f60);
            if (tw < 0.08) { P.px(s[0] - 1, s[1], 0x8a90b8); P.px(s[0] + 1, s[1], 0x8a90b8); }
        }
    // ---- purple
    } else if (id == "glitch") {
        P.body(1, 0, 14, 10, 0x26262c); P.rect(6, 10, 4, 1, 0x26262c); P.rect(4, 11, 8, 1, 0x3a3a44);
        static const uint32_t cols[6] = {0xff4fd8, 0x4dd0ff, 0xffe14d, 0x7dff6a, 0xffffff, 0x7a3cff};
        const int f = ft / 90;
        const bool tear = f % 14 < 4;
        for (int y = 1; y <= 8; ++y) {
            const int sh = tear ? static_cast<int>(ihash(static_cast<uint32_t>(y * 17 + f)) % 5) - 2 : 0;
            for (int x = 2; x <= 13; ++x) {
                const int sx = x - 2 - sh;
                P.px(x, y, sx < 0 || sx > 11 ? 0x000000 : cols[(sx / 2) % 6]);
            }
        }
        if (tear) P.rect(2, 1 + static_cast<int>(ihash(static_cast<uint32_t>(f)) % 8), 12, 1, ihash(static_cast<uint32_t>(f + 1)) % 2 ? 0xffffff : 0x000000);
    } else if (id == "laser") {
        P.body(0, 4, 4, 5, 0x4a4a52); P.px(4, 6, 0xff3b5c); P.px(1, 5, 0x8a8a92);
        P.rect(14, 3, 2, 7, 0x2a2a30);
        for (int x = 5; x <= 13; ++x) {
            const double pulse = std::fmod(x - t / 40.0, 6.0);
            const bool hot = pulse < 0 ? pulse + 6 < 1.5 : pulse < 1.5;
            P.px(x, 6, hot ? 0xffd0d8 : 0xff3b5c);
            if (hot) { P.px(x, 5, 0x5a1520); P.px(x, 7, 0x5a1520); }
        }
        const int s = ft / 80;
        P.px(13, 5 - (s % 2), 0xffe14d); P.px(12 + (s % 2), 7 + (s % 2), 0xff8a2a);
    } else if (id == "sdr") {
        P.body(0, 0, 16, 12, 0x1c2430); P.rect(1, 1, 14, 10, 0x06101a);
        const int top = ft / 120;
        for (int y = 1; y <= 10; ++y) {
            const int row = top - y;
            for (int x = 1; x <= 14; ++x) {
                double v = (ihash(static_cast<uint32_t>(x * 73 + row * 911)) % 100) / 300.0;
                if (x == 5 || x == 6) v += 0.55;
                if (x >= 10 && x <= 12 && ((row % 12) + 12) % 12 < 5) v += x == 11 ? 0.9 : 0.6;
                P.px(x, y, v > 0.95 ? 0xffffff : v > 0.7 ? 0xffe14d : v > 0.45 ? 0x4dd0ff : v > 0.2 ? 0x13416b : 0x0b2238);
            }
        }
    // ---- pink
    } else if (id == "cyberdeck") {
        P.body(0, 8, 16, 4, 0x3a3a40);
        for (int i = 0; i < 6; ++i) { P.px(2 + i * 2, 9, 0x7a7a84); P.px(3 + i * 2, 10, 0x7a7a84); }
        P.px(14, 9, 0xffb347);
        const int ph = ft % 4200;
        const double open = ph < 500 ? 0 : ph < 1100 ? (ph - 500) / 600.0 : ph < 3600 ? 1 : ph < 4000 ? 1 - (ph - 3600) / 400.0 : 0;
        const int h = static_cast<int>(std::lround(open * 7));
        if (h <= 0) {
            P.rect(1, 7, 14, 1, 0x2a2a30);
        } else {
            P.rect(1, 8 - h, 14, h, 0x2a2a30);
            if (h >= 3) {
                P.rect(2, 9 - h, 12, h - 2, 0x120a02);
                for (int y = 9 - h; y < 7; ++y) {
                    const int w = 2 + static_cast<int>(ihash(static_cast<uint32_t>(y * 29 + (ft / 140) * 3 + y)) % 9);
                    for (int x = 0; x < w && x < 11; ++x) P.px(3 + x, y, (x + y) % 5 ? 0xffb347 : 0xffe0a8);
                }
            }
        }
    // ---- red
    } else if (id == "panic") {
        P.body(0, 0, 16, 12, 0x2a2a2e); P.rect(1, 1, 14, 10, 0x000000);
        const int f = ft / 70;
        if (f % 30 < 2) {
            P.rect(1, 1, 14, 10, 0xff5a3c);
        } else {
            for (int y = 1; y <= 10; ++y) {
                const int line = f + y, w = 2 + static_cast<int>(ihash(static_cast<uint32_t>(line * 13)) % 12);
                const uint32_t col = y == 1 || ihash(static_cast<uint32_t>(line)) % 4 == 0 ? 0xffffff : 0xff5a3c;
                for (int x = 0; x < w; ++x) if (ihash(static_cast<uint32_t>(line * 7 + x)) % 5) P.px(2 + x, y, col);
            }
        }
    } else if (id == "brick") {
        P.body(2, 4, 12, 8, 0x6b5a4a); P.rect(3, 5, 10, 5, 0x111111);
        P.px(6, 5, 0x555555); P.px(7, 6, 0x555555); P.px(7, 7, 0x555555); P.px(8, 8, 0x555555); P.px(9, 9, 0x555555); P.px(8, 6, 0x555555);
        P.px(4, 10, 0x3a2f26); P.px(11, 10, 0x3a2f26);
        for (int k = 0; k < 3; ++k) {
            const double u = std::fmod(t / 1400.0 + k / 3.0, 1.0);
            const int y = static_cast<int>(std::lround(3 - u * 4));
            if (y >= 0) P.px(5 + k * 3 + static_cast<int>(std::lround(std::sin(u * 6 + k))), y, u < 0.5 ? 0x8a8a8a : 0x4a4a4a);
        }
        if ((ft / 100) % 17 == 0) { P.px(13, 6, 0xffe14d); P.px(14, 5, 0xff8a2a); }
    // ---- gold
    } else if (id == "sudo") {
        for (int y = 1; y <= 11; ++y) {
            const double half = y < 8 ? 5 : 5 - (y - 7) * 1.4;
            for (int x = static_cast<int>(std::ceil(8 - half)); x <= static_cast<int>(std::floor(7 + half)); ++x) {
                const bool edge = x <= 8 - half + 0.9 || x >= 7 + half - 0.9 || y == 1;
                const double band = std::fmod(x - y - t / 70.0, 16.0);
                P.px(x, y, (band > -16 && band < -14) || (band > 0 && band < 2) ? 0xfff6c8 : edge ? 0xffe680 : 0xb8902a);
            }
        }
        const int ay = 3 + ((ft / 160) % 4) % 2;
        P.px(7, ay, 0xffffff); P.px(8, ay, 0xffffff);
        P.px(6, ay + 1, 0xffffff); P.px(9, ay + 1, 0xffffff); P.px(7, ay + 1, 0xffffff); P.px(8, ay + 1, 0xffffff);
        for (int y = ay + 2; y <= ay + 4; ++y) { P.px(7, y, 0xfff6c8); P.px(8, y, 0xfff6c8); }
    } else {
        return false;
    }
    (void)rows;
    return true;
}

}  // namespace imx
