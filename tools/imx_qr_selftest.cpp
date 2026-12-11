// Desktop-only check of the QR reader used by the scan screen (target `imx_qr_selftest`, not in
// the default build). It draws Zero IMX codes with imx_qrcodegen into a 320x170 grey picture the
// way a camera might see them (a module 1.5 .. 6 px wide, off the pixel grid, a little turned,
// blurred, low contrast, noisy), runs the app's decode path on it and prints what was read.
#include "../src/view/imx/imx_scan.h"

extern "C" {
#include "../src/view/imx/imx_qrcodegen.h"
}

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

constexpr int kW = 320, kH = 170;

uint32_t g_seed = 12345;
float rnd() {   // 0..1
    g_seed = g_seed * 1664525u + 1013904223u;
    return static_cast<float>((g_seed >> 8) & 0xffffff) / 16777216.0f;
}
float gauss() {
    float s = 0;
    for (int i = 0; i < 6; ++i) s += rnd();
    return (s - 3.0f) * 1.41f;
}

struct Code {
    int n{0};
    std::vector<uint8_t> dark;
    bool at(int x, int y) const { return x >= 0 && y >= 0 && x < n && y < n && dark[static_cast<size_t>(y * n + x)]; }
};

Code make(const std::string& text) {
    static uint8_t buf[imxqrcodegen_BUFFER_LEN_MAX], tmp[imxqrcodegen_BUFFER_LEN_MAX];
    Code c;
    if (!imxqrcodegen_encodeText(text.c_str(), tmp, buf, imxqrcodegen_Ecc_LOW, 1, 40, imxqrcodegen_Mask_AUTO, true)) return c;
    c.n = imxqrcodegen_getSize(buf);
    c.dark.resize(static_cast<size_t>(c.n * c.n));
    for (int y = 0; y < c.n; ++y)
        for (int x = 0; x < c.n; ++x) c.dark[static_cast<size_t>(y * c.n + x)] = imxqrcodegen_getModule(buf, x, y) ? 1 : 0;
    return c;
}

// The code on a white card in a dim scene: `px` screen pixels per module, turned by `deg`,
// shifted by a fraction of a pixel; then blurred (sigma in px), and noise added.
void render(const Code& c, float px, float deg, float blur, float noise, std::vector<uint8_t>& out) {
    const float quiet = std::min(4.0f, (kH - 4 - c.n * px) / (2 * px));   // modules of white edge that fit
    const float half = c.n / 2.0f, cx = kW / 2.0f + rnd() - 0.5f, cy = kH / 2.0f + rnd() - 0.5f;
    const float ca = std::cos(deg * 3.14159265f / 180), sa = std::sin(deg * 3.14159265f / 180);
    const float black = 45, white = 205;
    std::vector<float> img(kW * kH);
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            float sum = 0;
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i) {       // 16 samples per pixel: what a sensor cell averages
                    const float dx = x + (i + 0.5f) / 4 - cx, dy = y + (j + 0.5f) / 4 - cy;
                    const float mx = (dx * ca + dy * sa) / px + half, my = (-dx * sa + dy * ca) / px + half;
                    float v = 70 + 30.0f * x / kW;                      // the room behind the card
                    if (mx >= -quiet && my >= -quiet && mx < c.n + quiet && my < c.n + quiet)
                        v = c.at(static_cast<int>(std::floor(mx)), static_cast<int>(std::floor(my))) ? black : white;
                    sum += v;
                }
            img[static_cast<size_t>(y * kW + x)] = sum / 16;
        }
    if (blur > 0.05f) {                              // separable Gaussian
        const int r = static_cast<int>(std::ceil(blur * 3));
        std::vector<float> k(static_cast<size_t>(2 * r + 1)), tmp(img.size());
        float ks = 0;
        for (int i = -r; i <= r; ++i) ks += k[static_cast<size_t>(i + r)] = std::exp(-0.5f * i * i / (blur * blur));
        for (auto& v : k) v /= ks;
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x) {
                float s = 0;
                for (int i = -r; i <= r; ++i) s += k[static_cast<size_t>(i + r)] * img[static_cast<size_t>(y * kW + std::min(kW - 1, std::max(0, x + i)))];
                tmp[static_cast<size_t>(y * kW + x)] = s;
            }
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x) {
                float s = 0;
                for (int i = -r; i <= r; ++i) s += k[static_cast<size_t>(i + r)] * tmp[static_cast<size_t>(std::min(kH - 1, std::max(0, y + i)) * kW + x)];
                img[static_cast<size_t>(y * kW + x)] = s;
            }
    }
    out.resize(img.size());
    for (size_t i = 0; i < img.size(); ++i) {
        const float v = img[i] + gauss() * noise;
        out[i] = static_cast<uint8_t>(std::min(255.0f, std::max(0.0f, v)));
    }
}

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

