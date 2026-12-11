#include "imx_scan.h"

extern "C" {
#include "quirc/quirc.h"
}

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

namespace imx {

namespace {
constexpr int kGapMs = 250;   // at most four decodes a second: this runs on a Pi Zero 2-class CPU
using Clock = std::chrono::steady_clock;
}  // namespace

QrReader::QrReader() : q1_(quirc_new()), q2_(quirc_new()) {}

QrReader::~QrReader() {
    if (q1_) quirc_destroy(q1_);
    if (q2_) quirc_destroy(q2_);
}

bool QrReader::run(quirc* q, const uint8_t* grey, int w, int h, std::string& text) {
    if (!q || quirc_resize(q, w, h) < 0) return false;
    int qw = 0, qh = 0;
    uint8_t* img = quirc_begin(q, &qw, &qh);
    if (!img || qw != w || qh != h) return false;
    std::memcpy(img, grey, static_cast<size_t>(w) * static_cast<size_t>(h));
    quirc_end(q);
    const int n = quirc_count(q);
    for (int i = 0; i < n; ++i) {
        // static: these two are a few kB each, too much for a small thread stack to hold twice
        static thread_local quirc_code code;
        static thread_local quirc_data data;
        quirc_extract(q, i, &code);
        quirc_decode_error_t err = quirc_decode(&code, &data);
        if (err == QUIRC_ERROR_DATA_ECC) {            // perhaps seen in a mirror
            quirc_flip(&code);
            err = quirc_decode(&code, &data);
        }
        if (err != QUIRC_SUCCESS || data.payload_len <= 0) continue;
        text.assign(reinterpret_cast<const char*>(data.payload), static_cast<size_t>(data.payload_len));
        return true;
    }
    return false;
}

bool QrReader::decode(const uint8_t* grey, int w, int h, std::string& text, int* pass) {
    if (pass) *pass = 0;
    if (!grey || w < 21 || h < 21) return false;
    if (run(q1_, grey, w, h, text)) { if (pass) *pass = 1; return true; }
    // twice the size, smoothly: each new pixel is a blend of its nearest old ones
    const int W = w * 2, H = h * 2;
    big_.resize(static_cast<size_t>(W) * static_cast<size_t>(H));
    for (int y = 0; y < H; ++y) {
        const int sy = (y - 1) / 2, sy2 = y == 0 ? 0 : (sy + 1 < h ? sy + 1 : h - 1);
        const int wy = (y & 1) ? 1 : 3;               // weight of the far row, in quarters
        const uint8_t* a = grey + static_cast<size_t>(y == 0 ? 0 : sy) * static_cast<size_t>(w);
        const uint8_t* b = grey + static_cast<size_t>(sy2) * static_cast<size_t>(w);
        uint8_t* o = big_.data() + static_cast<size_t>(y) * static_cast<size_t>(W);
        for (int x = 0; x < W; ++x) {
            const int sx = x == 0 ? 0 : (x - 1) / 2, sx2 = x == 0 ? 0 : (sx + 1 < w ? sx + 1 : w - 1);
            const int wx = (x & 1) ? 1 : 3;
            const int top = a[sx] * (4 - wx) + a[sx2] * wx, bot = b[sx] * (4 - wx) + b[sx2] * wx;
            o[x] = static_cast<uint8_t>((top * (4 - wy) + bot * wy + 8) / 16);
        }
    }
    if (run(q2_, big_.data(), W, H, text)) { if (pass) *pass = 2; return true; }
    // once more with the edges sharpened (an out-of-focus code): each pixel is pushed away from
    // the average of the 5x5 around it
    sharp_.resize(big_.size());
    sums_.assign(static_cast<size_t>(W + 1) * static_cast<size_t>(H + 1), 0);
    for (int y = 0; y < H; ++y) {
        uint32_t row = 0;
        for (int x = 0; x < W; ++x) {
            row += big_[static_cast<size_t>(y) * W + x];
            sums_[static_cast<size_t>(y + 1) * (W + 1) + x + 1] = sums_[static_cast<size_t>(y) * (W + 1) + x + 1] + row;
        }
    }
    for (int y = 0; y < H; ++y) {
        const int y0 = y - 2 < 0 ? 0 : y - 2, y1 = y + 3 > H ? H : y + 3;
        for (int x = 0; x < W; ++x) {
            const int x0 = x - 2 < 0 ? 0 : x - 2, x1 = x + 3 > W ? W : x + 3;
            const uint32_t sum = sums_[static_cast<size_t>(y1) * (W + 1) + x1] - sums_[static_cast<size_t>(y0) * (W + 1) + x1]
                                 - sums_[static_cast<size_t>(y1) * (W + 1) + x0] + sums_[static_cast<size_t>(y0) * (W + 1) + x0];
            const int avg = static_cast<int>(sum / static_cast<uint32_t>((y1 - y0) * (x1 - x0)));
            const int v = big_[static_cast<size_t>(y) * W + x], o = v + (v - avg) * 2;
            sharp_[static_cast<size_t>(y) * W + x] = static_cast<uint8_t>(o < 0 ? 0 : o > 255 ? 255 : o);
        }
    }
    if (run(q2_, sharp_.data(), W, H, text)) { if (pass) *pass = 3; return true; }
    return false;
}

void rgb_to_grey(const uint32_t* rgb, size_t count, uint8_t* grey) {
    for (size_t i = 0; i < count; ++i) {
        const uint32_t c = rgb[i];
        grey[i] = static_cast<uint8_t>((((c >> 16) & 255) * 77 + ((c >> 8) & 255) * 150 + (c & 255) * 29) >> 8);
    }
}

struct QrScanner::Impl {
    std::mutex m;
    std::condition_variable cv;
    std::thread worker;
    std::vector<uint8_t> next, work;   // the frame waiting to be looked at / being looked at
    int w{0}, h{0};
    bool have{false}, busy{false}, quit{false}, found{false};
    std::string text;
    float ms{0};
    Clock::time_point last{};
    QrReader reader;

