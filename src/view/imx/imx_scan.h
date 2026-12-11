// Reading QR codes from the camera's viewfinder frames (quirc does the work). No LVGL in here,
// so the desktop self-test (tools/imx_qr_selftest.cpp) can use the very same decode path.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct quirc;

namespace imx {

// One decoder with its buffers. decode() looks at the picture as it is and, if nothing is found,
// again enlarged 2x (small codes read better that way), then enlarged and sharpened (for blurred
// ones). Not thread-safe: one per thread.
class QrReader {
public:
    QrReader();
    ~QrReader();
    QrReader(const QrReader&) = delete;
    QrReader& operator=(const QrReader&) = delete;
    // `grey`: w*h bytes, 0 black .. 255 white. True with the code's text; `pass` says how it was
    // read (1: as is, 2: enlarged, 3: enlarged and sharpened).
    bool decode(const uint8_t* grey, int w, int h, std::string& text, int* pass = nullptr);

private:
    bool run(quirc* q, const uint8_t* grey, int w, int h, std::string& text);
    quirc* q1_{nullptr};
    quirc* q2_{nullptr};
    std::vector<uint8_t> big_, sharp_;
    std::vector<uint32_t> sums_;
};

// 0xRRGGBB pixels to grey.
void rgb_to_grey(const uint32_t* rgb, size_t count, uint8_t* grey);

// The scanner behind the scan screen: a worker thread that decodes at most ~4 frames a second,
// and fewer on a slow CPU: it rests for at least twice as long as its last decode took, so it
// never takes more than about a third of one core. The UI offers every viewfinder frame; most
// are dropped without being copied.
class QrScanner {
public:
    QrScanner();
    ~QrScanner();
    void offer(const uint32_t* rgb, int w, int h);   // UI thread; never blocks on a decode
    bool take(std::string& text);                    // a code that was read since the last call
    float last_ms();                                 // how long the last decode took
    void reset();                                    // forget anything read so far

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

}  // namespace imx