int main() {
    const struct { const char* what; const char* text; } codes[] = {
        {"friend code, short name (version 1, 21 modules)", "imx:user:zed"},
        {"friend code, 16-letter name (version 2, 25 modules)", "imx:user:abcdefghij_12345"},
        {"browser sign-in (version 2, 25 modules)", "imx:login:0123456789abcdef0123"},
    };
    const float sizes[] = {1.5f, 2.0f, 2.5f, 3.0f, 4.0f, 6.0f};
    const struct { const char* name; float blur, noise; } looks[] = {
        {"sharp", 0.0f, 3.0f}, {"blur 0.7", 0.7f, 6.0f}, {"blur 1.2", 1.2f, 6.0f}, {"blur 2.0", 2.0f, 6.0f}};
    const float turns[] = {0.0f, 4.0f, 11.0f, -17.0f, 45.0f};
    const int kTries = 20;                          // per cell: 5 angles x 4 sub-pixel positions / noise draws

    imx::QrReader reader;
    std::vector<uint8_t> img;
    double hit_ms = 0, miss_ms = 0, worst = 0;
    int hits = 0, misses = 0, wrong = 0;
    std::printf("Zero IMX QR reader self-test: 320x170 grey frames, %d tries per cell\n", kTries);
    std::printf("(a cell shows how many were read; in brackets how many of those needed an enlarged pass)\n");
    for (const auto& cd : codes) {
        const Code c = make(cd.text);
        if (!c.n) { std::printf("could not make %s\n", cd.text); return 2; }
        std::printf("\n%s  \"%s\"\n", cd.what, cd.text);
        std::printf("  module px  code px |");
        for (const auto& lk : looks) std::printf(" %-11s|", lk.name);
        std::printf("\n");
        for (float px : sizes) {
            if (c.n * px + 2 * px > kH) { std::printf("  %6.1f    %6.0f   | does not fit in the frame\n", px, c.n * px); continue; }
            std::printf("  %6.1f    %6.0f   |", px, c.n * px);
            for (const auto& lk : looks) {
                int ok = 0, second = 0;
                for (int t = 0; t < kTries; ++t) {
                    // a turned code must still be whole in the picture: if it would not be, it is shown straight
                    float deg = turns[t % 5];
                    const float rad = std::fabs(deg) * 3.14159265f / 180, side = (c.n + 2) * px;
                    if (side * (std::cos(rad) + std::sin(rad)) > kH - 2) deg = 0;
                    render(c, px, deg, lk.blur, lk.noise, img);
                    std::string text;
                    int pass = 0;
                    const double t0 = now_ms();
                    const bool got = reader.decode(img.data(), kW, kH, text, &pass);
                    const double dt = now_ms() - t0;
                    worst = std::max(worst, dt);
                    if (got && text == cd.text) { ++ok; second += pass >= 2; hit_ms += dt; ++hits; }
                    else if (std::getenv("IMX_QR_VERBOSE")) std::fprintf(stderr, "miss: %s px %.1f turn %.0f %s\n", cd.text, px, deg, lk.name);
                    else { miss_ms += dt; ++misses; wrong += got; }
                }
                std::printf(" %2d/%d (%2d)  |", ok, kTries, second);
            }
            std::printf("\n");
        }
    }
    // a frame with no code in it at all (what the scanner sees most of the time): both passes run
    double none_ms = 0;
    for (int t = 0; t < 50; ++t) {
        img.assign(kW * kH, 0);
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x)
                img[static_cast<size_t>(y * kW + x)] = static_cast<uint8_t>(std::min(255.0f, std::max(0.0f, 40.0f + 25.0f * ((x / 40) % 7) + ((x + y + t * 3) % 23 < 3 ? 60.0f : 0.0f) + gauss() * 5)));
        std::string text;
        const double t0 = now_ms();
        if (reader.decode(img.data(), kW, kH, text)) ++wrong;
        none_ms += now_ms() - t0;
    }
    std::printf("\ndecode time on this PC: read %.2f ms avg (%d frames), not read %.2f ms avg (%d frames), "
                "no code in view %.2f ms avg, worst %.2f ms\n",
                hits ? hit_ms / hits : 0.0, hits, misses ? miss_ms / misses : 0.0, misses, none_ms / 50, worst);
    std::printf("wrong texts read: %d\n", wrong);
    return wrong ? 1 : 0;
}