    void loop() {
        for (;;) {
            int fw, fh;
            {
                std::unique_lock<std::mutex> l(m);
                busy = false;
                cv.wait(l, [this] { return quit || have; });
                if (quit) return;
                work.swap(next);
                fw = w;
                fh = h;
                have = false;
                busy = true;
            }
            std::string t;
            const auto t0 = Clock::now();
            const bool ok = reader.decode(work.data(), fw, fh, t);
            const float took = std::chrono::duration<float, std::milli>(Clock::now() - t0).count();
            std::lock_guard<std::mutex> l(m);
            ms = took;
            if (ok) { text = t; found = true; }
        }
    }
};

QrScanner::QrScanner() : d_(new Impl) {
    d_->worker = std::thread([this] { d_->loop(); });
}

QrScanner::~QrScanner() {
    {
        std::lock_guard<std::mutex> l(d_->m);
        d_->quit = true;
    }
    d_->cv.notify_all();
    if (d_->worker.joinable()) d_->worker.join();
}

void QrScanner::offer(const uint32_t* rgb, int w, int h) {
    if (!rgb || w <= 0 || h <= 0) return;
    {
        std::lock_guard<std::mutex> l(d_->m);
        const auto now = Clock::now();
        if (d_->busy || d_->have || d_->found) return;
        const int gap = std::max(kGapMs, static_cast<int>(d_->ms * 3.0f));   // a slow CPU looks less often
        if (now - d_->last < std::chrono::milliseconds(gap)) return;
        d_->last = now;
        d_->next.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
        rgb_to_grey(rgb, d_->next.size(), d_->next.data());
        d_->w = w;
        d_->h = h;
        d_->have = true;
    }
    d_->cv.notify_one();
}

bool QrScanner::take(std::string& text) {
    std::lock_guard<std::mutex> l(d_->m);
    if (!d_->found) return false;
    text = d_->text;
    d_->found = false;
    return true;
}

float QrScanner::last_ms() {
    std::lock_guard<std::mutex> l(d_->m);
    return d_->ms;
}

void QrScanner::reset() {
    std::lock_guard<std::mutex> l(d_->m);
    d_->found = false;
    d_->have = false;
}

}  // namespace imx
