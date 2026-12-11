// The device code, the same one Optic Bench uses (v1.9, for account recovery): a salted hash of the
// CPU serial, made here; the server keeps only a second hash of it, as the bench board does. A
// reflash keeps the serial, so the code stays. The serial itself never leaves the device.
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

namespace imx::dev {

namespace {
const uint32_t kSha[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
inline void sha_block(uint32_t st[8], const uint8_t* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
        w[i] = (static_cast<uint32_t>(p[i * 4]) << 24) | (static_cast<uint32_t>(p[i * 4 + 1]) << 16) |
               (static_cast<uint32_t>(p[i * 4 + 2]) << 8) | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
        const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = st[0], b = st[1], c = st[2], d = st[3], e = st[4], f = st[5], g = st[6], h = st[7];
    for (int i = 0; i < 64; ++i) {
        const uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + kSha[i] + w[i];
        const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    st[0] += a; st[1] += b; st[2] += c; st[3] += d; st[4] += e; st[5] += f; st[6] += g; st[7] += h;
}
}  // namespace

inline void sha256(const uint8_t* data, size_t n, uint8_t out[32]) {
    uint32_t st[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    size_t i = 0;
    for (; i + 64 <= n; i += 64) sha_block(st, data + i);
    uint8_t tail[128] = {0};
    const size_t rest = n - i;
    if (rest) std::memcpy(tail, data + i, rest);
    tail[rest] = 0x80;
    const size_t total = rest + 9 <= 64 ? 64 : 128;
    const uint64_t bits = static_cast<uint64_t>(n) * 8;
    for (int k = 0; k < 8; ++k) tail[total - 1 - k] = static_cast<uint8_t>(bits >> (8 * k));
    sha_block(st, tail);
    if (total == 128) sha_block(st, tail + 64);
    for (int k = 0; k < 8; ++k) {
        out[k * 4] = static_cast<uint8_t>(st[k] >> 24);
        out[k * 4 + 1] = static_cast<uint8_t>(st[k] >> 16);
        out[k * 4 + 2] = static_cast<uint8_t>(st[k] >> 8);
        out[k * 4 + 3] = static_cast<uint8_t>(st[k]);
    }
}


inline std::string sha256_hex(const std::string& data) {
    uint8_t d[32];
    sha256(reinterpret_cast<const uint8_t*>(data.data()), data.size(), d);
    static const char* k = "0123456789abcdef";
    std::string s;
    for (const uint8_t c : d) { s += k[c >> 4]; s += k[c & 15]; }
    return s;
}

inline std::string read_all(const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// exactly Optic Bench's printable(s, 64), so both apps make the same id
inline std::string printable(const std::string& s) {
    std::string o;
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c >= 32 && c < 127 && c != '"' && c != '\\') o += ch;
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o.substr(0, 64);
}

// Optic Bench's device id: "" when there is no CPU serial (a PC), then nothing is sent.
inline std::string device_id() {
    std::string serial;
    if (const char* e = std::getenv("OPTIC_BENCH_FAKE_SERIAL"); e && *e) serial = e;      // PC testing
    if (serial.empty()) {
        const std::string info = read_all("/proc/cpuinfo");
        size_t at = info.find("\nSerial");
        if (at != std::string::npos && (at = info.find(':', at)) != std::string::npos) {
            const size_t end = info.find('\n', at);
            serial = printable(info.substr(at + 1, end == std::string::npos ? std::string::npos : end - at - 1));
            while (!serial.empty() && serial.front() == ' ') serial.erase(serial.begin());
        }
    }
    if (serial.empty()) serial = printable(read_all("/sys/firmware/devicetree/base/serial-number"));
    if (serial.find_first_not_of('0') == std::string::npos) return {};                      // no serial
    return sha256_hex(serial + ":optic-bench:device-id:v1:9f1c6a0d");
}

// What people see and tell a moderator: "7F3A-91C2" (the same as Optic Bench shows)
inline std::string device_code(const std::string& id) {
    if (id.empty()) return {};
    std::string k = sha256_hex("optic-bench-board:v1:" + id).substr(0, 8);
    std::transform(k.begin(), k.end(), k.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return k.substr(0, 4) + "-" + k.substr(4, 4);
}

}  // namespace imx::dev
