// Zero IMX in the Optic look: black, white pills, one bitmap font, hard pixel edges.
#include "imx_ui.h"
#include "drop_icons.h"

#include "egg_art.h"
extern "C" {
#include "imx_qrcodegen.h"
}
#include "imx_scan.h"
#include "../velvet/json_lite.h"
#include "../velvet/keys.h"
#include "../velvet/sensors.h"
#include "../velvet/sound.h"

#include <png.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <map>
#include <ctime>
#include <unistd.h>
#include <filesystem>

extern "C" {
extern const lv_font_t velvet_ter_b14;
extern const lv_font_t velvet_ter_b16;
extern const lv_font_t velvet_ter_b18;
void lv_image_cache_drop(const void* src);
}

namespace imx {

using velvet::Sfx;

namespace {

// The palette: Optic's black, or the same turned over (white screen, black pills).
uint32_t kBg = 0x000000, kDark = 0x262626, kWhite = 0xffffff, kGrey = 0x999999, kFaint = 0x7c7c7c, kInk = 0x000000;
void palette(bool white) {
    if (white) { kBg = 0xffffff; kDark = 0xe0e0e0; kWhite = 0x000000; kGrey = 0x555555; kFaint = 0x777777; kInk = 0xffffff; }
    else { kBg = 0x000000; kDark = 0x262626; kWhite = 0xffffff; kGrey = 0x999999; kFaint = 0x7c7c7c; kInk = 0x000000; }
}
constexpr uint32_t kGreen = 0x05CE78, kBlue = 0x2f8bff;   // the Kickstarter backer's colours
constexpr size_t kMaxCaption = 140, kMaxComment = 200, kMaxHandle = 16, kMaxServer = 120, kMaxMessage = 300;
constexpr int kCols = 38;   // characters of the small font across the screen, with margins

lv_color_t C(uint32_t hex) { return lv_color_hex(hex); }
lv_font_t* fnt(const lv_font_t& f) { return const_cast<lv_font_t*>(&f); }

lv_obj_t* plain(lv_obj_t* parent) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

lv_obj_t* pill(lv_obj_t* parent, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color, int32_t radius = -1) {
    lv_obj_t* o = plain(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, C(color), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius < 0 ? h / 2 : radius, 0);
    return o;
}

lv_obj_t* label(lv_obj_t* parent, const char* text, lv_font_t* font, uint32_t color, int32_t x, int32_t y) {
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, C(color), 0);
    lv_obj_set_pos(l, x, y);
    return l;
}

int32_t text_width(lv_obj_t* l) {
    lv_obj_update_layout(l);
    return lv_obj_get_width(l);
}

// A white pill with black text: titles and key caps.
lv_obj_t* text_pill(lv_obj_t* parent, const char* text, lv_font_t* font, uint32_t bg, uint32_t fg, int32_t x, int32_t y, int32_t h, int32_t pad) {
    lv_obj_t* p = pill(parent, x, y, 10, h, bg);
    lv_obj_t* l = label(p, text, font, fg, pad, (h - lv_font_get_line_height(font)) / 2);
    lv_obj_set_width(p, text_width(l) + pad * 2);
    return p;
}

// Only what the bitmap font can draw: printable ASCII. Anything else becomes '?'.
std::string ascii(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c >= 32 && c < 127) o += static_cast<char>(c);
        else if (c == '\n') o += ' ';
        else if ((c & 0xC0) != 0x80) o += '?';   // one mark per character, not per byte
    }
    return o;
}

std::vector<std::string> wrap(const std::string& text, int cols) {
    std::vector<std::string> out;
    std::string line;
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '\n') { out.push_back(line); line.clear(); ++i; continue; }
        size_t j = text.find_first_of(" \n", i);
        if (j == std::string::npos) j = text.size();
        std::string word = text.substr(i, j - i);
        while (static_cast<int>(word.size()) > cols) {            // a word longer than a line
            if (!line.empty()) { out.push_back(line); line.clear(); }
            out.push_back(word.substr(0, cols));
            word = word.substr(cols);
        }
        if (!line.empty() && static_cast<int>(line.size() + 1 + word.size()) > cols) { out.push_back(line); line.clear(); }
        if (!line.empty() && !word.empty()) line += ' ';
        line += word;
        i = j;
        if (i < text.size() && text[i] == ' ') ++i;
    }
    if (!line.empty()) out.push_back(line);
    return out;
}

std::string fit(const std::string& s, size_t cols) { return s.size() <= cols ? s : s.substr(0, cols - 1) + "~"; }

bool is_enter(uint32_t k) { return k == LV_KEY_ENTER; }
bool is_prev(uint32_t k) { return k == LV_KEY_LEFT || k == LV_KEY_UP || k == 'z' || k == 'f' || k == ',' || k == ';'; }
bool is_next(uint32_t k) { return k == LV_KEY_RIGHT || k == LV_KEY_DOWN || k == 'c' || k == 'x' || k == '/' || k == '.'; }
bool is_up(uint32_t k) { return k == LV_KEY_UP || k == 'f' || k == ';'; }
bool is_down(uint32_t k) { return k == LV_KEY_DOWN || k == 'x' || k == '.'; }
bool is_left(uint32_t k) { return k == LV_KEY_LEFT || k == 'z' || k == ','; }
bool is_right(uint32_t k) { return k == LV_KEY_RIGHT || k == 'c' || k == '/'; }

std::string error_text(const Answer& a, const char* fallback) {
    if (a.uncertain) return "May have succeeded; check first.";
    if (a.http == 0) return "Can't reach the server";
    const velvet::J j = velvet::json_parse(a.body);
    const std::string e = ascii(j["error"].s);
    return e.empty() ? fallback : e;
}

bool write_png(const std::string& path, lv_draw_buf_t* snap) {
    FILE* fp = std::fopen(path.c_str(), "wb");
    if (!fp) return false;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png ? png_create_info_struct(png) : nullptr;
    if (!png || !info || setjmp(png_jmpbuf(png))) {
        if (png) png_destroy_write_struct(&png, info ? &info : nullptr);
        std::fclose(fp);
        return false;
    }
    const auto w = snap->header.w, h = snap->header.h;
    png_init_io(png, fp);
    png_set_IHDR(png, info, w, h, 8, PNG_COLOR_TYPE_RGBA, PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    std::vector<uint8_t> row(w * 4);
    const auto* src = static_cast<const uint8_t*>(snap->data);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* s = src + y * snap->header.stride;
        for (uint32_t x = 0; x < w; ++x) {
            row[x * 4 + 0] = s[x * 4 + 2];
            row[x * 4 + 1] = s[x * 4 + 1];
            row[x * 4 + 2] = s[x * 4 + 0];
            row[x * 4 + 3] = 255;
        }
        png_write_row(png, row.data());
    }
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    std::fclose(fp);
    return true;
}

const char* const kBuiltinRules =
    "Zero IMX is for photos taken with\n"
    "the CardputerZero's camera.\n"
    "\n"
    "- Post your own photos only.\n"
    "- No nudity or sexual content.\n"
    "- No gore or shock pictures.\n"
    "- No photos of people who have\n"
    "  not agreed to it.\n"
    "- No harassment or hate.\n"
    "- No personal details: addresses,\n"
    "  phone numbers, IDs, or screens\n"
    "  that show them.\n"
    "- No spam or adverts.\n"
    "\n"
    "Photos from new accounts wait for\n"
    "a check before others see them.\n"
    "Report what breaks the rules: R\n"
    "on a photo.";

const char* const kMenu[] = {"Take a photo", "Refresh", "", "My key for the web", "My CardputerZero", "Rules", "", "Server", "About"};
constexpr int kMenuCount = 9;

// The Kickstarter units carry a BMM150 compass chip; M5 said the later shop version will not
// (the chip went out of production). So its presence tells a Kickstarter unit from a later one.
bool has_kickstarter_compass() {
    std::error_code ec;
    for (const auto& d : std::filesystem::directory_iterator("/sys/bus/iio/devices", ec)) {
        std::string n;
        if (FILE* f = std::fopen((d.path().string() + "/name").c_str(), "r")) {
            char b[64] = {0};
            if (std::fgets(b, sizeof b, f)) n = b;
            std::fclose(f);
        }
        if (n.find("bmm150") != std::string::npos) return true;
    }
    const char* fake = std::getenv("IMX_FAKE_KS");      // PC testing
    return fake && *fake == '1';
}
constexpr uint32_t kRed = 0xff3b4e;   // the one colour: a liked heart

const char* const kHeart[10] = {"00110001100", "01111011110", "11111111111", "11111111111", "11111111111",
                                "01111111110", "00111111100", "00011111000", "00001110000", "00000100000"};

void nt_box(lv_layer_t* l, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t col, int32_t radius = 0) {
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = C(col);
    r.radius = radius;
    const lv_area_t a{x, y, x + w - 1, y + h - 1};
    lv_draw_rect(l, &r, &a);
}
int32_t nt_width(const lv_font_t* f, const char* s) {
    int32_t w = 0;                                   // ASCII text: the glyphs' advance widths
    for (const char* p = s; *p; ++p) w += lv_font_get_glyph_width(f, static_cast<uint8_t>(*p), static_cast<uint8_t>(p[1]));
    return w;
}
void nt_text(lv_layer_t* l, const lv_font_t* f, uint32_t col, const char* s, int32_t x, int32_t y) {
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.color = C(col);
    d.text = s;
    d.text_local = 1;
    const lv_area_t a{x, y, x + 640, y + f->line_height};
    lv_draw_label(l, &d, &a);
}

lv_obj_t* plain_obj_for_name(lv_obj_t* parent) { return plain(parent); }

void anim_to(lv_obj_t* o, bool vertical, int32_t from, int32_t to, uint32_t ms) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    if (vertical) lv_anim_set_exec_cb(&a, [](void* v, int32_t x) { lv_obj_set_y(static_cast<lv_obj_t*>(v), x); });
    else lv_anim_set_exec_cb(&a, [](void* v, int32_t x) { lv_obj_set_x(static_cast<lv_obj_t*>(v), x); });
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

std::string stamp(long t, bool utc) {
    if (t <= 0) return "";
    const std::time_t tt = t;
    char b[24];
    std::strftime(b, sizeof b, "%Y-%m-%d %H:%M", utc ? std::gmtime(&tt) : std::localtime(&tt));
    return b;
}

// ---- IMX_BENCH: what the moving names and badges cost (time spent drawing, and in the tick)
struct Bench {
    bool on{false};
    uint64_t render_us{0}, tick_us{0};
    uint32_t renders{0}, ticks{0}, worst_us{0};
    std::chrono::steady_clock::time_point began, render_began;
    std::clock_t cpu_began{0};
} g_bench;
uint64_t us_since(std::chrono::steady_clock::time_point t) {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t).count());
}

// ---- names. A name is drawn letter by letter so its colours can flow along it:
// "holo" a rainbow that runs through the letters, "c:rrggbb-rrggbb" a fade that travels between
// the person's two colours, "c:rrggbb" their one colour, "green" Kickstarter green.
uint32_t rgb_of(lv_color_t c) { return (static_cast<uint32_t>(c.red) << 16) | (static_cast<uint32_t>(c.green) << 8) | c.blue; }
uint32_t hue_rgb(int hue) { return rgb_of(lv_color_hsv_to_rgb(static_cast<uint16_t>(((hue % 360) + 360) % 360), 75, 100)); }

bool custom_colors(const std::string& style, uint32_t& a, uint32_t& b, bool& two) {
    if (style.size() != 8 && style.size() != 15) return false;
    if (style.compare(0, 2, "c:") != 0) return false;
    char* end = nullptr;
    a = static_cast<uint32_t>(std::strtoul(style.substr(2, 6).c_str(), &end, 16));
    two = style.size() == 15 && style[8] == '-';
    b = two ? static_cast<uint32_t>(std::strtoul(style.substr(9, 6).c_str(), &end, 16)) : a;
    return true;
}

uint32_t mix(uint32_t a, uint32_t b, float f) {
    auto ch = [&](int sh) { return static_cast<uint32_t>(((a >> sh) & 255) * (1 - f) + ((b >> sh) & 255) * f + 0.5f) & 255; };
    return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

// ---- v1.5 name styles (API.md): the colour of letter i at time t seconds
// the effects' clock in ms. IMX_FX_CLOCK=<ms> (PC testing) stops it at one moment, so a picture can be repeated exactly
uint32_t fx_ms() {
    static const long pin = [] { const char* e = std::getenv("IMX_FX_CLOCK"); return e && *e ? std::atol(e) : -1L; }();
    return pin >= 0 ? static_cast<uint32_t>(pin) : lv_tick_get();
}
double now_s() { return fx_ms() / 1000.0; }
float frac(double x) { return static_cast<float>(x - std::floor(x)); }
uint32_t scale_rgb(uint32_t c, float f) {
    auto ch = [&](int sh) { return static_cast<uint32_t>(((c >> sh) & 255) * f + 0.5f) & 255; };
    return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}
int luma(uint32_t c) { return static_cast<int>((((c >> 16) & 255) * 299 + ((c >> 8) & 255) * 587 + (c & 255) * 114) / 1000); }
// walks the stops in order and wraps from the last back to the first
uint32_t ramp(const uint32_t* stops, int n, float p) {
    const float at = p * n;
    const int i = std::min(n - 1, static_cast<int>(at));
    return mix(stops[i], stops[(i + 1) % n], at - i);
}
struct RampStyle { const char* id; uint32_t stops[4]; int n; float speed, spread; };
const RampStyle kRamps[] = {
    {"fire", {0xff2a00, 0xff9a00, 0xffe14a, 0xff9a00}, 4, 0.9f, 0.12f},
    {"ice", {0x2fd8ff, 0xffffff, 0x4a7dff, 0xffffff}, 4, 0.5f, 0.10f},
    {"neon", {0xff2bd6, 0x19f0ff, 0, 0}, 2, 0.8f, 0.15f},
    {"gold", {0xb8860b, 0xffd95a, 0xfff6c8, 0xffd95a}, 4, 0.4f, 0.08f},
    {"sunset", {0xff5e62, 0xff9966, 0xa05cff, 0}, 3, 0.3f, 0.10f},
};
const RampStyle& kGoldRamp = kRamps[3];
uint32_t cheap_hash(uint32_t a, uint32_t b) {
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12;
    return h;
}
// ---- glitch (the name style and the badge effect): a picture torn like a bad video signal.
// Calm most of the time. Every 1.6 s of a name's own clock one burst of 120..350 ms starts at a
// moment drawn by lot (so bursts are 0.65..2.55 s apart), and has 2 or 3 frames. Everything about
// a frame is worked out from one number, glitch_state(): nothing is kept between frames, and a
// thing is only drawn again when that number changes.
constexpr uint32_t kMagenta = 0xff2bd6, kCyan = 0x19f0ff;
constexpr uint32_t kGlitchCycle = 1600, kGlitchLatest = 950, kGlitchMin = 120, kGlitchMax = 350;
// 0: calm. Otherwise the frame of the burst (always odd). IMX_GLITCH=<n> (PC testing): frame n of a burst, for ever.
uint32_t glitch_state(uint32_t seed, uint32_t ms) {
    static const long force = [] { const char* e = std::getenv("IMX_GLITCH"); return e && *e ? std::atol(e) : -1L; }();
    if (force >= 0) return cheap_hash(seed, 0x51000u + static_cast<uint32_t>(force)) | 1u;
    const uint32_t at = ms + seed % kGlitchCycle;                       // every name has its own clock
    const uint32_t h = cheap_hash(seed, at / kGlitchCycle), ph = at % kGlitchCycle;
    const uint32_t start = h % (kGlitchLatest + 1), len = kGlitchMin + (h >> 10) % (kGlitchMax - kGlitchMin + 1);
    if (ph < start || ph >= start + len) return 0;
    return cheap_hash(h, 1 + (ph - start) * (len < 200 ? 2 : 3) / len) | 1u;
}
struct GlitchFrame {
    int n;             // 2..4 slices, top to bottom
    int cut[5];        // slice j is sixteenths cut[j] .. cut[j+1] of the height
    int dx[4];         // how far each slice has jumped sideways, px (1..4, and 1..2 more when the whole thing jumps)
    int split;         // the magenta copy is `split` px to the left and the cyan one to the right (+1 or -1)
    int tint[4];       // which copies a slice of a name has: 1 the left one, 2 the right one, 3 both, 0 neither
    int gone;          // the slice that is missing, or -1
    int twin;          // the slice that is there twice, or -1; its other copy is at twin_dx
    int twin_dx;
    int line;          // a bright scan line at this sixteenth of the height, or -1
    int line_h;        // 1 or 2 px
};
GlitchFrame glitch_frame(uint32_t state) {
    GlitchFrame g{};
    uint32_t r = state;
    auto next = [&r](uint32_t mod) { r = cheap_hash(r, 0x9E37u); return static_cast<int>((r >> 8) % mod); };
    g.n = 2 + next(3);
    g.cut[g.n] = 16;
    for (int j = 1; j < g.n; ++j) g.cut[j] = 16 * j / g.n + (g.n < 4 ? next(5) - 2 : next(3) - 1);
    // One slice is torn right off (2..4 px), the others only 1 px, and of three or four one stays
    // where it was: with every slice far off the letters could not be read.
    const int far = next(g.n), still = g.n >= 3 ? (far + 1 + next(g.n - 1)) % g.n : -1;
    for (int j = 0, prev = 0; j < g.n; ++j) {
        int d = j == far ? 2 + next(3) : j == still ? 0 : 1;
        if (d == 4 && g.cut[j + 1] - g.cut[j] > 5) d = 3;      // a thick slice is not thrown the whole 4 px
        if (next(2)) d = -d;
        if (d && d == prev) d = -d;                  // neighbours never move together
        g.dx[j] = prev = d;
        // the colour split: whole on the torn slice, only the trailing colour on the others, none on
        // the still one (both colours on every row would fatten the letters' strokes into a smear)
        g.tint[j] = j == far ? 3 : d > 0 ? 1 : d < 0 ? 2 : 0;
    }
    if (next(4) == 0) {                              // the whole thing jumps too
        int all = 1 + next(2);
        if (next(2)) all = -all;
        for (int j = 0; j < g.n; ++j) g.dx[j] += all;
    }
    g.split = next(2) ? 1 : -1;
    g.gone = g.twin = g.line = -1;
    const int what = next(6);                        // half of the frames have one of these
    if (what < 2) {
        const int j = next(g.n);
        // only a thin slice goes missing, and only a fairly thin one is doubled: a thick one would
        // take the name with it
        const int thick = g.cut[j + 1] - g.cut[j];
        if (what == 0 && g.n >= 3 && thick <= 3) g.gone = j;
        else if (thick <= 6) { g.twin = j; g.twin_dx = g.dx[j] > 0 ? g.dx[j] - 5 : g.dx[j] + 5; }
    } else if (what == 2) {
        g.line = 2 + next(12);
        g.line_h = 1 + next(2);
    }
    return g;
}

bool pulse_color(const std::string& style, uint32_t& c) {
    if (style.size() != 12 || style.compare(0, 6, "pulse:") != 0) return false;
    if (style.find_first_not_of("0123456789abcdef", 6) != std::string::npos) return false;
    c = static_cast<uint32_t>(std::strtoul(style.c_str() + 6, nullptr, 16));
    return true;
}
// 1 if `style` is one of the v1.5 styles; then `out` is the letter's colour
bool v15_color(const std::string& style, int i, uint32_t plain, uint32_t& out) {
    const double t = now_s();
    for (const auto& r : kRamps)
        if (style == r.id) { out = ramp(r.stops, r.n, frac(t * r.speed - i * r.spread)); return true; }
    if (style == "matrix") {
        const float p = frac(t * 0.7 - i * 0.09);
        out = p < 0.12f ? 0xd8ffe0 : mix(0x39ff6a, 0x0a7a2a, (p - 0.12f) / 0.88f);
        return true;
    }
    if (style == "glitch") { out = plain; return true; }   // its plain colour; the bursts are drawn by glitch_name()
    uint32_t c = 0;
    if (pulse_color(style, c)) {
        out = scale_rgb(c, 0.55f + 0.45f * (0.5f + 0.5f * std::sin(static_cast<float>(std::fmod(t, 1.2) / 1.2 * 6.283185307))));
        return true;
    }
    return false;
}

bool name_moves(const std::string& style) {
    uint32_t c = 0;
    return style == "holo" || (style.size() == 15 && style.compare(0, 2, "c:") == 0) || v15_color(style, 0, 0, c);
}

// the colour of letter `i` of a name right now (a style this app does not know: plain)
uint32_t letter_color(const std::string& style, int i, uint32_t plain) {
    uint32_t a = 0, b = 0;
    bool two = false;
    if (style.empty() || style == "plain") return plain;
    if (style == "green") return kGreen;
    if (style == "holo") return rgb_of(lv_color_hsv_to_rgb(static_cast<uint16_t>((fx_ms() / 9 + 360 * 4 - i * 30) % 360), 60, 100));
    if (custom_colors(style, a, b, two)) return two ? mix(a, b, 0.5f + 0.5f * std::sin(fx_ms() / 380.0f - i * 0.7f)) : a;
    if (v15_color(style, i, plain, a)) {
        // on a light background (the name's plain colour is dark) the pale ends of these would vanish
        const int l = luma(a);
        if (luma(plain) < 110 && l > 150) a = scale_rgb(a, 150.0f / l);
        return a;
    }
    return plain;
}
uint32_t name_color(const std::string& style, uint32_t plain) { return letter_color(style, 0, plain); }

struct NameData {
    std::string text, style;
    const lv_font_t* font;
    uint32_t plain;
    int32_t cw;
    uint32_t sig;      // the colours it was last drawn with: a name is only redrawn when they change
    bool glitch;       // the glitch style: sig is its glitch_state()
    uint32_t seed;     // so two glitching names do not twitch together
};
constexpr int32_t kGlitchRoom = 8;     // how far outside its box a glitching name or badge may draw
// the colour for a name whose plain colour is `plain`: on a light background (plain is dark) a pale one is darkened
uint32_t on_ground(uint32_t c, uint32_t plain) {
    const int l = luma(c);
    return luma(plain) < 110 && l > 150 ? scale_rgb(c, 150.0f / l) : c;
}
// A name in the middle of a burst: slices of it, each drawn aside by its own amount, a magenta
// copy to one side and a cyan one to the other showing at the letters' edges.
void glitch_name(lv_layer_t* l, const NameData& d, const lv_area_t& a) {
    const GlitchFrame g = glitch_frame(d.sig);
    const int32_t h = d.font->line_height;
    const uint32_t mag = on_ground(kMagenta, d.plain), cyan = on_ground(kCyan, d.plain);
    const lv_area_t keep = l->_clip_area;
    for (int j = 0; j < g.n; ++j) {
        if (j == g.gone) continue;
        lv_area_t c = keep;
        c.y1 = std::max(keep.y1, a.y1 + h * g.cut[j] / 16);
        c.y2 = std::min(keep.y2, a.y1 + h * g.cut[j + 1] / 16 - 1);
        if (c.y1 > c.y2) continue;
        l->_clip_area = c;
        const int32_t x = a.x1 + g.dx[j];
        if (g.tint[j] & 1) nt_text(l, d.font, g.split > 0 ? mag : cyan, d.text.c_str(), x - 1, a.y1);
        if (g.tint[j] & 2) nt_text(l, d.font, g.split > 0 ? cyan : mag, d.text.c_str(), x + 1, a.y1);
        if (j == g.twin)                             // its ghost, in colour: a second white copy would blot the letters out
            nt_text(l, d.font, g.twin_dx < g.dx[j] ? (g.split > 0 ? mag : cyan) : (g.split > 0 ? cyan : mag), d.text.c_str(), a.x1 + g.twin_dx, a.y1);
        nt_text(l, d.font, d.plain, d.text.c_str(), x, a.y1);
    }
    l->_clip_area = keep;
    if (g.line >= 0) nt_box(l, a.x1 - 3, a.y1 + h * g.line / 16, static_cast<int32_t>(d.text.size()) * d.cw + 6, g.line_h, d.plain);
}
uint32_t name_sig(const NameData& d) {
    if (d.glitch) return glitch_state(d.seed, fx_ms());
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < d.text.size(); ++i) h = (h ^ letter_color(d.style, static_cast<int>(i), d.plain)) * 16777619u;
    return h;
}
std::vector<lv_obj_t*> g_moving_names;   // the names on screen whose colours flow: redrawn every tick

lv_obj_t* name_obj(lv_obj_t* parent, const std::string& text, const lv_font_t* font, const std::string& style, uint32_t plain, int32_t x, int32_t y) {
    lv_obj_t* o = plain_obj_for_name(parent);
    auto* d = new NameData{text, style, font, plain, static_cast<int32_t>(lv_font_get_glyph_width(font, 'M', 0)), 0, style == "glitch", 0};
    for (char c : text) d->seed = (d->seed ^ static_cast<unsigned char>(c)) * 16777619u;
    d->seed = cheap_hash(d->seed + 2166136261u, static_cast<uint32_t>(x * 131 + y));
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, d->cw * static_cast<int32_t>(text.size()) + 1, font->line_height);
    lv_obj_set_user_data(o, d);
    lv_obj_add_event_cb(o, [](lv_event_t* e) {
        auto* self = static_cast<lv_obj_t*>(lv_event_get_target(e));
        auto* d = static_cast<NameData*>(lv_obj_get_user_data(self));
        lv_layer_t* l = lv_event_get_layer(e);
        lv_area_t a;
        lv_obj_get_coords(self, &a);
        if (d->glitch && d->sig) { glitch_name(l, *d, a); return; }      // a burst; calm, it is drawn like any name
        char one[2] = {0, 0};
        for (size_t i = 0; i < d->text.size(); ++i) {
            if (d->text[i] == ' ') continue;
            one[0] = d->text[i];
            nt_text(l, d->font, letter_color(d->style, static_cast<int>(i), d->plain), one, a.x1 + static_cast<int32_t>(i) * d->cw, a.y1);
        }
    }, LV_EVENT_DRAW_MAIN, nullptr);
    lv_obj_add_event_cb(o, [](lv_event_t* e) {
        auto* self = static_cast<lv_obj_t*>(lv_event_get_target(e));
        g_moving_names.erase(std::remove(g_moving_names.begin(), g_moving_names.end(), self), g_moving_names.end());
        delete static_cast<NameData*>(lv_obj_get_user_data(self));
    }, LV_EVENT_DELETE, nullptr);
    if (d->glitch) {                                 // its slices are drawn a few pixels aside: room for that
        lv_obj_add_event_cb(o, [](lv_event_t* e) { lv_event_set_ext_draw_size(e, kGlitchRoom); }, LV_EVENT_REFR_EXT_DRAW_SIZE, nullptr);
        lv_obj_refresh_ext_draw_size(o);
    }
    if (name_moves(style)) g_moving_names.push_back(o);
    return o;
}
// called every tick: the names whose colours have moved on are drawn again
void tick_names() {
    for (lv_obj_t* o : g_moving_names) {
        auto* d = static_cast<NameData*>(lv_obj_get_user_data(o));
        const uint32_t sig = name_sig(*d);
        if (sig == d->sig) continue;
        d->sig = sig;
        lv_obj_invalidate(o);
    }
}
int32_t name_width(lv_obj_t* o) {
    const auto* d = static_cast<NameData*>(lv_obj_get_user_data(o));
    return static_cast<int32_t>(d->text.size()) * d->cw;
}

// ---- tags: the small badges after a name. Pixel letters on a coloured block.
//   KS    Kickstarter backer, green and white        ZERO  the same backer's other choice, blue and white
//   DEV   the developer                              TEST  a tester (both given by the owner, or by a code)
const char* const kGlyph[][7] = {
    {"10001", "10010", "10100", "11000", "10100", "10010", "10001"},   // K
    {"01111", "10000", "10000", "01110", "00001", "00001", "11110"},   // S
    {"11111", "00001", "00010", "00100", "01000", "10000", "11111"},   // Z
    {"11111", "10000", "10000", "11110", "10000", "10000", "11111"},   // E
    {"11110", "10001", "10001", "11110", "10100", "10010", "10001"},   // R
    {"01110", "10001", "10001", "10001", "10001", "10001", "01110"},   // O
    {"11110", "10001", "10001", "10001", "10001", "10001", "11110"},   // D
    {"10001", "10001", "10001", "10001", "01010", "01010", "00100"},   // V
    {"11111", "00100", "00100", "00100", "00100", "00100", "00100"},   // T
    {"01110", "00100", "00100", "00100", "00100", "00100", "01110"},   // I
    {"10001", "11011", "10101", "10101", "10001", "10001", "10001"},   // M
    {"10001", "10001", "01010", "00100", "01010", "10001", "10001"},   // X
    {"01110", "10001", "10000", "10111", "10001", "10001", "01110"},   // G
    {"10001", "11001", "10101", "10011", "10001", "10001", "10001"},   // N
    {"01110", "10001", "10001", "11111", "10001", "10001", "10001"},   // A
    {"11110", "10001", "10001", "11110", "10000", "10000", "10000"},   // P
    {"01110", "10001", "10000", "10000", "10000", "10001", "01110"},   // C
    {"10001", "10001", "10001", "10101", "10101", "11011", "10001"},   // W
};
int glyph_of(char c) {
    static const char* order = "KSZERODVTIMXGNAPCW";
    const char* at = std::strchr(order, c);
    return at ? static_cast<int>(at - order) : -1;
}
// pixel text: `px` screen pixels per dot. `row_dx`: each of the 7 rows drawn that far aside
// (kRowGone: not at all), for a glitching badge.
constexpr int32_t kRowGone = INT32_MIN;
void pixel_text(lv_layer_t* l, const char* text, int32_t x, int32_t y, int32_t px, uint32_t col, int32_t gap = 1, const int32_t* row_dx = nullptr) {
    for (const char* c = text; *c; ++c) {
        const int g = glyph_of(*c);
        if (g >= 0)
            for (int r = 0; r < 7; ++r) {
                const int32_t dx = row_dx ? row_dx[r] : 0;
                if (dx == kRowGone) continue;
                for (int k = 0; k < 5; ++k) {          // one box per run of dots, not per dot
                    if (kGlyph[g][r][k] != '1') continue;
                    int e = k;
                    while (e + 1 < 5 && kGlyph[g][r][e + 1] == '1') ++e;
                    nt_box(l, x + dx + k * px, y + r * px, (e - k + 1) * px, px, col);
                    k = e;
                }
            }
        x += (5 + gap) * px;
    }
}
// "ZERO" above the IMX block, laid out as on the launcher's icon: the four letters spread over
// the block's whole width, about a quarter of the block's height tall.
void zero_over(lv_layer_t* l, int32_t block_x, int32_t block_y, int32_t block_w, int32_t block_h, uint32_t col) {
    // wide, heavy letters: each dot is twice as wide as it is tall, as the icon's bold face reads
    const int32_t py = std::max<int32_t>(1, (block_h * 27 / 100 + 3) / 7), pxw = py * 2;
    const int32_t gap = (block_w - 4 * 5 * pxw) / 3;
    const int32_t y = block_y - block_h * 25 / 100 - 7 * py;
    const char* z = "ZERO";
    for (int i = 0; i < 4; ++i) {
        const int g = glyph_of(z[i]);
        for (int r = 0; r < 7; ++r)
            for (int k = 0; k < 5; ++k)
                if (kGlyph[g][r][k] == '1') nt_box(l, block_x + i * (5 * pxw + gap) + k * pxw, y + r * py, pxw, py, col);
    }
}
// the whole mark: ZERO over a white block with IMX cut out of it
void draw_mark(lv_layer_t* l, int32_t x, int32_t y, int32_t w, int32_t h) {
    zero_over(l, x, y, w, h, kWhite);
    nt_box(l, x, y, w, h, kWhite, h * 22 / 100);
    const int32_t px = std::max<int32_t>(1, h * 70 / 100 / 7);
    pixel_text(l, "IMX", x + (w - (3 * 5 * px + 2 * px)) / 2, y + (h - 7 * px) / 2, px, kBg, 1);
}

struct TagLook { const char* id; const char* text; uint32_t bg, fg; };
const TagLook kTags[] = {{"dev", "DEV", 0xff3b6b, 0xffffff}, {"tester", "TEST", 0xffb020, 0x000000},
                         {"seeker", "SEEK", 0xa06bff, 0xffffff},
                         {"ks", "KS", kGreen, 0xffffff}, {"zero", "ZERO", kBlue, 0xffffff},
                         // v1.5: the ones the server gives by itself
                         {"og", "OG", 0xffffff, 0x000000}, {"snap", "SNAP", 0xff7a1a, 0x000000},
                         {"pro", "PRO", 0xe040fb, 0xffffff}, {"star", "STAR", 0xffd21f, 0x000000},
                         {"crew", "CREW", 0x19c8ff, 0x000000},
                         // v1.6: daily-drop badges (colours as the server's DROP_INFO)
                         {"pixel", "PIXEL", 0x8fd3ff, 0x000000}, {"byte", "BYTE", 0x7fb2ff, 0x000000},
                         {"ping", "PING", 0x6fe0d0, 0x000000}, {"pi", "PI", 0xc51a4a, 0xffffff},
                         {"mesh", "MESH", 0x67ea94, 0x000000}, {"cipher", "CIPHER", 0xa98bff, 0x000000},
                         {"ghost", "GHOST", 0xc9c9e8, 0x000000}, {"tdeck", "T-DECK", 0x1c1c1c, 0xffffff},
                         {"cardputer", "CARDPUTER", 0x9aa0a6, 0x000000}, {"flipper", "FLIPPER", 0xff8200, 0x000000},
                         {"highboy", "HIGHBOY", 0x9b4dff, 0xffffff}, {"kode", "KODE", 0xd8d2c4, 0x000000},
                         {"void", "VOID", 0x000000, 0xffffff}, {"zeroday", "0DAY", 0xff2b2b, 0xffffff},
                         {"root", "ROOT", 0xffd34d, 0x000000},
                         // v1.7
                         {"wifi", "WIFI", 0x5fb8ff, 0x000000}, {"solder", "SOLDER", 0xc0c8d0, 0x000000},
                         {"led", "LED", 0xff6b6b, 0x000000}, {"batt", "BATT", 0x7dff8a, 0x000000},
                         {"term", "TERM", 0x9dffb0, 0x000000}, {"shutter", "SHUTTER", 0xd0d6e0, 0x000000},
                         {"qr", "QR", 0xe8e8e8, 0x000000}, {"sd", "SD", 0x6aa8ff, 0x000000},
                         {"key", "KEY", 0xf0e6d2, 0x000000}, {"antenna", "ANTENNA", 0x8ad0ff, 0x000000},
                         {"crt", "CRT", 0x7fe3c0, 0x000000}, {"night", "NIGHT", 0xb9c4ff, 0x000000},
                         {"glitch", "GLITCH", 0xff4fd8, 0x000000}, {"laser", "LASER", 0xff3b5c, 0xffffff},
                         {"sdr", "SDR", 0x4dd0ff, 0x000000}, {"cyberdeck", "CYBERDECK", 0xffb347, 0x000000},
                         {"panic", "PANIC", 0xff5a3c, 0xffffff}, {"brick", "BRICK", 0xc8553d, 0xffffff},
                         {"sudo", "SUDO", 0xffe680, 0x000000}};
const char* const kDropIds[] = {"pixel", "byte", "ping", "pi", "mesh", "cipher", "ghost", "tdeck", "cardputer",
                                "flipper", "highboy", "kode", "void", "zeroday", "root",
                                "wifi", "solder", "led", "batt", "term", "shutter", "qr", "sd", "key", "antenna", "crt",
                                "night", "glitch", "laser", "sdr", "cyberdeck", "panic", "brick", "sudo"};
bool is_drop(const std::string& id) {
    for (const char* d : kDropIds) if (id == d) return true;
    return false;
}
// the tier colours (frames and the reveal glow), CS-style
uint32_t tier_color(const std::string& t) {
    if (t == "purple") return 0x8847ff;
    if (t == "pink") return 0xd32ce6;
    if (t == "red") return 0xeb4b4b;
    if (t == "gold") return 0xffc928;
    return 0x4b69ff;
}
const char* drop_tier_of(const std::string& id) {
    static const char* const blue[] = {"pixel", "byte", "ping", "pi", "mesh", "wifi", "solder", "led", "batt", "term",
                                       "shutter", "qr", "sd", "key", "antenna", "crt", "night"};
    static const char* const purple[] = {"cipher", "ghost", "tdeck", "cardputer", "glitch", "laser", "sdr"};
    static const char* const pink[] = {"flipper", "highboy", "kode", "void", "cyberdeck"};
    static const char* const red[] = {"zeroday", "panic", "brick"};
    static const char* const gold[] = {"root", "sudo"};
    for (const char* x : blue) if (id == x) return "blue";
    for (const char* x : purple) if (id == x) return "purple";
    for (const char* x : pink) if (id == x) return "pink";
    for (const char* x : red) if (id == x) return "red";
    for (const char* x : gold) if (id == x) return "gold";
    return "";
}
const TagLook* tag_look(const std::string& id) {
    for (const auto& t : kTags) if (id == t.id) return &t;
    return nullptr;
}
bool is_drop(const std::string& id);
// v1.6: a drop badge is a 16x12 animated pixel icon instead of text
int32_t tag_width(const TagLook& t) { return is_drop(t.id) ? 16 : static_cast<int32_t>(std::strlen(t.text)) * 6 - 1 + 6; }

// ---- v1.5 badge effects (API.md). One effect per person, on every badge beside their name.
enum Fx : uint8_t { FxNone, FxShine, FxPulse, FxGold, FxGlitch, FxHolo, FxCount };
const char* const kFxId[FxCount] = {"", "shine", "pulse", "gold", "glitch", "holo"};
const char* const kFxName[FxCount] = {"None", "Shine", "Pulse", "Gold", "Glitch", "Holographic"};
Fx fx_of(const std::string& id) {
    for (int i = 1; i < FxCount; ++i) if (id == kFxId[i]) return static_cast<Fx>(i);
    return FxNone;                                   // an effect this app does not know: none
}

struct TagData {
    const TagLook* t;
    Fx fx;
    bool dim;          // not earned yet: greyed, never animated
    int32_t state;     // what was last drawn (see tag_state): a badge is only redrawn when this changes
    uint32_t seed;     // so two glitching badges do not twitch together
};
std::vector<lv_obj_t*> g_fx_tags;      // the badges on screen that have an effect

float pulse_wave(double t) { return 0.5f + 0.5f * std::sin(static_cast<float>(std::fmod(t, 1.2) / 1.2 * 6.283185307)); }

// The moment of the effect, as a number that changes exactly when the picture does.
int32_t tag_state(const TagData& d, double t) {
    if (is_drop(d.t->id)) return d.dim ? 0 : static_cast<int32_t>(t * 12.5);   // icons: a new frame every 80 ms
    switch (d.fx) {
        case FxShine: {                              // 0.5 s of glint every 2.5 s; still for the other 2 s
            const double ph = std::fmod(t, 2.5);
            return ph < 0.5 ? 1 + static_cast<int32_t>(ph * 80) : 0;
        }
        // the flowing ones take a new step every 120 ms (every second tick): half the drawing, and
        // on a badge this small it looks the same
        case FxPulse: return static_cast<int32_t>(pulse_wave(t) * 10);
        case FxGold:
        case FxHolo: return static_cast<int32_t>(std::fmod(t, 1000.0) * 1000 / 120);
        case FxGlitch: return static_cast<int32_t>(glitch_state(d.seed, fx_ms()));   // 0 calm, else the burst's frame
        default: return 0;
    }
}

void tag_box(lv_layer_t* l, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t bg, int32_t radius, int32_t edge_w, uint32_t edge) {
    lv_draw_rect_dsc_t r;
    lv_draw_rect_dsc_init(&r);
    r.bg_color = C(bg);
    r.radius = radius;
    if (edge_w) { r.border_color = C(edge); r.border_width = edge_w; }
    const lv_area_t a{x, y, x + w - 1, y + h - 1};
    lv_draw_rect(l, &r, &a);
}
// the badge's rounded shape, only between columns x0 and x1 (so a band of it can have another colour)
void tag_band(lv_layer_t* l, int32_t x, int32_t y, int32_t w, int32_t h, int32_t radius, int32_t x0, int32_t x1, uint32_t col) {
    x0 = std::max(x0, x);
    x1 = std::min(x1, x + w - 1);
    if (x0 > x1) return;
    if (x0 >= x + radius && x1 < x + w - radius) { nt_box(l, x0, y, x1 - x0 + 1, h, col); return; }   // no corner in it
    const lv_area_t keep = l->_clip_area;
    lv_area_t c = keep;
    c.x1 = std::max(keep.x1, x0);
    c.x2 = std::min(keep.x2, x1);
    if (c.x1 <= c.x2) { l->_clip_area = c; nt_box(l, x, y, w, h, col, radius); }
    l->_clip_area = keep;
}

// A badge in the middle of a burst (see glitch_state): slices of it (the block and its letters
// together) drawn aside, magenta showing at one edge of each and cyan at the other. The cuts fall
// between the badge's 11 rows, so a row of the pixel letters is never split.
void glitch_tag(lv_layer_t* l, const TagLook& t, int32_t x, int32_t y, int32_t k, uint32_t bg, uint32_t fg, int32_t edge_w, uint32_t edge,
                const GlitchFrame& g) {
    const int32_t w = tag_width(t) * k, h = 11 * k, rad = 3 * k;
    int32_t row_dx[11] = {};
    const lv_area_t keep = l->_clip_area;
    for (int j = 0; j < g.n; ++j) {
        const int r0 = (g.cut[j] * 11 + 8) / 16, r1 = (g.cut[j + 1] * 11 + 8) / 16;
        const int32_t dx = std::max(-2, std::min(2, g.dx[j])) * k;      // a badge's letters are 5 dots wide: 2 at most
        for (int r = r0; r < r1; ++r) row_dx[r] = j == g.gone ? kRowGone : dx;
        if (j == g.gone || r1 <= r0) continue;
        lv_area_t c = keep;
        c.y1 = std::max(keep.y1, y + r0 * k);
        c.y2 = std::min(keep.y2, y + r1 * k - 1);
        if (c.y1 > c.y2) continue;
        l->_clip_area = c;
        nt_box(l, x + dx - g.split * k, y, w, h, kMagenta, rad);
        nt_box(l, x + dx + g.split * k, y, w, h, kCyan, rad);
        if (j == g.twin) tag_box(l, x + std::max(-2, std::min(2, g.twin_dx)) * k, y, w, h, bg, rad, edge_w, edge);
        tag_box(l, x + dx, y, w, h, bg, rad, edge_w, edge);
    }
    l->_clip_area = keep;
    pixel_text(l, t.text, x + 3 * k, y + 2 * k, k, fg, 1, row_dx + 2);
    if (g.line >= 0) nt_box(l, x - 2 * k, y + g.line * 11 / 16 * k, w + 4 * k, k, 0xffffff);
}

void draw_tag(lv_layer_t* l, const TagData& d, int32_t x, int32_t y, int32_t k) {
    const TagLook& t = *d.t;
    const int32_t w = tag_width(t) * k, h = 11 * k, rad = 3 * k;
    uint32_t bg = t.bg, fg = t.fg;
    // a white badge gets a grey rim: it also stands on white blocks and on the white theme
    uint32_t edge = 0x8a8a8a;
    int32_t edge_w = luma(bg) > 235 ? k : 0;
    const double now = now_s();
    if (d.dim) {
        bg = mix(bg, 0x3a3a3a, 0.62f);
        fg = luma(t.fg) < 128 ? 0x0c0c0c : 0xb4b4b4;
        edge_w = 0;
    }
    switch (d.dim ? FxNone : d.fx) {
        case FxPulse: {
            const float f = 0.6f + 0.4f * pulse_wave(now);
            bg = scale_rgb(bg, f); fg = scale_rgb(fg, f); edge = scale_rgb(edge, f);
            break;
        }
        case FxGlitch:
            if (d.state) { glitch_tag(l, t, x, y, k, bg, fg, edge_w, edge, glitch_frame(static_cast<uint32_t>(d.state))); return; }
            break;
        case FxHolo: {
            // a slowly morphing colour field, not stripes: three waves in different directions and at
            // different speeds (one of them bending over time) add up to the hue, so blobs of colour
            // drift, merge and split and the picture never repeats. Cells of 2 x 2 badge pixels.
            const double tt = now + (d.seed % 997) * 0.37;      // two badges never move in step
            const int32_t cell = 2 * k;
            for (int32_t sy = 0; sy < h; sy += cell) {
                const double py = sy / k;
                for (int32_t sx = 0; sx < w; sx += cell) {
                    const double px = sx / k;
                    const double bend = std::sin(tt * 0.31) * 2.2;
                    const double v = std::sin(px * 0.33 + tt * 1.10)
                                   + std::sin(py * 0.55 - tt * 0.80 + px * 0.12)
                                   + std::sin((px + py) * 0.21 + tt * 0.57 + bend)
                                   + 0.6 * std::sin(std::hypot(px - 8 - 6 * std::sin(tt * 0.43), py - 5) * 0.5 - tt * 1.4);
                    const int hue = static_cast<int>(std::fmod(tt * 25 + v * 70 + 3600, 360.0));
                    const int sat = 50 + static_cast<int>(12 * std::sin(v * 1.7 + tt));
                    const uint32_t col = rgb_of(lv_color_hsv_to_rgb(static_cast<uint16_t>(hue), static_cast<uint8_t>(sat), 100));
                    const int32_t cx = x + sx, cy = y + sy, cw = std::min(cell, w - sx), ch = std::min(cell, h - sy);
                    const bool corner = (sx < rad || sx + cw > w - rad) && (sy < rad || sy + ch > h - rad);
                    if (!corner) { nt_box(l, cx, cy, cw, ch, col); continue; }
                    const lv_area_t keep = l->_clip_area;
                    lv_area_t c{std::max(keep.x1, cx), std::max(keep.y1, cy), std::min(keep.x2, cx + cw - 1), std::min(keep.y2, cy + ch - 1)};
                    if (c.x1 <= c.x2 && c.y1 <= c.y2) { l->_clip_area = c; nt_box(l, x, y, w, h, col, rad); }
                    l->_clip_area = keep;
                }
            }
            pixel_text(l, t.text, x + 3 * k, y + 2 * k, k, 0x000000);
            return;
        }
        case FxGold: {
            // the background in bands 2 px wide, their colour flowing across; dark text reads on all of it
            const bool gold = d.fx == FxGold;
            for (int32_t sx = 0; sx < w; sx += 2 * k) {
                const int32_t px = sx / k;           // the same picture at any size
                const uint32_t col = gold ? ramp(kGoldRamp.stops, kGoldRamp.n, frac(now * kGoldRamp.speed - px * 0.01))
                                          : rgb_of(lv_color_hsv_to_rgb(static_cast<uint16_t>(
                                                static_cast<int32_t>(std::fmod(now, 360.0) * 111 + 360 * 4 - px * 4) % 360), 60, 100));
                tag_band(l, x, y, w, h, rad, x + sx, x + sx + 2 * k - 1, col);
            }
            pixel_text(l, t.text, x + 3 * k, y + 2 * k, k, gold ? 0x2a1a00 : 0x000000);
            return;
        }
        default: break;
    }
    tag_box(l, x, y, w, h, bg, rad, edge_w, edge);
    pixel_text(l, t.text, x + 3 * k, y + 2 * k, k, fg);
    if (!d.dim && d.fx == FxShine) {
        // the glint: a band a quarter of the badge wide crossing it in 0.5 s. Inside the band the
        // badge is white with black letters (grey on a badge that is white already), so the
        // text never disappears under it.
        const double ph = std::fmod(now, 2.5);
        if (ph < 0.5) {
            const int32_t gw = std::max<int32_t>(3 * k, w / 4);
            const int32_t gx = x - gw + static_cast<int32_t>((w + gw) * (ph / 0.5));
            const lv_area_t keep = l->_clip_area;
            lv_area_t c = keep;
            c.x1 = std::max(keep.x1, std::max(gx, x));
            c.x2 = std::min(keep.x2, std::min(gx + gw - 1, x + w - 1));
            if (c.x1 <= c.x2) {
                l->_clip_area = c;
                nt_box(l, x, y, w, h, luma(t.bg) > 235 ? 0xb4b4b4 : 0xffffff, rad);
                pixel_text(l, t.text, x + 3 * k, y + 2 * k, k, 0x000000);
            }
            l->_clip_area = keep;
        }
    }
}

// v1.6: the drop badges' pixel icons, drawn into a layer (s = screen pixels per icon pixel)
// Each icon is painted into its own small picture (one per badge, size and background, reused), then
// drawn as one image: a pixel per draw call was far too slow (hundreds of rectangles a frame).
void icon_fill(void* u, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t c) {
    auto* b = static_cast<lv_draw_buf_t*>(u);
    const uint32_t stride = b->header.stride;
    for (int32_t j = 0; j < h; ++j) {
        auto* row = reinterpret_cast<uint32_t*>(b->data + static_cast<size_t>(y + j) * stride);
        for (int32_t i = 0; i < w; ++i) row[x + i] = (c & IconPainter::kClear) ? 0u : 0xff000000u | c;
    }
}
struct IconPic { lv_draw_buf_t* buf{nullptr}; long painted{-1}; };
std::map<std::string, IconPic> g_icon_pics;
// bg: a colour to paint behind the icon; IconPainter::kClear (the default) leaves it see-through
void draw_icon(lv_layer_t* l, const std::string& id, int32_t x, int32_t y, int32_t s, double t_ms, uint32_t bg = IconPainter::kClear) {
    char key[64];
    std::snprintf(key, sizeof key, "%s/%d/%06x", id.c_str(), static_cast<int>(s), static_cast<unsigned>(bg));
    IconPic& pic = g_icon_pics[key];
    if (!pic.buf) pic.buf = lv_draw_buf_create(static_cast<uint32_t>(16 * s), static_cast<uint32_t>(12 * s), LV_COLOR_FORMAT_ARGB8888, 0);
    if (!pic.buf) return;
    const long frame = static_cast<long>(t_ms / 40.0);            // paint again only when the frame moved on
    if (frame != pic.painted) {
        pic.painted = frame;
        icon_fill(pic.buf, 0, 0, 16 * s, 12 * s, bg);
        IconPainter P{icon_fill, pic.buf, 0, 0, s};
        draw_drop_icon(P, id, t_ms);
    }
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = pic.buf;
    const lv_area_t a{x, y, x + 16 * s - 1, y + 12 * s - 1};
    lv_draw_image(l, &d, &a);
}

// v1.6: drop badges above the blue tier always move with their tier's own effect, whatever the wearer chose
Fx tier_fx(const std::string& id) {
    const std::string t = drop_tier_of(id);
    return t == "purple" ? FxShine : t == "pink" ? FxPulse : t == "red" ? FxGlitch : t == "gold" ? FxGold : FxNone;
}

lv_obj_t* tag_obj(lv_obj_t* parent, const TagLook& t, int32_t x, int32_t y, Fx fx = FxNone, bool dim = false) {
    if (is_drop(t.id)) {                             // an animated pixel icon, 16x12 (one row taller than a text badge)
        lv_obj_t* o = plain(parent);
        lv_obj_set_pos(o, x, y - 1);
        lv_obj_set_size(o, 16, 12);
        auto* d = new TagData{&t, dim ? FxNone : FxShine, dim, 0, 0};
        lv_obj_set_user_data(o, d);
        lv_obj_add_event_cb(o, [](lv_event_t* e) {
            auto* self = static_cast<lv_obj_t*>(lv_event_get_target(e));
            lv_area_t a;
            lv_obj_get_coords(self, &a);
            const auto* td = static_cast<const TagData*>(lv_obj_get_user_data(self));
            const int32_t s = std::max<int32_t>(1, (a.y2 - a.y1 + 1) / 12);
            draw_icon(lv_event_get_layer(e), td->t->id, a.x1, a.y1, s, td->dim ? 0.0 : now_s() * 1000.0);
        }, LV_EVENT_DRAW_MAIN, nullptr);
        lv_obj_add_event_cb(o, [](lv_event_t* e) {
            auto* self = static_cast<lv_obj_t*>(lv_event_get_target(e));
            g_fx_tags.erase(std::remove(g_fx_tags.begin(), g_fx_tags.end(), self), g_fx_tags.end());
            delete static_cast<TagData*>(lv_obj_get_user_data(self));
        }, LV_EVENT_DELETE, nullptr);
        if (!dim) g_fx_tags.push_back(o);
        return o;
    }
    if (!dim) { const Fx own = tier_fx(t.id); if (own != FxNone) fx = own; }
    lv_obj_t* o = plain(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, tag_width(t), 11);
    if (dim) fx = FxNone;
    auto* d = new TagData{&t, fx, dim, 0, cheap_hash(static_cast<uint32_t>(x * 131 + y), static_cast<uint32_t>(&t - kTags))};
    lv_obj_set_user_data(o, d);
    lv_obj_add_event_cb(o, [](lv_event_t* e) {
        auto* self = static_cast<lv_obj_t*>(lv_event_get_target(e));
        lv_area_t a;
        lv_obj_get_coords(self, &a);
        draw_tag(lv_event_get_layer(e), *static_cast<const TagData*>(lv_obj_get_user_data(self)), a.x1, a.y1,
                 std::max<int32_t>(1, (a.y2 - a.y1 + 1) / 11));
    }, LV_EVENT_DRAW_MAIN, nullptr);
    lv_obj_add_event_cb(o, [](lv_event_t* e) {
        auto* self = static_cast<lv_obj_t*>(lv_event_get_target(e));
        g_fx_tags.erase(std::remove(g_fx_tags.begin(), g_fx_tags.end(), self), g_fx_tags.end());
        delete static_cast<TagData*>(lv_obj_get_user_data(self));
    }, LV_EVENT_DELETE, nullptr);
    if (fx == FxGlitch) {                            // its slices are drawn a few pixels aside: room for that (twice the size too)
        lv_obj_add_event_cb(o, [](lv_event_t* e) { lv_event_set_ext_draw_size(e, kGlitchRoom + 2); }, LV_EVENT_REFR_EXT_DRAW_SIZE, nullptr);
        lv_obj_refresh_ext_draw_size(o);
    }
    if (fx != FxNone) g_fx_tags.push_back(o);
    return o;
}
// a still 16x12 pixel emoji (s = scale)
lv_obj_t* emoji_obj(lv_obj_t* parent, const char* id, int32_t x, int32_t y, int32_t s = 1) {
    lv_obj_t* o = plain(parent);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, 16 * s, 12 * s);
    lv_obj_set_user_data(o, const_cast<char*>(id));
    lv_obj_add_event_cb(o, [](lv_event_t* e) {
        auto* self = static_cast<lv_obj_t*>(lv_event_get_target(e));
        lv_area_t a;
        lv_obj_get_coords(self, &a);
        draw_icon(lv_event_get_layer(e), static_cast<const char*>(lv_obj_get_user_data(self)), a.x1, a.y1,
                  std::max<int32_t>(1, (a.y2 - a.y1 + 1) / 12), 0.0);
    }, LV_EVENT_DRAW_MAIN, nullptr);
    return o;
}
const char* const kReactIds[] = {"heart", "like", "laugh", "celebrate", "wow"};
const char* const kReactIcons[] = {"rx_heart", "rx_like", "rx_laugh", "rx_celebrate", "rx_wow"};
const char* react_icon(const std::string& r) {
    for (int i = 0; i < 5; ++i) if (r == kReactIds[i]) return kReactIcons[i];
    return nullptr;
}

// Called every tick. Nothing is rebuilt: a badge whose effect has moved on is marked to be drawn
// again (LVGL skips the ones that are off screen), and one that stands still costs a comparison.
void tick_tags() {
    if (g_fx_tags.empty()) return;
    const double t = now_s();
    for (lv_obj_t* o : g_fx_tags) {
        auto* d = static_cast<TagData*>(lv_obj_get_user_data(o));
        const int32_t st = tag_state(*d, t);
        if (st == d->state) continue;
        d->state = st;
        lv_obj_invalidate(o);
    }
}
// all of a person's tags in a row; returns where the row ends
int32_t tags_row(lv_obj_t* parent, const std::vector<std::string>& tags, int32_t x, int32_t y, const std::string& fx = std::string()) {
    const Fx f = fx_of(fx);
    for (const auto& id : tags) {
        const TagLook* t = tag_look(id);
        if (!t) continue;
        tag_obj(parent, *t, x, y, f);
        x += tag_width(*t) + 3;
    }
    return x;
}
std::vector<std::string> tags_from(const velvet::J& o) {
    std::vector<std::string> v;
    for (const auto& t : o["tags"].a) v.push_back(t.s);
    if (v.empty() && !o["badge"].s.empty()) v.push_back("ks");   // a server from before tags
    return v;
}

const char* unit_words(const std::string& device) {
    return device == "KS Black" ? "Kickstarter Black" : device == "KS Grey" ? "Kickstarter Grey" : device == "KS" ? "Kickstarter edition"
           : device == "CardputerZero" ? "CardputerZero" : "";
}

// "3m", "2h", "5d", or the date for older photos
std::string ago(long created) {
    const long now = static_cast<long>(std::time(nullptr)), d = now - created;
    char b[24];
    if (created <= 0 || now < 1700000000) return "";        // no clock: say nothing
    if (d < 60) return "now";
    if (d < 3600) std::snprintf(b, sizeof b, "%ldm", d / 60);
    else if (d < 86400) std::snprintf(b, sizeof b, "%ldh", d / 3600);
    else if (d < 86400 * 30) std::snprintf(b, sizeof b, "%ldd", d / 86400);
    else { const std::time_t t = created; std::strftime(b, sizeof b, "%Y-%m-%d", std::localtime(&t)); }
    return b;
}
constexpr int kGridCols = 3, kGridRows = 2, kGridPage = kGridCols * kGridRows, kTW = 100, kTH = 62;

// ---- v1.3
constexpr int kChatCols = 34, kChatLine = 14, kChatView = 130, kChatGap = 3, kChatStep = 42;
constexpr int kSendingId = 2000000000;   // stand-in ids of messages still being sent (above any real one)
constexpr int kConfirmBlock = 3;                      // confirm_what_ (2 is the feed's delete)
constexpr int kConfirmLeave = 4;                      // TAB twice in a group: leave it
constexpr uint32_t kReportRed = 0xe5263a, kReportTint = 0xffd3d8;
constexpr int kReportH = 114, kReportRows = 5;
const char* const kReasons[] = {"Not from a CardputerZero", "Nudity or sexual", "Gore or shocking", "Someone who didn't agree",
                                "Harassment or hate", "Personal details", "Spam or advert", "Something else"};
constexpr int kReasonCount = 8;
const char* const kNoV13 = "This server can't do that yet";

bool is_tab(uint32_t k) { return k == '\t' || k == LV_KEY_NEXT; }

bool all_of_set(const std::string& s, const char* set) {
    for (char c : s) if (!std::strchr(set, c)) return false;
    return true;
}
// the id inside "imx:login:<20 hex>", or ""
std::string login_code(const std::string& text) {
    // v1.9: a new CardputerZero's code, "<site>/#/a/<CODE>" (the same QR a phone's camera opens)
    const size_t a = text.find("/#/a/");
    if (a != std::string::npos && text.rfind("http", 0) == 0) {
        const std::string c = text.substr(a + 5);
        return c.size() == 8 && all_of_set(c, "23456789ABCDEFGHJKMNPQRSTVWXYZ") ? c : std::string();
    }
    if (text.rfind("imx:login:", 0) != 0) return {};
    const std::string id = text.substr(10);
    return id.size() == 20 && all_of_set(id, "0123456789abcdef") ? id : std::string();
}
// the handle inside "imx:user:<handle>", or ""
std::string user_code(const std::string& text) {
    if (text.rfind("imx:user:", 0) != 0) return {};
    const std::string h = text.substr(9);
    return h.size() >= 3 && h.size() <= kMaxHandle && all_of_set(h, "abcdefghijklmnopqrstuvwxyz0123456789_") ? h : std::string();
}

// Four corner marks around a box: white with a black edge, so they show on any scene.
void corner_marks(lv_obj_t* parent, int32_t x, int32_t y, int32_t w, int32_t h) {
    const int32_t L = 16, T = 2;
    for (int i = 0; i < 4; ++i) {
        const bool right = i % 2, bottom = i / 2;
        const int32_t cx = right ? x + w - L : x, cy = bottom ? y + h - L : y;
        for (int pass = 0; pass < 2; ++pass) {
            const int32_t d = pass == 0 ? 1 : 0;
            const uint32_t col = pass == 0 ? 0x000000 : 0xffffff;
            pill(parent, cx + d, (bottom ? cy + L - T : cy) + d, L, T, col, 0);
            pill(parent, (right ? cx + L - T : cx) + d, cy + d, T, L, col, 0);
        }
    }
}

std::string capital(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

// ---- the Name style list. `pick`: 0 it is set at once, 1 one colour is picked first, 2 two
// colours, 3 the pulse's colour. The last three rows are for Kickstarter backers.
struct StyleRow { const char* name; const char* look; int pick; const char* said; };
const StyleRow kStyles[] = {
    {"Plain", "plain", 0, "Your name is plain again"},
    {"My own colour", "c:ff8a3c", 1, ""},
    {"Fire", "fire", 0, "Your name burns"},
    {"Ice", "ice", 0, "Your name is ice"},
    {"Neon", "neon", 0, "Your name is neon"},
    {"Gold", "gold", 0, "Your name is gold"},
    {"Matrix", "matrix", 0, "Your name runs like the matrix"},
    {"Sunset", "sunset", 0, "Your name is a sunset"},
    {"Glitch", "glitch", 0, "Your name glitches"},
    {"Pulse", "pulse:ff8a3c", 3, ""},
    {"Fade between two", "c:ff8a3c-3cb8ff", 2, ""},
    {"Holographic", "holo", 0, "Your name is holographic"},
    {"Kickstarter green", "green", 0, "Your name is green"},
};
constexpr int kStyleCount = 13, kStyleOpen = 10, kStyleRows = 5, kStyleOwn = 1, kStylePulse = 9, kStyleFade = 10;
// which row a style is (plain for one this app does not know)
int style_row(const std::string& st) {
    uint32_t c = 0;
    if (st.size() == 8 && st.compare(0, 2, "c:") == 0) return kStyleOwn;
    if (st.size() == 15 && st.compare(0, 2, "c:") == 0) return kStyleFade;
    if (pulse_color(st, c)) return kStylePulse;
    for (int i = 0; i < kStyleCount; ++i) if (st == kStyles[i].look) return i;
    return 0;
}

// what earns each of the badges the server gives by itself: once it is mine, and before
std::string badge_what(const std::string& id, bool mine) {
    if (id == "dev") return "Developer";
    if (id == "tester") return "Tester";
    if (id == "seeker") return "Found the hidden page";
    if (id == "ks" || id == "zero") return "Kickstarter backer";
    if (id == "og") return mine ? "One of the first 100" : "For the first 100 accounts";
    if (id == "snap") return mine ? "10 live photos" : "Post 10 photos";
    if (id == "pro") return mine ? "50 live photos" : "Post 50 photos";
    if (id == "star") return mine ? "50 likes on your photos" : "Get 50 likes in total";
    if (id == "crew") return mine ? "10 followers" : "Get 10 followers";
    if (is_drop(id)) {
        const std::string t = drop_tier_of(id);
        const TagLook* look = tag_look(id);
        return std::string(look ? look->text : id.c_str()) + "  *  Daily drop";   // e.g. "MESH  *  Daily drop"
    }
    return "";
}

}  // namespace

ImxUI::ImxUI(app::AssetManager&, QuitFn quit, void* quit_user) : quit_(quit), quit_user_(quit_user) {}

ImxUI::~ImxUI() {
    scanner_.reset();
    if (timer_) lv_timer_delete(timer_);
    if (shot_timer_) lv_timer_delete(shot_timer_);
    close_camera();
    drop_posts();
    if (zoom_src_) lv_draw_buf_destroy(zoom_src_);
    if (zoom_out_) lv_draw_buf_destroy(zoom_out_);
    if (cam_buf_) lv_draw_buf_destroy(cam_buf_);
}

void ImxUI::build() {
    f_.big = fnt(velvet_ter_b18);
    f_.mid = fnt(velvet_ter_b16);
    f_.small = fnt(velvet_ter_b14);
    root_ = lv_obj_create(nullptr);
    lv_obj_remove_style_all(root_);
    lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(root_, C(kBg), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    lv_screen_load(root_);
    api_ = make_api();
    {   // the look chosen last time
        const char* home = std::getenv("HOME");
        FILE* f = std::fopen((std::string(home ? home : "/tmp") + "/.config/zero-imx/theme").c_str(), "r");
        if (f) { white_ = std::fgetc(f) == 'w'; std::fclose(f); }
        palette(white_);
        lv_obj_set_style_bg_color(root_, C(kBg), 0);
    }
    kickstarter_ = has_kickstarter_compass();
    if (!kickstarter_ && api_->device() != "CardputerZero") api_->set_device("CardputerZero");   // the shop version: nothing to choose
    if (kickstarter_ && (api_->device() == "CardputerZero" || api_->device().empty())) api_->set_device("KS");
    sound_ = std::make_unique<velvet::Sound>();
    timer_ = lv_timer_create(tick_cb, 60, this);
    if (api_->signed_in()) {                 // the feed starts loading behind the splash
        sync_me();
        load_feed(false);
    }
    if (!std::getenv("IMX_NO_UPDATE")) api_->app_info();    // is there a newer version in the store?
    show(Scr::Splash);
    splash_until_ = lv_tick_get() + 1100;
}

// A QR code of `text` on a white card `side` px wide (as big as fits in it with a quiet edge).
lv_obj_t* ImxUI::qr_box(lv_obj_t* parent, const std::string& text, int32_t x, int32_t y, int32_t side) {
    static uint8_t code[imxqrcodegen_BUFFER_LEN_MAX], tmp[imxqrcodegen_BUFFER_LEN_MAX];
    qr_.clear();
    if (imxqrcodegen_encodeText(text.c_str(), tmp, code, imxqrcodegen_Ecc_LOW, 1, 40, imxqrcodegen_Mask_AUTO, true)) {
        const int n = imxqrcodegen_getSize(code);
        for (int yy = 0; yy < n; ++yy) {
            std::string row;
            for (int xx = 0; xx < n; ++xx) row += imxqrcodegen_getModule(code, xx, yy) ? '1' : '0';
            qr_.push_back(row);
        }
    }
    qr_obj_ = plain(parent);
    lv_obj_set_pos(qr_obj_, x, y);
    lv_obj_set_size(qr_obj_, side, side);
    lv_obj_add_event_cb(qr_obj_, [](lv_event_t* e) {
        auto* self = static_cast<ImxUI*>(lv_event_get_user_data(e));
        lv_layer_t* l = lv_event_get_layer(e);
        lv_area_t a;
        lv_obj_get_coords(self->qr_obj_, &a);
        const int32_t side = a.x2 - a.x1 + 1;
        nt_box(l, a.x1, a.y1, side, side, 0xffffff, 6);          // always black on white: phones read that best
        const int n = static_cast<int>(self->qr_.size());
        if (!n) return;
        const int32_t px = std::max<int32_t>(1, (side - 8) / n), o = (side - px * n) / 2;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x)
                if (self->qr_[y][x] == '1') nt_box(l, a.x1 + o + x * px, a.y1 + o + y * px, px, px, 0x000000);
    }, LV_EVENT_DRAW_MAIN, this);
    return qr_obj_;
}

// ---------------------------------------------------------------- screens

void ImxUI::chrome(const char* title) {
    text_pill(page_, title, f_.small, kWhite, kInk, 4, 4, 20, 10);
}

void ImxUI::hint_line(const std::vector<std::pair<const char*, const char*>>& items) {
    int32_t x = 316;
    for (auto it = items.rbegin(); it != items.rend(); ++it) {
        lv_obj_t* t = label(page_, it->second, f_.small, kGrey, 0, 152);
        x -= text_width(t);
        lv_obj_set_x(t, x);
        x -= 4;
        lv_obj_t* cap = text_pill(page_, it->first, f_.small, kWhite, kInk, 0, 151, 16, 5);
        lv_obj_update_layout(cap);
        x -= lv_obj_get_width(cap);
        lv_obj_set_x(cap, x);
        x -= 10;
    }
}

// ---- v1.6: the daily drop

void ImxUI::open_drop() {
    drop_state_ = 0;
    drop_loaded_ = false;
    show(Scr::Drop);
    api_->drop_info();
}

void ImxUI::drop_go() {
    if (api_->busy(Req::DropOpen)) return;
    if (drop_free_) api_->drop_open(false);
    else if (drop_bits_ >= drop_cost_) api_->drop_open(true);
    else {                                  // said on the case screen itself, where the price is (a toast covered the title)
        drop_warn_at_ = lv_tick_get() | 1;
        sound_->play(Sfx::Error);
        if (about_) lv_obj_invalidate(about_);
        return;
    }
    drop_state_ = 1;
    show(Scr::Drop);
}

// ---- the controls card (a key the feed doesn't use)

void ImxUI::open_help() {
    if (!help_) {
        help_ = pill(lv_layer_top(), 8, 8, 304, 154, kBg, 14);
        lv_obj_set_style_border_width(help_, 1, 0);
        lv_obj_set_style_border_color(help_, C(kFaint), 0);
        label(help_, "CONTROLS", f_.small, kWhite, 12, 8);
        lv_obj_t* hn = label(help_, "N never show again", f_.small, kFaint, 0, 8);
        lv_obj_set_x(hn, 304 - 12 - text_width(hn));
        static const char* const rows[][2] = {
            {"Z C", "Photos"}, {"X", "Details"}, {"OK", "Zoom"}, {"G", "Grid"}, {"U", "Their page"}, {"L", "Like"},
            {"K", "Comments"}, {"P", "Take a photo"}, {"M", "Menu"}, {"R", "Report"}, {"D", "Delete mine"}, {"ESC", "Hold: quit"}};
        for (int i = 0; i < 12; ++i) {
            const int32_t x = i % 2 ? 160 : 12, y = 28 + (i / 2) * 17;
            lv_obj_t* cap = text_pill(help_, rows[i][0], f_.small, kWhite, kInk, x, y, 16, 5);
            lv_obj_update_layout(cap);
            label(help_, rows[i][1], f_.small, kGrey, x + lv_obj_get_width(cap) + 6, y + 1);
        }
        // messages: the typing box first, UP / DOWN pick a message, OK on one reacts
        label(help_, "CHAT", f_.small, kWhite, 12, 132);
        static const char* const chat[][2] = {{"UP", "Pick"}, {"OK", "React"}, {"TAB", "Report"}};
        int32_t cx = 52;
        for (const auto& c : chat) {
            lv_obj_t* cap = text_pill(help_, c[0], f_.small, kWhite, kInk, cx, 131, 16, 5);
            lv_obj_update_layout(cap);
            lv_obj_t* l = label(help_, c[1], f_.small, kGrey, cx + lv_obj_get_width(cap) + 4, 132);
            cx += lv_obj_get_width(cap) + 4 + text_width(l) + 8;
        }
    }
    lv_obj_remove_flag(help_, LV_OBJ_FLAG_HIDDEN);
    help_open_ = true;
    sound_->play(Sfx::Open);
}

void ImxUI::close_help() {
    if (help_) lv_obj_add_flag(help_, LV_OBJ_FLAG_HIDDEN);
    help_open_ = false;
}

void ImxUI::toast(const std::string& text, uint32_t ms) {
    if (!toast_) {
        toast_ = pill(lv_layer_top(), 60, 4, 200, 20, kWhite, 10);
        toast_lbl_ = label(toast_, "", f_.small, kInk, 10, 3);
        lv_obj_set_style_text_align(toast_lbl_, LV_TEXT_ALIGN_CENTER, 0);
    }
    // one line, or two for a longer text (a new line in it splits it there)
    std::vector<std::string> lines = wrap(text, 36);
    std::string shown = lines.empty() ? std::string() : ascii(lines[0]);
    if (lines.size() > 1) shown += "\n" + fit(ascii(lines[1]), 36);
    lv_label_set_text(toast_lbl_, shown.c_str());
    const int32_t w = text_width(toast_lbl_) + 20;
    lv_obj_set_size(toast_, w, lines.size() > 1 ? 36 : 20);
    lv_obj_set_x(toast_, (320 - w) / 2);
    lv_obj_remove_flag(toast_, LV_OBJ_FLAG_HIDDEN);
    toast_until_ = lv_tick_get() + ms;
}

void ImxUI::show(Scr s) {
    if ((scr_ == Scr::Camera || scr_ == Scr::Scan) && s != scr_) close_camera();
    if (page_) lv_obj_delete(page_);
    feed_img_ = feed_bar_ = feed_who_ = feed_cap_ = feed_stats_ = feed_count_ = feed_msg_ = nullptr;
    zoom_img_ = zoom_info_ = com_box_ = entry_lbl_ = entry_note_ = cam_img_ = cam_msg_ = rules_box_ = menu_box_ = nullptr;
    cam_count_ = grid_box_ = cam_count_box_ = nullptr;
    feed_heart_ = feed_batt_ = about_ = nullptr;
    detail_ = nullptr;
    detail_open_ = false;
    list_box_ = feed_time_ = feed_badge_ = nullptr;
    qr_obj_ = nullptr;
    quit_bar_ = nullptr;
    chat_box_ = chat_head_ = chat_count_ = nullptr;
    report_ = nullptr;
    report_open_ = false;
    if (s == Scr::Feed) grid_ = false;
    if (s == Scr::Grid) grid_ = true;
    page_ = plain(root_);
    lv_obj_set_size(page_, 320, 170);
    scr_ = s;
    switch (s) {
        case Scr::Welcome: {
            // the mark: IMX, big, in a white block
            lv_obj_t* z = plain(page_);                     // the mark, as on the launcher's icon
            lv_obj_set_size(z, 320, 80);
            lv_obj_add_event_cb(z, [](lv_event_t* e) { draw_mark(lv_event_get_layer(e), 98, 30, 124, 46); }, LV_EVENT_DRAW_MAIN, nullptr);
            lv_obj_t* a = label(page_, "Photos from CardputerZero cameras", f_.small, kWhite, 0, 84);
            lv_obj_set_x(a, (320 - text_width(a)) / 2);
            lv_obj_t* b = label(page_, "Look around, or make a name to post,", f_.small, kGrey, 0, 104);
            lv_obj_set_x(b, (320 - text_width(b)) / 2);
            lv_obj_t* c = label(page_, "like and comment.", f_.small, kGrey, 0, 120);
            lv_obj_set_x(c, (320 - text_width(c)) / 2);
            hint_line({{"OK", "Join"}, {"S", "Sign in"}, {"ESC", "Just look"}});
            break;
        }
        case Scr::Rules:
            chrome("Rules");
            rules_box_ = plain(page_);
            lv_obj_set_pos(rules_box_, 0, 28);
            lv_obj_set_size(rules_box_, 320, 120);
            if (rules_.empty()) {
                rules_ = wrap(kBuiltinRules, kCols);
                api_->guidelines();
            }
            rules_top_ = 0;
            if (rules_agree_) hint_line({{"OK", "I agree"}, {"ESC", "Back"}});
            else hint_line({{"ESC", "Back"}});
            render_rules();
            break;
        case Scr::Handle:
            chrome(renaming_ ? "New name" : "Your name");
            label(page_, "Pick a name: 3 to 16 of a-z 0-9 _", f_.small, kGrey, 8, 34);
            label(page_, renaming_ ? "A name can be changed once a day." : "No real names needed. You can", f_.small, kFaint, 8, 92);
            label(page_, renaming_ ? "Your old one becomes free." : "change it later, once a day.", f_.small, kFaint, 8, 108);
            pill(page_, 4, 56, 312, 24, kDark, 8);
            entry_lbl_ = label(page_, "", f_.mid, kWhite, 12, 60);
            entry_note_ = label(page_, "", f_.small, kWhite, 8, 128);
            hint_line({{"OK", "Make it"}, {"ESC", "Back"}});
            render_entry();
            break;
        case Scr::Feed: {
            feed_img_ = lv_image_create(page_);
            lv_obj_add_flag(feed_img_, LV_OBJ_FLAG_HIDDEN);
            feed_msg_ = label(page_, "", f_.small, kGrey, 0, 70);
            lv_obj_set_width(feed_msg_, 320);
            lv_obj_set_style_text_align(feed_msg_, LV_TEXT_ALIGN_CENTER, 0);
            text_pill(page_, "IMX", f_.small, kWhite, kInk, 4, 4, 18, 8);
            feed_count_ = label(pill(page_, 0, 4, 10, 18, kDark), "", f_.small, kWhite, 8, 2);
            feed_batt_ = label(pill(page_, 0, 4, 10, 18, kDark), "", f_.small, kWhite, 8, 2);
            feed_bar_ = pill(page_, 2, 132, 316, 36, kDark, 8);
            feed_who_ = label(feed_bar_, "", f_.small, kWhite, 8, 3);
            feed_badge_ = plain(feed_bar_);              // the person's tags, refilled with each photo
            lv_obj_set_size(feed_badge_, 120, 13);          // 13 tall: an item icon is a row taller than a text tag
            lv_obj_set_pos(feed_badge_, 0, 4);
            feed_time_ = label(feed_bar_, "", f_.small, kGrey, 0, 3);
            feed_stats_ = label(feed_bar_, "", f_.small, kWhite, 0, 3);
            feed_heart_ = plain(feed_bar_);            // the heart: grey, red once you like the photo
            lv_obj_set_size(feed_heart_, 11, 10);
            lv_obj_add_event_cb(feed_heart_, [](lv_event_t* e) {
                auto* self = static_cast<ImxUI*>(lv_event_get_user_data(e));
                lv_layer_t* l = lv_event_get_layer(e);
                lv_area_t a;
                lv_obj_get_coords(self->feed_heart_, &a);
                const PostItem* p = self->cur();
                const uint32_t col = p && p->liked ? kRed : kFaint;
                for (int y = 0; y < 10; ++y)
                    for (int x = 0; x < 11; ++x)
                        if (kHeart[y][x] == '1') nt_box(l, a.x1 + x, a.y1 + y, 1, 1, col);
            }, LV_EVENT_DRAW_MAIN, this);
            feed_cap_ = label(feed_bar_, "", f_.small, kGrey, 8, 19);
            render_feed();
            break;
        }
        case Scr::Grid:
            text_pill(page_, "IMX", f_.small, kWhite, kInk, 4, 4, 18, 8);
            feed_count_ = label(pill(page_, 0, 4, 10, 18, kDark), "", f_.small, kWhite, 8, 2);
            grid_box_ = plain(page_);
            lv_obj_set_pos(grid_box_, 0, 24);
            lv_obj_set_size(grid_box_, 320, 132);
            feed_msg_ = label(page_, "", f_.small, kGrey, 0, 70);
            lv_obj_set_width(feed_msg_, 320);
            lv_obj_set_style_text_align(feed_msg_, LV_TEXT_ALIGN_CENTER, 0);
            feed_cap_ = label(page_, "", f_.small, kGrey, 6, 155);
            want_pictures();
            render_grid();
            break;
        case Scr::Review:
            if (!zoom_out_) zoom_out_ = lv_draw_buf_create(320, 170, LV_COLOR_FORMAT_ARGB8888, 0);
            zoom_img_ = lv_image_create(page_);
            lv_obj_add_flag(zoom_img_, LV_OBJ_FLAG_HIDDEN);
            zoom_info_ = label(pill(page_, 2, 151, 316, 18, kDark), "Opening the photo...", f_.small, kWhite, 8, 2);
            break;
        case Scr::Edit:
            // the photo with the edit applied, and one line: which tool, its value, the keys
            if (!zoom_out_) zoom_out_ = lv_draw_buf_create(320, 170, LV_COLOR_FORMAT_ARGB8888, 0);
            zoom_img_ = lv_image_create(page_);
            lv_obj_add_flag(zoom_img_, LV_OBJ_FLAG_HIDDEN);
            text_pill(page_, "Edit", f_.small, kWhite, kInk, 4, 4, 18, 8);
            zoom_info_ = label(pill(page_, 2, 133, 316, 35, kDark, 8), "", f_.small, kWhite, 8, 3);
            zoom_ = 1.0f;
            zx_ = zy_ = 0.5f;
            render_zoom();
            break;
        case Scr::Zoom:
            if (!zoom_out_) zoom_out_ = lv_draw_buf_create(320, 170, LV_COLOR_FORMAT_ARGB8888, 0);
            zoom_img_ = lv_image_create(page_);
            lv_obj_add_flag(zoom_img_, LV_OBJ_FLAG_HIDDEN);
            zoom_info_ = label(pill(page_, 2, 151, 316, 18, kDark), "Loading...", f_.small, kWhite, 8, 2);
            break;
        case Scr::Comments:
            chrome("Comments");
            com_box_ = plain(page_);
            lv_obj_set_pos(com_box_, 0, 28);
            lv_obj_set_size(com_box_, 320, 98);
            pill(page_, 4, 128, 312, 20, kDark, 8);
            entry_lbl_ = label(page_, "", f_.small, kWhite, 12, 131);
            hint_line({{"OK", "Send"}, {"ESC", "Back"}});
            render_comments();
            render_entry();
            break;
        case Scr::Camera:
            if (!cam_buf_) cam_buf_ = lv_draw_buf_create(velvet::Camera::kW, velvet::Camera::kH, LV_COLOR_FORMAT_XRGB8888, 0);
            cam_img_ = lv_image_create(page_);
            lv_image_set_src(cam_img_, cam_buf_);
            lv_obj_add_flag(cam_img_, LV_OBJ_FLAG_HIDDEN);
            {   // viewfinder corners: white with a black edge, so they show on any scene
                const int32_t L = 14, T = 2, m = 8;
                const int32_t cs[4][2] = {{m, m}, {320 - m - L, m}, {m, 148 - m - L}, {320 - m - L, 148 - m - L}};
                for (int i = 0; i < 4; ++i) {
                    const bool right = i % 2, bottom = i / 2;
                    for (int pass = 0; pass < 2; ++pass) {
                        const int32_t d = pass == 0 ? 1 : 0;
                        const uint32_t col = pass == 0 ? kInk : kWhite;
                        lv_obj_t* hz = pill(page_, cs[i][0] + d, (bottom ? cs[i][1] + L - T : cs[i][1]) + d, L, T, col, 0);
                        lv_obj_t* vt = pill(page_, (right ? cs[i][0] + L - T : cs[i][0]) + d, cs[i][1] + d, T, L, col, 0);
                        (void)hz; (void)vt;
                    }
                }
            }
            // the self-timer's countdown: a big number in a dark circle in the middle of the picture
            cam_count_box_ = pill(page_, 160 - 34, 70 - 34, 68, 68, kDark, 34);
            lv_obj_set_style_bg_opa(cam_count_box_, LV_OPA_80, 0);
            lv_obj_set_style_border_color(cam_count_box_, lv_color_hex(0xffffff), 0);
            lv_obj_set_style_border_width(cam_count_box_, 2, 0);
            cam_count_ = label(cam_count_box_, "", f_.big, kWhite, 0, 0);
            lv_obj_center(cam_count_);
            lv_obj_set_style_transform_pivot_x(cam_count_, LV_PCT(50), 0);
            lv_obj_set_style_transform_pivot_y(cam_count_, LV_PCT(50), 0);
            lv_obj_set_style_transform_scale(cam_count_, 512, 0);
            lv_obj_add_flag(cam_count_box_, LV_OBJ_FLAG_HIDDEN);
            cam_msg_ = label(pill(page_, 2, 151, 316, 18, kDark), "Starting the camera...", f_.small, kWhite, 8, 2);
            shoot_at_ = 0;
            break;
        case Scr::Caption:
            chrome("New photo");
            label(page_, "Say something about it (or leave", f_.small, kGrey, 8, 34);
            label(page_, "it empty). 140 characters.", f_.small, kGrey, 8, 50);
            pill(page_, 4, 72, 312, 52, kDark, 8);
            entry_lbl_ = label(page_, "", f_.small, kWhite, 12, 76);
            lv_obj_set_width(entry_lbl_, 296);
            lv_label_set_long_mode(entry_lbl_, LV_LABEL_LONG_WRAP);
            entry_note_ = label(page_, "", f_.small, kWhite, 8, 130);
            hint_line({{"OK", "Post"}, {"ESC", "Drop it"}});
            render_entry();
            break;
        case Scr::Menu:
            chrome("Zero IMX");
            menu_box_ = plain(page_);
            lv_obj_set_pos(menu_box_, 0, 26);
            lv_obj_set_size(menu_box_, 320, 142);
            hint_line({{"OK", "Choose"}, {"ESC", "Back"}});
            for (uint32_t i = lv_obj_get_child_count(page_); i-- > 0;) {           // the hints sit in the title row here: the list needs the height
                lv_obj_t* c = lv_obj_get_child(page_, static_cast<int32_t>(i));
                if (lv_obj_get_y(c) >= 150) lv_obj_set_y(c, lv_obj_get_y(c) - 146);
            }
            render_menu();
            if (api_->signed_in() && !api_->busy(Req::Me)) api_->me();   // how many unread messages
            break;
        case Scr::Share: {
            chrome("Share Zero IMX");
            qr_box(page_, api_->server(), 8, 30, 132);
            label(page_, "Scan this to open", f_.small, kGrey, 150, 34);
            label(page_, "Zero IMX on a", f_.small, kGrey, 150, 50);
            label(page_, "phone or computer.", f_.small, kGrey, 150, 66);
            const auto lines = wrap(api_->server(), 20);
            for (size_t i = 0; i < lines.size() && i < 3; ++i) label(page_, lines[i].c_str(), f_.small, kWhite, 150, 92 + static_cast<int32_t>(i) * 16);
            hint_line({{"ESC", "Back"}});
            break;
        }
        case Scr::Code:
            chrome("Badge code");
            label(page_, "Got a code from the developer?", f_.small, kGrey, 8, 34);
            label(page_, "Type it here (like ABCDE-FGHJK).", f_.small, kGrey, 8, 50);
            pill(page_, 4, 72, 312, 24, kDark, 8);
            entry_lbl_ = label(page_, "", f_.mid, kWhite, 12, 76);
            entry_note_ = label(page_, "", f_.small, kWhite, 8, 106);
            hint_line({{"OK", "Use it"}, {"ESC", "Back"}});
            render_entry();
            break;
        case Scr::Drop: {
            chrome("Daily drop");
            about_ = plain(page_);
            lv_obj_set_size(about_, 320, 170);
            lv_obj_add_event_cb(about_, [](lv_event_t* e) {
                auto* self = static_cast<ImxUI*>(lv_event_get_user_data(e));
                lv_layer_t* l = lv_event_get_layer(e);
                char b[64];
                std::snprintf(b, sizeof b, "%d BITS", self->drop_bits_);
                nt_text(l, self->f_.small, kWhite, b, 312 - nt_width(self->f_.small, b), 8);
                if (self->drop_pity_left_ > 0 && self->drop_state_ <= 1) {       // v1.7 pity: purple or better is sure within N
                    std::snprintf(b, sizeof b, self->drop_pity_left_ == 1 ? "Next: purple+ sure" : "Purple+ in %d", self->drop_pity_left_);
                    nt_text(l, self->f_.small, self->drop_pity_left_ == 1 ? tier_color("purple") : kFaint, b,
                            312 - nt_width(self->f_.small, b), 22);              // under the BITS, clear of the title
                }
                const int st = self->drop_state_;
                if (st <= 1) {
                    // the case: a dark box with the five tier colours along its lid
                    const int32_t cx = 160, top = 34;
                    nt_box(l, cx - 58, top, 116, 62, 0x161616, 10);
                    static const char* const tiers[] = {"blue", "purple", "pink", "red", "gold"};
                    for (int i = 0; i < 5; ++i) nt_box(l, cx - 50 + i * 20, top + 8, 18, 4, tier_color(tiers[i]), 2);
                    draw_mark(l, cx - 34, top + 22, 68, 26);
                    if (!self->drop_loaded_) nt_text(l, self->f_.small, kGrey, "Loading...", 130, 104);
                    else if (st == 1) nt_text(l, self->f_.small, kGrey, "Opening...", 130, 104);
                    else if (self->drop_free_) nt_text(l, self->f_.mid, kWhite, "Free case ready!", 92, 102);
                    else {
                        const long left = std::max(0L, self->drop_next_ - static_cast<long>(std::time(nullptr)));
                        std::snprintf(b, sizeof b, "Next free case in %ldh %02ldm", left / 3600, (left / 60) % 60);
                        nt_text(l, self->f_.small, kGrey, b, 160 - nt_width(self->f_.small, b) / 2, 102);
                        const bool warn = self->drop_warn_at_ && lv_tick_elaps(self->drop_warn_at_) < 2200;
                        if (self->drop_bits_ >= self->drop_cost_) std::snprintf(b, sizeof b, "Open one for %d BITS", self->drop_cost_);
                        else if (warn) std::snprintf(b, sizeof b, "Not enough BITS: a case is %d", self->drop_cost_);
                        else std::snprintf(b, sizeof b, "3 photos today = +%d BITS", self->drop_cost_);
                        nt_text(l, self->f_.small, self->drop_bits_ >= self->drop_cost_ ? kWhite : warn ? 0xff5a5a : kFaint, b,
                                160 - nt_width(self->f_.small, b) / 2, 116);
                    }
                    // the odds, small, above the hints
                    static const char* const odds[] = {"75%", "17%", "5%", "2%", "1%"};
                    for (int i = 0; i < 5; ++i) {
                        nt_box(l, 22 + i * 58, 136, 6, 6, tier_color(tiers[i]), 3);
                        nt_text(l, self->f_.small, kFaint, odds[i], 31 + i * 58, 131);
                    }
                    return;
                }
                if (st == 2) {
                    // the strip races past the marker and slows down onto the prize
                    const int32_t step = 64, cw = 58, ch = 72, y = 40;
                    const float t = std::min(1.0f, lv_tick_elaps(self->drop_at_) / 5200.0f);
                    const float ease = 1.0f - std::pow(1.0f - t, 4.0f);
                    const float off = ease * (self->drop_stop_ * step + self->drop_jitter_);
                    const int n = static_cast<int>(self->drop_strip_.size());
                    for (int i = 0; i < n; ++i) {
                        const int32_t x = static_cast<int32_t>(160 + i * step - off) - cw / 2;
                        if (x < -cw || x > 320) continue;
                        const auto& c = self->drop_strip_[i];
                        nt_box(l, x, y, cw, ch, 0x151515, 6);
                        nt_box(l, x, y + ch - 6, cw, 6, tier_color(c.tier), 3);
                        draw_icon(l, c.id, x + (cw - 48) / 2, y + 8, 3, static_cast<double>(lv_tick_get()), 0x151515);
                        const int32_t tw = nt_width(self->f_.small, c.label.c_str());
                        nt_text(l, self->f_.small, c.color == 0 || c.color == 0x1c1c1c ? kWhite : c.color, c.label.c_str(), x + (cw - tw) / 2, y + 48);
                    }
                    nt_box(l, 159, y - 6, 2, ch + 12, kWhite, 1);          // the marker
                    nt_box(l, 155, y - 8, 10, 4, kWhite, 2);
                    nt_box(l, 155, y + ch + 4, 10, 4, kWhite, 2);
                    return;
                }
                // the prize: the card grows out with its tier's glow
                const float t = std::min(1.0f, lv_tick_elaps(self->drop_at_) / 450.0f);
                const float k = 1.0f - std::pow(1.0f - t, 3.0f);
                const auto& c = self->drop_prize_;
                const uint32_t tc = tier_color(c.tier);
                const int32_t w = static_cast<int32_t>(90 + 50 * k), h = static_cast<int32_t>(50 + 28 * k);
                const int32_t x = 160 - w / 2, y = 70 - h / 2;
                nt_box(l, x - 4, y - 4, w + 8, h + 8, tc, 14);           // the glow
                nt_box(l, x, y, w, h, 0x111111, 12);
                const int32_t is = t > 0.6f ? 4 : 2;                     // the icon grows with the card
                draw_icon(l, c.id, 160 - 8 * is, y + (t > 0.6f ? 6 : h / 2 - 12), is, lv_tick_elaps(self->drop_at_) + 0.0, 0x111111);
                if (t > 0.6f) nt_text(l, self->f_.small, c.color == 0 || c.color == 0x1c1c1c ? kWhite : c.color, c.label.c_str(),
                                      160 - nt_width(self->f_.small, c.label.c_str()) / 2, y + h - 18);
                if (t >= 1.0f) {
                    std::string line = self->drop_new_ ? "NEW BADGE!" : "Already yours  +" + std::to_string(self->drop_got_) + " BITS";
                    nt_text(l, self->f_.small, self->drop_new_ ? tc : kGrey, line.c_str(), 160 - nt_width(self->f_.small, line.c_str()) / 2, 122);
                    std::string tier = c.tier == "gold" ? "* GOLD *" : c.tier;
                    for (auto& ch2 : tier) ch2 = static_cast<char>(std::toupper(static_cast<unsigned char>(ch2)));
                    nt_text(l, self->f_.small, tc, tier.c_str(), 160 - nt_width(self->f_.small, tier.c_str()) / 2, y - 18);
                }
            }, LV_EVENT_DRAW_MAIN, this);
            if (drop_state_ == 3) {
                const bool again = drop_free_ || drop_bits_ >= drop_cost_;
                if (drop_new_ && again) hint_line({{"OK", "Wear it"}, {"R", "Again"}, {"ESC", "Back"}});
                else if (drop_new_) hint_line({{"OK", "Wear it"}, {"ESC", "Back"}});
                else if (again) hint_line({{"R", "Again"}, {"ESC", "Back"}});
                else hint_line({{"ESC", "Back"}});
            } else if (drop_state_ == 0 && drop_loaded_) {
                if (drop_free_) hint_line({{"OK", "Open free"}, {"ESC", "Back"}});
                else if (drop_bits_ >= drop_cost_) hint_line({{"OK", "Buy & open"}, {"ESC", "Back"}});
                else hint_line({{"ESC", "Back"}});
            }
            break;
        }
        case Scr::Egg:
            // Past the last photo: the mark splits open and a badge code is inside.
            about_ = plain(page_);
            lv_obj_set_size(about_, 320, 170);
            lv_obj_add_event_cb(about_, [](lv_event_t* e) {
                auto* self = static_cast<ImxUI*>(lv_event_get_user_data(e));
                lv_layer_t* l = lv_event_get_layer(e);
                const float t = std::min(1.0f, lv_tick_elaps(self->egg_at_) / 1400.0f);
                const float open = t < 0.35f ? 0.0f : 1.0f - std::pow(1.0f - (t - 0.35f) / 0.65f, 3.0f);   // waits, then eases open
                const int32_t gap = static_cast<int32_t>(open * 58);
                if (open > 0.05f) {                                   // what was inside
                    nt_text(l, self->f_.small, kGrey, "You reached the end. A badge", 48, 52);
                    nt_text(l, self->f_.small, kGrey, "for the curious:", 96, 66);
                    const std::string code = self->egg_code_.empty() ? "..." : self->egg_code_;
                    nt_text(l, self->f_.big, kWhite, code.c_str(), 160 - static_cast<int32_t>(code.size()) * 5, 84);
                    nt_text(l, self->f_.small, kFaint, "M opens Badges: enter it there", 40, 106);
                }
                // the two halves of the mark, sliding apart
                nt_box(l, 76, 45 - gap, 168, 40, kWhite, 0);
                nt_box(l, 76, 85 + gap, 168, 40, kWhite, 0);
                nt_box(l, 76, 27 - gap, 168, 36, kWhite, 18);
                nt_box(l, 76, 107 + gap, 168, 36, kWhite, 18);
                const lv_area_t keep = l->_clip_area;
                lv_area_t c = keep;                                   // the letters are cut along the split too
                c.y2 = std::min<int32_t>(keep.y2, 84 - gap);
                if (c.y1 <= c.y2) { l->_clip_area = c; pixel_text(l, "IMX", 160 - (3 * 5 * 8 + 2 * 8) / 2, 57 - gap, 8, kBg, 1); }
                c = keep;
                c.y1 = std::max<int32_t>(keep.y1, 85 + gap);
                if (c.y1 <= c.y2) { l->_clip_area = c; pixel_text(l, "IMX", 160 - (3 * 5 * 8 + 2 * 8) / 2, 57 + gap, 8, kBg, 1); }
                l->_clip_area = keep;
            }, LV_EVENT_DRAW_MAIN, this);
            break;
        case Scr::Splash:
            // the loading screen: just the mark, as on the launcher's icon
            about_ = plain(page_);
            lv_obj_set_size(about_, 320, 170);
            lv_obj_add_event_cb(about_, [](lv_event_t* e) {
                lv_layer_t* l = lv_event_get_layer(e);
                draw_mark(l, 76, 62, 168, 80);
            }, LV_EVENT_DRAW_MAIN, nullptr);
            break;
        case Scr::People:
            chrome("People");
            pill(page_, 4, 28, 312, 20, kDark, 8);
            entry_lbl_ = label(page_, "", f_.small, kWhite, 12, 31);
            list_box_ = plain(page_);
            lv_obj_set_pos(list_box_, 0, 52);
            lv_obj_set_size(list_box_, 320, 96);
            hint_line({{"OK", "Open"}, {"ESC", "Back"}});
            render_entry();
            render_people();
            break;
        case Scr::Streak:
            chrome("Photo streak");
            list_box_ = plain(page_);
            lv_obj_set_pos(list_box_, 0, 30);
            lv_obj_set_size(list_box_, 320, 115);
            hint_line({{"ESC", "Back"}});
            render_streak();
            break;
        case Scr::FollowList:
            chrome(follow_views_.empty() || follow_views_.back().kind == "followers" ? "Followers" : "Following");
            list_box_ = plain(page_);
            lv_obj_set_pos(list_box_, 0, 30);
            lv_obj_set_size(list_box_, 320, 115);
            hint_line({{"OK", "Open"}, {"ESC", "Back"}});
            render_follow_list();
            break;
        case Scr::Profile:
            list_box_ = plain(page_);
            lv_obj_set_size(list_box_, 320, 150);
            if (api_->signed_in() && person_.handle != api_->handle())
                hint_line({{"B", person_.blocked ? "Unblock" : "Block"}, {"OK", "Choose"}, {"ESC", "Back"}});
            else hint_line({{"OK", "Choose"}, {"ESC", "Back"}});
            render_profile();
            break;
        case Scr::Scan:
            // the viewfinder, full screen; the marks show where a code reads best
            if (!cam_buf_) cam_buf_ = lv_draw_buf_create(velvet::Camera::kW, velvet::Camera::kH, LV_COLOR_FORMAT_XRGB8888, 0);
            cam_img_ = lv_image_create(page_);
            lv_image_set_src(cam_img_, cam_buf_);
            lv_obj_add_flag(cam_img_, LV_OBJ_FLAG_HIDDEN);
            corner_marks(page_, 92, 6, 136, 136);
            cam_msg_ = label(pill(page_, 2, 151, 316, 18, kDark), "", f_.small, kWhite, 8, 2);
            scan_msg_.clear();
            scan_message("Starting the camera...");
            break;
        case Scr::Approve: {
            const bool device = login_id_.size() == 8;          // a CardputerZero's code, not a browser's
            chrome(device ? "Sign in a CardputerZero" : "Sign in a browser");
            const std::string me = "@" + api_->handle();
            if (approve_state_ == 0) {
                label(page_, device ? "Sign that CardputerZero in as" : "Sign in a browser as", f_.small, kGrey, 8, 36);
                lv_obj_t* nm = name_obj(page_, me, f_.big, my_style_, kWhite, 8, 56);
                label(page_, "?", f_.big, kWhite, 8 + name_width(nm) + 2, 56);
                label(page_, "Say yes only if the code is on a", f_.small, kFaint, 8, 92);
                label(page_, "screen that is yours.", f_.small, kFaint, 8, 108);
                hint_line({{"OK", "Yes"}, {"ESC", "No"}});
            } else if (approve_state_ == 1) {
                label(page_, "Telling the server...", f_.small, kGrey, 8, 36);
            } else if (approve_state_ == 2) {
                label(page_, "Signed in on the other screen", f_.mid, kWhite, 8, 44);
                label(page_, "as", f_.small, kGrey, 8, 72);
                name_obj(page_, me, f_.small, my_style_, kWhite, 32, 72);
                label(page_, "Signing out there forgets that", f_.small, kFaint, 8, 100);
                label(page_, device ? "device. Your own key stays." : "browser. Your own key stays.", f_.small, kFaint, 8, 116);
                hint_line({{"OK", "Done"}});
            } else {
                const auto lines = wrap(approve_msg_, kCols);
                for (size_t i = 0; i < lines.size() && i < 5; ++i) label(page_, lines[i].c_str(), f_.small, kWhite, 8, 40 + static_cast<int32_t>(i) * 17);
                hint_line({{"OK", "Scan again"}, {"ESC", "Back"}});
            }
            break;
        }
        case Scr::KeyIn:
            chrome("Type your key");
            label(page_, "The 32 letters and numbers under", f_.small, kGrey, 8, 34);
            label(page_, "Account > Your key (or on the site).", f_.small, kGrey, 8, 50);
            pill(page_, 4, 72, 312, 24, kDark, 8);
            entry_lbl_ = label(page_, "", f_.mid, kWhite, 12, 76);
            entry_note_ = label(page_, "", f_.small, kWhite, 8, 106);
            if (const std::string dc = api_->device_code(); !dc.empty()) {
                // no key at all: a moderator can check this device's code against the lost account
                label(page_, "No key? Message a dev with this", f_.small, kFaint, 8, 118);
                label(page_, ("device code: " + dc).c_str(), f_.small, kGrey, 8, 132);
            }
            hint_line({{"OK", "Sign in"}, {"ESC", "Back"}});
            render_entry();
            break;
        case Scr::SignIn: {
            chrome("Sign in");
            signin_left_ = nullptr;
            signin_left_shown_ = -1;
            if (signin_state_ == 1) {
                // one QR for both: a phone's camera opens the site's approve page, another
                // CardputerZero's Scan a code reads the same link
                qr_box(page_, api_->server() + "/#/a/" + signin_code_, 8, 30, 132);
                // the right column fits 20 characters
                label(page_, "Have an account?", f_.small, kWhite, 148, 28);
                label(page_, "Scan with a phone,", f_.small, kGrey, 148, 42);
                label(page_, "or type on the site", f_.small, kGrey, 148, 56);
                label(page_, "under Account:", f_.small, kGrey, 148, 70);
                const std::string shown = signin_code_.substr(0, 4) + " " + signin_code_.substr(4);
                label(page_, shown.c_str(), f_.big, kWhite, 148, 86);
                label(page_, "Or scan it with your", f_.small, kFaint, 148, 108);
                label(page_, "other CardputerZero", f_.small, kFaint, 148, 121);
                signin_left_ = label(page_, "", f_.small, kGrey, 148, 136);
                hint_line({{"OK", "New code"}, {"K", "Type key"}, {"ESC", "Back"}});
            } else if (signin_state_ == 0) {
                label(page_, "Asking the server for a code...", f_.small, kGrey, 8, 36);
                hint_line({{"ESC", "Back"}});
            } else {
                const auto lines = wrap(signin_msg_, kCols);
                for (size_t i = 0; i < lines.size() && i < 5; ++i) label(page_, lines[i].c_str(), f_.small, kWhite, 8, 40 + static_cast<int32_t>(i) * 17);
                hint_line({{"OK", "Try again"}, {"K", "Type key"}, {"ESC", "Back"}});
            }
            break;
        }
        case Scr::MyCode: {
            // ONE code at a time: the friend code for another CardputerZero, or (P) the link a
            // phone's camera understands.
            const std::string h = api_->handle();
            qr_box(page_, mycode_phone_ ? api_->server() + "/#/u/" + h : "imx:user:" + h, 6, 10, 150);
            text_pill(page_, mycode_phone_ ? "For a phone" : "My code", f_.small, kWhite, kInk, 164, 10, 20, 10);
            name_obj(page_, "@" + h, f_.small, my_style_, kWhite, 164, 38);
            tags_row(page_, my_tags_, 164, 56, my_fx_);
            const auto lines = wrap(mycode_phone_ ? "A phone's camera opens your page on the web with this."
                                                  : "Another CardputerZero reads it: Account, Scan a code.", 19);
            for (size_t i = 0; i < lines.size() && i < 5; ++i) label(page_, lines[i].c_str(), f_.small, kGrey, 164, 72 + static_cast<int32_t>(i) * 15);
            hint_line({{"P", mycode_phone_ ? "Device" : "Phone"}, {"ESC", "Back"}});
            break;
        }
        case Scr::Chats:
            chrome("Messages");
            list_box_ = plain(page_);
            lv_obj_set_pos(list_box_, 0, 27);
            lv_obj_set_size(list_box_, 320, 122);
            hint_line({{"OK", "Open"}, {"N", "New group"}, {"ESC", "Back"}});
            render_chats();
            break;
        case Scr::GroupNew:
            chrome("New group");
            label(page_, group_step_ == 0 ? "Name the group (up to 24 characters)" : "Who is in it? Handles, with spaces", f_.small, kGrey, 8, 34);
            label(page_, group_step_ == 0 ? "You can change it on the web later." : "Up to 19 people. You make the group.", f_.small, kFaint, 8, 92);
            pill(page_, 4, 56, 312, 24, kDark, 8);
            entry_lbl_ = label(page_, "", f_.mid, kWhite, 12, 60);
            entry_note_ = label(page_, "", f_.small, kWhite, 8, 128);
            hint_line({{"OK", group_step_ == 0 ? "Next" : "Make it"}, {"ESC", "Back"}});
            render_entry();
            break;
        case Scr::Chat:
            chat_head_ = plain(page_);
            lv_obj_set_size(chat_head_, 320, 18);
            chat_box_ = plain(page_);
            lv_obj_set_pos(chat_box_, 0, 18);
            lv_obj_set_size(chat_box_, 320, kChatView);
            pill(page_, 4, 150, 312, 18, kDark, 8);
            entry_lbl_ = label(page_, "", f_.small, kWhite, 12, 152);
            chat_count_ = label(page_, "", f_.small, kGrey, 0, 152);
            render_chat();
            render_entry();
            break;
        case Scr::Style: {
            chrome("Your name");
            const int n = kickstarter_ ? kStyleCount : kStyleOpen;   // fade, holographic and green are for Kickstarter backers
            style_sel_ = std::max(0, std::min(n - 1, style_sel_));
            const int top = std::max(0, std::min(style_sel_ - kStyleRows / 2, n - kStyleRows));
            const std::string me = "@" + (api_->handle().empty() ? std::string("you") : api_->handle());
            for (int k = 0; k < kStyleRows && top + k < n; ++k) {
                const int i = top + k;
                const bool sel = i == style_sel_;
                pill(page_, 4, 28 + k * 21, 310, 19, sel ? kWhite : kDark);
                label(page_, kStyles[i].name, f_.small, sel ? kInk : kWhite, 14, 30 + k * 21);
                // each row shows the name in that look (your own colours if you have picked some)
                const std::string look = kStyles[i].pick && style_row(my_style_) == i ? my_style_ : std::string(kStyles[i].look);
                name_obj(page_, me, f_.small, look, sel ? kInk : kWhite, 314 - 12 - static_cast<int32_t>(me.size()) * 8, 30 + k * 21);
            }
            {   // where in the list this is
                const int32_t track = kStyleRows * 21 - 2, th = std::max<int32_t>(10, track * kStyleRows / n);
                pill(page_, 317, 28 + (track - th) * top / std::max(1, n - kStyleRows), 2, th, kGrey);
            }
            if (!kickstarter_) {
                lv_obj_t* nb = label(page_, "Backers get three more", f_.small, kFaint, 0, 7);
                lv_obj_set_x(nb, 316 - text_width(nb));
            }
            hint_line({{"OK", "Choose"}, {"ESC", "Back"}});
            break;
        }
        case Scr::Fx: {
            // One row per effect, each showing the badge(s) I wear with it.
            chrome("Badge effect");
            std::vector<std::string> worn;
            for (const auto& id : my_tags_) if (tag_look(id) && worn.size() < 2) worn.push_back(id);
            if (worn.empty()) {                      // nothing worn: a sample, and where to put one on
                for (const auto& id : my_owned_) if (tag_look(id) && worn.empty()) worn.push_back(id);
                if (worn.empty()) worn.push_back("snap");
                lv_obj_t* nb = label(page_, "Wear one: Badges", f_.small, kFaint, 0, 7);
                lv_obj_set_x(nb, 316 - text_width(nb));
            }
            fx_sel_ = std::max(0, std::min(FxCount - 1, fx_sel_));
            const Fx mine = fx_of(my_fx_);
            for (int i = 0; i < FxCount; ++i) {
                const bool sel = i == fx_sel_;
                const int32_t y = 28 + i * 20;
                pill(page_, 4, y, 312, 18, sel ? kWhite : kDark);
                label(page_, kFxName[i], f_.small, sel ? kInk : kWhite, 14, y + 2);
                int32_t x = 118;
                for (const auto& id : worn) {
                    const TagLook* t = tag_look(id);
                    tag_obj(page_, *t, x, y + 4, static_cast<Fx>(i));
                    x += tag_width(*t) + 3;
                }
                const char* note = i == mine ? "now" : i == FxHolo ? "backers only" : "";
                lv_obj_t* r = label(page_, note, f_.small, sel ? kInk : i == mine ? kWhite : kFaint, 0, y + 2);
                lv_obj_set_x(r, 316 - 12 - text_width(r));
            }
            hint_line({{"OK", "Use it"}, {"ESC", "Back"}});
            break;
        }
        case Scr::Colour: {
            chrome(pick_pulse_ ? "Pulse colour" : pick_two_ ? "Two colours" : "Your colour");
            const std::string me = "@" + (api_->handle().empty() ? std::string("you") : api_->handle());
            char st[24];
            const uint32_t a = hue_rgb(pick_hue_[0]), b = hue_rgb(pick_hue_[1]);
            if (pick_two_) std::snprintf(st, sizeof st, "c:%06x-%06x", a, b);
            else std::snprintf(st, sizeof st, pick_pulse_ ? "pulse:%06x" : "c:%06x", a);
            name_obj(page_, me, f_.big, st, kWhite, (320 - static_cast<int32_t>(me.size()) * 10) / 2, 30);
            for (int k = 0; k < (pick_two_ ? 2 : 1); ++k) {
                const int32_t y = 62 + k * 34;
                label(page_, pick_two_ ? (k == 0 ? "From" : "To") : "Colour", f_.small, k == pick_sel_ ? kWhite : kFaint, 8, y - 1);
                for (int s = 0; s < 36; ++s) pill(page_, 62 + s * 7, y + 2, 7, 10, hue_rgb(s * 10), 0);   // the colour strip
                const int32_t mx = 62 + (pick_hue_[k] / 10) * 7;
                pill(page_, mx - 1, y - 2, 9, 2, k == pick_sel_ ? kWhite : kFaint, 0);                       // the marker
                pill(page_, mx - 1, y + 14, 9, 2, k == pick_sel_ ? kWhite : kFaint, 0);
                pill(page_, 62 + 36 * 7 + 4, y + 2, 0, 0, kBg, 0);
            }
            hint_line(pick_two_ ? std::vector<std::pair<const char*, const char*>>{{"Z C", "Colour"}, {"F X", "Which"}, {"OK", "Use"}}
                                : std::vector<std::pair<const char*, const char*>>{{"Z C", "Colour"}, {"OK", "Use"}, {"ESC", "Back"}});
            break;
        }
        case Scr::Model: {
            chrome("Kickstarter edition");
            label(page_, "Compass chip detected: this is a", f_.small, kGreen, 8, 30);
            label(page_, "Kickstarter CardputerZero!", f_.small, kGreen, 8, 45);
            label(page_, "Show its colour with your photos?", f_.small, kGrey, 8, 62);
            const std::string cur_dev = api_->device();
            static const char* names[3] = {"Don't show", "Black", "Grey"};
            if (model_sel_ < 0 || model_sel_ > 2) model_sel_ = 0;
            for (int i = 0; i < 3; ++i) {
                const bool sel = i == model_sel_;
                pill(page_, 4, 82 + i * 22, 312, 20, sel ? kWhite : kDark);
                label(page_, names[i], f_.small, sel ? kInk : kWhite, 14, 85 + i * 22);
                const bool now = (i == 0 && cur_dev == "KS") || (i == 1 && cur_dev == "KS Black") || (i == 2 && cur_dev == "KS Grey");
                if (now) { lv_obj_t* r = label(page_, "now", f_.small, sel ? kInk : kGrey, 0, 85 + i * 22); lv_obj_set_x(r, 316 - 12 - text_width(r)); }
            }
            hint_line({{"OK", "This one"}, {"ESC", "Back"}});
            break;
        }
        case Scr::Badges: {
            chrome("Badges");
            // Every badge you have. You wear one of them: it stands on a white block. The developer's
            // badge is extra: it is always on as well, and has its block too.
            // Then the ones the server gives by itself that are not mine yet: dimmed, with what earns them.
            const auto rows = badge_rows();
            const int n = static_cast<int>(rows.size());
            badges_sel_ = std::max(0, std::min(n, badges_sel_));
            const int first = std::max(0, std::min(badges_sel_ - 2, n + 1 - 4));
            const Fx fx = fx_of(my_fx_);
            for (int k = 0; k < 4 && first + k <= n; ++k) {
                const int i = first + k;
                const bool sel = i == badges_sel_;
                const int32_t y = 28 + k * 31;
                pill(page_, 4, y, 310, 28, sel ? kWhite : kDark, 8);
                if (i == n) { label(page_, "Enter a badge code", f_.small, sel ? kInk : kWhite, 14, y + 7); continue; }
                const std::string& id = rows[i].first;
                const bool have = rows[i].second;
                const TagLook* t = tag_look(id);
                const bool on = have && std::find(my_tags_.begin(), my_tags_.end(), id) != my_tags_.end();
                const int32_t w = tag_width(*t) * 2;
                if (on) pill(page_, 8, y + 1, w + 8, 26, sel ? kInk : kWhite, 7);        // the block behind a badge that is on
                lv_obj_t* big = tag_obj(page_, *t, 12, y + 3, on ? fx : FxNone, !have);   // worn ones show my effect
                lv_obj_set_size(big, w, is_drop(id) ? 24 : 22);        // an icon needs 24 to come out at twice the size
                label(page_, badge_what(id, have).c_str(), f_.small, have ? (sel ? kInk : kWhite) : (sel ? 0x555555 : kGrey), 12 + w + 12, y + 7);
                std::string right = id == "dev" ? "always" : on ? "on" : "";
                if (!have) {                           // how far along, where the app knows
                    const int got = id == "crew" ? my_followers_ : id == "snap" || id == "pro" ? my_posts_ : -1;
                    const int need = id == "pro" ? 50 : 10;
                    char b[16];
                    if (got >= 0) { std::snprintf(b, sizeof b, "%d/%d", std::min(got, need), need); right = b; }
                }
                lv_obj_t* r = label(page_, right.c_str(), f_.small, sel ? (have ? kInk : 0x555555) : kGrey, 0, y + 7);
                lv_obj_set_x(r, 314 - 12 - text_width(r));
            }
            if (n + 1 > 4) {
                const int32_t track = 4 * 31 - 3, th = std::max<int32_t>(10, track * 4 / (n + 1));
                pill(page_, 317, 28 + (track - th) * first / std::max(1, n + 1 - 4), 2, th, kGrey);
            }
            hint_line({{"OK", "Wear it"}, {"ESC", "Back"}});
            break;
        }
        case Scr::Key: {
            chrome("Your key");
            const std::string k = api_->token();
            // a link that opens the site already signed in: the key rides in the part after '#',
            // which browsers never send to a server
            qr_box(page_, api_->server() + "/#/k/" + k, 8, 30, 132);
            label(page_, "Scan to sign in on", f_.small, kGrey, 150, 30);
            label(page_, "a phone. Or type:", f_.small, kGrey, 150, 45);
            for (int row = 0; row < 4; ++row) {
                std::string line;
                for (int g = 0; g < 2; ++g) {
                    const size_t at = static_cast<size_t>(row * 8 + g * 4);
                    if (g) line += ' ';
                    if (k.size() >= at + 4) line += k.substr(at, 4);
                }
                label(page_, line.c_str(), f_.mid, kWhite, 170, 64 + row * 17);
            }
            label(page_, "Keep it private.", f_.small, kFaint, 150, 134);
            hint_line({{"ESC", "Back"}});
            break;
        }
        case Scr::About:
            // The credits, laid out like Optic Suite's: the QR to the GitHub page with the app's
            // card beside it; right = the mark full screen; left = the QR slides aside for the bio.
            about_ = plain(page_);
            lv_obj_set_size(about_, 320, 170);
            lv_obj_add_event_cb(about_, [](lv_event_t* e) {
                auto* self = static_cast<ImxUI*>(lv_event_get_user_data(e));
                lv_layer_t* l = lv_event_get_layer(e);
                lv_area_t a;
                lv_obj_get_coords(self->about_, &a);
                const int32_t ox = a.x1, oy = a.y1;
                auto mark = [&](int32_t x, int32_t y, int32_t w, int32_t h, const lv_font_t* f) {   // the IMX block
                    nt_box(l, ox + x, oy + y, w, h, kWhite, h / 4);
                    nt_text(l, f, kInk, "IMX", ox + x + (w - 3 * (f == self->f_.big ? 10 : 8)) / 2, oy + y + (h - f->line_height) / 2);
                };
                if (self->about_view_ == 1) {          // the mark, big
                    draw_mark(l, ox + 90, oy + 52, 140, 66);
                    nt_text(l, self->f_.small, kGrey, "photos from CardputerZero cameras", ox + 28, oy + 132);
                    return;
                }
                const int32_t qs = 132, qy = (170 - qs) / 2 - 8;
                const float qx = self->about_qx_;
                const float t = std::clamp((qx - 18.0f) / (320 - 8 - qs - 18.0f), 0.f, 1.f);
                if (t < 1) {                           // the app's card beside the QR
                    const int32_t cw = 96, ch = 140, cx = 150 + (320 - 150 - cw) / 2 + static_cast<int32_t>(t * 170), cy = (170 - ch) / 2 - 2;
                    lv_draw_rect_dsc_t fr;
                    lv_draw_rect_dsc_init(&fr);
                    fr.radius = 14;
                    fr.bg_color = C(kDark);
                    fr.border_color = C(kWhite);
                    fr.border_width = 2;
                    const lv_area_t fa{ox + cx - 3, oy + cy - 3, ox + cx + cw + 2, oy + cy + ch + 2};
                    lv_draw_rect(l, &fr, &fa);
                    nt_text(l, self->f_.small, kGrey, "ZERO", ox + cx + (cw - 32) / 2, oy + cy + 22);
                    mark(cx + 14, cy + 44, cw - 28, 34, self->f_.big);
                    nt_text(l, self->f_.small, kGrey, "0.10", ox + cx + (cw - 24) / 2, oy + cy + 96);
                }
                const bool btc = self->about_view_ == 2 && self->about_btc_;
                const char* const* qr = btc ? velvet::kEggBtc : velvet::kEggQr;
                const int qn = btc ? velvet::kEggBtcN : velvet::kEggQrN;
                nt_box(l, ox + static_cast<int32_t>(qx), oy + qy, qs, qs, 0xffffff, 6);
                const int cut = qn <= 33 ? 9 : 11, c0 = (qn - cut) / 2;
                const int32_t mx = ox + static_cast<int32_t>(qx) + (qs - qn * 3) / 2, my = oy + qy + (qs - qn * 3) / 2;
                for (int y = 0; y < qn; ++y)
                    for (int x = 0; x < qn; ++x)
                        if (qr[y][x] == '1' && !(x >= c0 && x < c0 + cut && y >= c0 && y < c0 + cut)) nt_box(l, mx + x * 3, my + y * 3, 3, 3, 0x000000);
                const int32_t lc = cut * 3, lx = mx + c0 * 3, ly = my + c0 * 3;
                nt_box(l, lx + 1, ly + 1, lc - 2, lc - 2, btc ? 0xF7931A : 0x000000, 4);
                nt_text(l, self->f_.small, 0xffffff, btc ? "B" : "IMX", lx + (lc - (btc ? 8 : 24)) / 2, ly + (lc - self->f_.small->line_height) / 2);
                const char* cap = btc ? "Bitcoin" : "sl01220";
                nt_text(l, self->f_.small, kGrey, cap, ox + static_cast<int32_t>(qx) + (qs - static_cast<int32_t>(std::strlen(cap)) * 8) / 2, oy + qy + qs + 3);
                if (t > 0) {                           // the bio, coming in from the left
                    const int32_t bx = ox + 8 - static_cast<int32_t>((1 - t) * 180);
                    nt_text(l, self->f_.big, kWhite, "sl01220", bx, oy + 8);
                    const char* const kBio[] = {"Solo developer.", "A Taiwanese high-", "school freshman in", "love with technology,", "IoT and 2B.",
                                                "Instagram @sl01220", "Reddit    u/sl01220", self->about_btc_ ? "Donate    Bitcoin <" : "Donate    Bitcoin v"};
                    for (int i = 0; i < 8; ++i)
                        nt_text(l, self->f_.small, i < 5 ? kWhite : kGrey, kBio[i], bx, oy + 34 + i * 15 + (i >= 5 ? 6 : 0));
                }
            }, LV_EVENT_DRAW_MAIN, this);
            break;
        case Scr::Server:
            chrome("Server");
            label(page_, "Where Zero IMX lives:", f_.small, kGrey, 8, 34);
            pill(page_, 4, 56, 312, 24, kDark, 8);
            entry_lbl_ = label(page_, "", f_.small, kWhite, 12, 61);
            entry_note_ = label(page_, "", f_.small, kWhite, 8, 92);
            hint_line({{"OK", "Save"}, {"ESC", "Back"}});
            render_entry();
            break;
    }
}

void ImxUI::render_entry() {
    if (!entry_lbl_) return;
    if (scr_ == Scr::Chat) {
        // the line you type on; the count shows once the 300 are nearly used up
        const bool near = entry_.size() + 40 >= kMaxMessage;
        std::string shown = entry_ + "_";
        const size_t cols = near ? 28 : 36;
        if (shown.size() > cols) shown = shown.substr(shown.size() - cols);
        if (!chat_can_send_) shown = group_id_ ? "You are not in this group" : chat_blocked_ ? "You have blocked them" : chat_dead_ ? kNoV13 : "They need to follow you first";
        else if (entry_.empty()) shown = "_";
        lv_label_set_text(entry_lbl_, shown.c_str());
        if (chat_sel_ && chat_can_send_) shown = entry_.empty() ? "Type here: DOWN" : entry_.substr(entry_.size() > 36 ? entry_.size() - 36 : 0);
        lv_label_set_text(entry_lbl_, shown.c_str());
        lv_obj_set_style_text_color(entry_lbl_, C(chat_can_send_ && !chat_sel_ ? kWhite : kGrey), 0);
        if (chat_count_) {
            char b[16];
            std::snprintf(b, sizeof b, "%d/%d", static_cast<int>(entry_.size()), static_cast<int>(kMaxMessage));
            lv_label_set_text(chat_count_, near && chat_can_send_ ? b : "");
            lv_obj_set_x(chat_count_, 316 - 8 - text_width(chat_count_));
        }
        return;
    }
    std::string shown = entry_ + "_";
    if (scr_ != Scr::Caption) {
        const size_t cols = scr_ == Scr::Handle || scr_ == Scr::GroupNew ? 34 : 36;
        if (shown.size() > cols) shown = shown.substr(shown.size() - cols);
    }
    if (scr_ == Scr::Handle) shown = "@" + shown;
    lv_label_set_text(entry_lbl_, shown.c_str());
    if (entry_note_) lv_label_set_text(entry_note_, fit(note_, 38).c_str());
}

void ImxUI::render_rules() {
    if (!rules_box_) return;
    lv_obj_clean(rules_box_);
    const int rows = 7, n = static_cast<int>(rules_.size());
    rules_top_ = std::max(0, std::min(std::max(0, n - rows), rules_top_));
    for (int i = 0; i < rows && rules_top_ + i < n; ++i) label(rules_box_, rules_[rules_top_ + i].c_str(), f_.small, kWhite, 8, i * 17);
    if (n > rows) {
        const int32_t track = rows * 17, th = std::max<int32_t>(10, track * rows / n);
        pill(rules_box_, 316, (track - th) * rules_top_ / std::max(1, n - rows), 2, th, kGrey);
    }
}

namespace {
enum MenuId { MPhoto, MRefresh, MShowing, MPeople, MShare, MAccountTab, MTheme, MRules, MServer,
              MName, MStyle, MBadges, MKey, MModel, MSignOut, MMessages, MMyCode, MScan, MFx, MDrop, MStreak, MCount };
const char* const kMenuText[MCount] = {"Take a photo", "Refresh", "Showing", "Find people", "Share Zero IMX", "Account", "Colours", "Rules", "Server",
                                       "Change my name", "Name style", "Badges", "Sign in on the web", "My CardputerZero", "Sign out",
                                       "Messages", "My code", "Scan a code", "Badge effect", "Daily drop", "Photo streak"};
constexpr int kMenuRows = 10;
}  // namespace

std::vector<int> ImxUI::menu_items() const {
    if (account_menu_) {
        std::vector<int> v = {MStreak, MName, MStyle, MBadges, MFx, MKey};
        if (kickstarter_) v.push_back(MModel);
        v.push_back(MMyCode);
        v.push_back(MScan);
        v.push_back(MRules);                     // the rules live here now (Daily drop took their place)
        v.push_back(MSignOut);
        return v;
    }
    return {MPhoto, MRefresh, MShowing, MPeople, MMessages, MShare, MAccountTab, MTheme, MDrop, MServer};
}

void ImxUI::render_streak() {
    if (!list_box_) return;
    lv_obj_clean(list_box_);
    if (streak_loading_ || streak_failed_) {
        label(list_box_, streak_loading_ ? "Loading..." : "Streak unavailable. Try again.", f_.small, kWhite, 8, 8);
        return;
    }
    const std::string current = "Current: " + std::to_string(streak_current_) + (streak_current_ == 1 ? " day" : " days");
    const std::string best = "Best " + std::to_string(streak_best_);
    label(list_box_, current.c_str(), f_.mid, kWhite, 8, 0);
    lv_obj_t* b = label(list_box_, best.c_str(), f_.small, kGrey, 0, 6);
    lv_obj_set_x(b, 312 - text_width(b));
    // GitHub's contribution calendar: a column per week, Sunday on top, the last 53 weeks,
    // in GitHub's own greens (its dark palette on the black theme, its light one on white)
    lv_obj_t* cal = plain(list_box_);
    lv_obj_set_pos(cal, 0, 26);
    lv_obj_set_size(cal, 320, 52);
    lv_obj_add_event_cb(cal, [](lv_event_t* e) {
        auto* self = static_cast<ImxUI*>(lv_event_get_user_data(e));
        lv_layer_t* l = lv_event_get_layer(e);
        lv_area_t a;
        lv_obj_get_coords(static_cast<lv_obj_t*>(lv_event_get_target(e)), &a);
        static const uint32_t dark[5] = {0x161b22, 0x0e4429, 0x006d32, 0x26a641, 0x39d353};
        static const uint32_t light[5] = {0xebedf0, 0x9be9a8, 0x40c463, 0x30a14e, 0x216e39};
        const uint32_t* pal = self->white_ ? light : dark;
        const int cell = 4, gap = 1, pitch = cell + gap, weeks = 53;
        const int32_t x0 = a.x1 + (320 - weeks * pitch + gap) / 2, y0 = a.y1 + 2;
        const int wd = static_cast<int>(((self->streak_today_ % 7) + 11) % 7);   // 1970-01-01 was a Thursday: 0 = Sunday
        // the last column is this week (today on row wd); a cell k days back sits wd - k rows above, wrapping weeks
        for (int w = 0; w < weeks; ++w)
            for (int d = 0; d < 7; ++d) {
                const int back = (weeks - 1 - w) * 7 + (wd - d);
                if (back < 0) continue;                               // later this week
                const int n = back < static_cast<int>(self->streak_year_.size()) ? self->streak_year_[static_cast<size_t>(back)] : 0;
                nt_box(l, x0 + w * pitch, y0 + d * pitch, cell, cell, pal[std::min(n, 4)]);
            }
        // Less [] [] [] [] [] More, under the grid on the right
        const int32_t ly = y0 + 7 * pitch + 5;
        int32_t lx = x0 + weeks * pitch - gap - 5 * pitch + gap - nt_width(self->f_.small, "More") - 4;
        nt_text(l, self->f_.small, kFaint, "Less", lx - nt_width(self->f_.small, "Less") - 4 - 0, ly - 3);
        for (int i = 0; i < 5; ++i) nt_box(l, lx + i * pitch, ly, cell, cell, pal[i]);
        nt_text(l, self->f_.small, kFaint, "More", lx + 5 * pitch + 3, ly - 3);
    }, LV_EVENT_DRAW_MAIN, this);
    char line[64];
    std::snprintf(line, sizeof line, "%s  %d photo%s this year", streak_posted_ ? "Posted today." : "Not posted today.",
                  streak_total_, streak_total_ == 1 ? "" : "s");
    label(list_box_, line, f_.small, kWhite, 8, 80);
    label(list_box_, "Private. Days reset at midnight UTC.", f_.small, kGrey, 8, 96);
}

void ImxUI::render_menu() {
    if (!menu_box_) return;
    lv_obj_clean(menu_box_);
    const std::vector<int> items = menu_items();
    const int n = static_cast<int>(items.size());
    menu_sel_ = std::max(0, std::min(n - 1, menu_sel_));
    if (menu_sel_ < menu_top_) menu_top_ = menu_sel_;
    if (menu_sel_ >= menu_top_ + kMenuRows) menu_top_ = menu_sel_ - kMenuRows + 1;
    menu_top_ = std::max(0, std::min(std::max(0, n - kMenuRows), menu_top_));
    for (int k = 0; k < kMenuRows && menu_top_ + k < n; ++k) {
        const int i = items[menu_top_ + k];
        std::string left = kMenuText[i], right;
        if (i == MShowing) right = memories_ ? "< On this day >" : mine_only_ ? "< Only mine >" : following_ ? "< Following >" : "< Everyone >";
        if (i == MAccountTab) { left = api_->signed_in() ? "Account" : "Join"; right = api_->signed_in() ? "@" + api_->handle() : ""; }
        if (i == MName) right = "@" + api_->handle();
        if (i == MMessages && unread_ > 0 && api_->signed_in()) { char b[24]; std::snprintf(b, sizeof b, "%d new", unread_); right = b; }
        if (i == MScan) right = "sign in, add a friend";
        if (i == MModel) right = unit_words(api_->device());
        if (i == MStyle) {
            const int row = style_row(my_style_);
            right = row == kStyleFade ? "Two-colour fade" : row == kStyleOwn ? "Own colour" : my_style_ == "green" ? "Green" : kStyles[row].name;
        }
        if (i == MFx) right = kFxName[fx_of(my_fx_)];
        if (i == MBadges) { char b[16]; std::snprintf(b, sizeof b, "%d", static_cast<int>(my_owned_.size())); right = b; }
        if (i == MTheme) right = white_ ? "< White >" : "< Black >";
        if (i == MServer) right = fit(api_->server(), 26);
        const bool sel = menu_top_ + k == menu_sel_;
        const int32_t y = k * 14;
        if (sel) pill(menu_box_, 4, y, 312, 14, kWhite);
        lv_obj_t* r = label(menu_box_, right.c_str(), f_.small, sel ? kInk : kGrey, 0, y);
        lv_obj_set_x(r, 316 - 8 - text_width(r));
        label(menu_box_, left.c_str(), f_.small, sel ? kInk : kWhite, 12, y);
    }
}

void ImxUI::render_feed() {
    if (!feed_bar_) return;
    PostItem* p = cur();
    char buf[96];
    if (!p) {
        lv_obj_add_flag(feed_img_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(feed_bar_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(lv_obj_get_parent(feed_count_), LV_OBJ_FLAG_HIDDEN);
        if (feed_batt_) lv_obj_add_flag(lv_obj_get_parent(feed_batt_), LV_OBJ_FLAG_HIDDEN);
        const char* m = feed_loading_ ? "Loading..."
                        : feed_failed_ ? "Can't reach the server.\nM opens the menu: check Server."
                        : memories_ ? "No memories today.\nPhotos return here next year."
                        : mine_only_ ? "You haven't posted yet.\nP takes a photo."
                        : "No photos yet.\nP takes the first one.";
        lv_label_set_text(feed_msg_, m);
        lv_obj_remove_flag(feed_msg_, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(feed_bar_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(lv_obj_get_parent(feed_count_), LV_OBJ_FLAG_HIDDEN);
    if (p->s) {
        lv_image_set_src(feed_img_, p->s);
        // fill the screen's width; a 4:3 photo loses a little top and bottom
        const int32_t ix = (320 - static_cast<int32_t>(p->s->header.w)) / 2;
        lv_obj_set_pos(feed_img_, ix, (170 - static_cast<int32_t>(p->s->header.h)) / 2);
        lv_obj_remove_flag(feed_img_, LV_OBJ_FLAG_HIDDEN);
        if (slide_dir_) {                           // the photo slides in from the side it came from
            anim_to(feed_img_, false, ix + slide_dir_ * 320, ix, 170);
            slide_dir_ = 0;
        }
        lv_obj_add_flag(feed_msg_, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(feed_img_, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(feed_msg_, "Loading the photo...");
        lv_obj_remove_flag(feed_msg_, LV_OBJ_FLAG_HIDDEN);
    }
    std::snprintf(buf, sizeof buf, "%d/%d%s", sel_ + 1, static_cast<int>(posts_.size()), more_ ? "+" : "");
    lv_label_set_text(feed_count_, buf);
    lv_obj_t* cp = lv_obj_get_parent(feed_count_);
    lv_obj_set_width(cp, text_width(feed_count_) + 16);
    lv_obj_set_x(cp, 316 - lv_obj_get_width(cp));
    update_battery();
    if (feed_batt_) {                                  // the battery, left of the counter
        lv_obj_t* bp = lv_obj_get_parent(feed_batt_);
        if (batt_text_.empty()) lv_obj_add_flag(bp, LV_OBJ_FLAG_HIDDEN);
        else {
            lv_label_set_text(feed_batt_, batt_text_.c_str());
            lv_obj_set_width(bp, text_width(feed_batt_) + 16);
            lv_obj_set_x(bp, lv_obj_get_x(cp) - 4 - lv_obj_get_width(bp));
            lv_obj_remove_flag(bp, LV_OBJ_FLAG_HIDDEN);
        }
    }
    std::string who = "@" + p->handle;
    std::string when = p->status == "live" ? ago(p->created) : "";
    if (p->status == "pending") when = "(waiting)";
    else if (p->status == "hidden") who += " (hidden)";
    else if (p->status == "hidden") when = "(hidden)";
    lv_obj_delete(feed_who_);
    feed_who_ = name_obj(feed_bar_, fit(who, 18), f_.small, p->style, kWhite, 8, 3);
    int32_t nx = 8 + name_width(feed_who_) + 5;
    lv_obj_clean(feed_badge_);
    lv_obj_set_x(feed_badge_, nx);
    {   // at most three tags here (dev, the text one and the item): the bar is short
        std::vector<std::string> two(p->tags.begin(), p->tags.begin() + std::min<size_t>(3, p->tags.size()));
        nx += tags_row(feed_badge_, two, 0, 1, p->fx);
    }
    lv_label_set_text(feed_time_, when.c_str());
    lv_obj_set_x(feed_time_, nx + 3);
    std::snprintf(buf, sizeof buf, "%d  K %d", p->likes, p->comments);
    lv_label_set_text(feed_stats_, buf);
    lv_obj_set_x(feed_stats_, 316 - 8 - text_width(feed_stats_));
    lv_obj_set_pos(feed_heart_, lv_obj_get_x(feed_stats_) - 15, 6);
    lv_obj_invalidate(feed_heart_);
    const bool confirming = lv_tick_get() < confirm_until_ && confirm_what_ == 2;
    const std::string cap = confirming ? "D again deletes your photo"
                            : p->caption.empty() ? "X more  OK zoom  L like  M menu" : p->caption;
    lv_label_set_text(feed_cap_, fit(cap, 38).c_str());
    lv_obj_set_style_text_color(feed_cap_, C(confirming ? kWhite : kGrey), 0);
}

void ImxUI::render_comments() {
    if (!com_box_) return;
    lv_obj_clean(com_box_);
    std::vector<std::pair<std::string, bool>> lines;   // text, is a name line
    for (const auto& c : comments_) {
        lines.emplace_back("@" + c.handle, true);
        for (const auto& l : wrap(c.text, kCols - 1)) lines.emplace_back(" " + l, false);
    }
    if (lines.empty()) lines.emplace_back(comments_loading_ ? "Loading..." : "Nobody has said anything yet.", false);
    const int rows = 6, n = static_cast<int>(lines.size());
    const int top = std::max(0, n - rows - comments_scroll_);
    comments_scroll_ = std::max(0, n - rows - top);
    for (int i = 0; i < rows && top + i < n; ++i)
        label(com_box_, lines[top + i].first.c_str(), f_.small, lines[top + i].second ? kGrey : kWhite, 8, i * 16);
}

// The open photo, fitted to the screen times the zoom, around (zx, zy); averaged when shrunk.
void ImxUI::render_zoom() {
    if (!zoom_img_ || !zoom_out_) return;
    if (!zoom_src_) return;
    const int w = static_cast<int>(zoom_src_->header.w), h = static_cast<int>(zoom_src_->header.h);
    const uint32_t sstride = zoom_src_->header.stride / 4, ostride = zoom_out_->header.stride / 4;
    const auto* src = reinterpret_cast<const uint32_t*>(zoom_src_->data);
    auto* out = reinterpret_cast<uint32_t*>(zoom_out_->data);
    const float fitk = std::min(320.0f / w, 170.0f / h), s = fitk * zoom_;
    const float hw = 160.0f / (s * w), hh = 85.0f / (s * h);
    zx_ = hw >= 0.5f ? 0.5f : std::clamp(zx_, hw, 1.0f - hw);
    zy_ = hh >= 0.5f ? 0.5f : std::clamp(zy_, hh, 1.0f - hh);
    const float ox = zx_ * w, oy = zy_ * h;
    const int box = s < 1.0f ? std::min(6, static_cast<int>(1.0f / s + 0.5f)) : 1;
    for (int y = 0; y < 170; ++y) {
        for (int x = 0; x < 320; ++x) {
            const float fx = (x + 0.5f - 160.0f) / s + ox, fy = (y + 0.5f - 85.0f) / s + oy;
            const int sx = static_cast<int>(fx), sy = static_cast<int>(fy);
            if (fx < 0 || fy < 0 || sx >= w || sy >= h) { out[y * ostride + x] = 0xFF000000u; continue; }
            if (box == 1) { out[y * ostride + x] = src[sy * sstride + sx] | 0xFF000000u; continue; }
            uint32_t r = 0, g = 0, b = 0, cnt = 0;
            for (int dy = 0; dy < box; ++dy) {
                const int yy = sy + dy - box / 2;
                if (yy < 0 || yy >= h) continue;
                for (int dx = 0; dx < box; ++dx) {
                    const int xx = sx + dx - box / 2;
                    if (xx < 0 || xx >= w) continue;
                    const uint32_t c = src[yy * sstride + xx];
                    r += (c >> 16) & 255; g += (c >> 8) & 255; b += c & 255; ++cnt;
                }
            }
            if (!cnt) cnt = 1;
            out[y * ostride + x] = 0xFF000000u | ((r / cnt) << 16) | ((g / cnt) << 8) | (b / cnt);
        }
    }
    if (scr_ == Scr::Edit) apply_edit_preview();
    lv_image_cache_drop(zoom_out_);
    lv_image_set_src(zoom_img_, zoom_out_);
    lv_obj_remove_flag(zoom_img_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(zoom_img_);
    char info[96];
    if (scr_ == Scr::Edit) {
        static const char* tools[5] = {"Look", "Brightness", "Contrast", "Colour", "Warmth"};
        const int vals[5] = {0, edit_.b, edit_.c, edit_.s, edit_.w};
        if (edit_tool_ == 0) std::snprintf(info, sizeof info, "< Look: %s >\nF X tool  Z C change  R reset  OK", *edit_.look ? edit_.look : "none");
        else std::snprintf(info, sizeof info, "< %s %+d >\nF X tool  Z C change  R reset  OK", tools[edit_tool_], vals[edit_tool_]);
        lv_label_set_text(zoom_info_, info);
        return;
    }
    if (scr_ == Scr::Review)
        std::snprintf(info, sizeof info, "OK use  R again  SPACE %d%%  ESC", static_cast<int>(zoom_ * 100 + 0.5f));
    else
        std::snprintf(info, sizeof info, "%d%%  OK zoom  %s  ESC back", static_cast<int>(zoom_ * 100 + 0.5f), zoom_ > 1.01f ? "FZXC move" : "Z/C next");
    lv_label_set_text(zoom_info_, info);
}

// ---------------------------------------------------------------- data

void ImxUI::drop_posts() {
    if (feed_img_) lv_obj_add_flag(feed_img_, LV_OBJ_FLAG_HIDDEN);
    if (grid_box_) lv_obj_clean(grid_box_);
    for (auto& p : posts_) { if (p.s) lv_draw_buf_destroy(p.s); if (p.t) lv_draw_buf_destroy(p.t); }
    posts_.clear();
    sel_ = 0;
}

void ImxUI::load_feed(bool more) {
    if (feed_loading_) return;
    feed_loading_ = true;
    feed_failed_ = false;
    if (!more) drop_posts();
    const int before = more && !posts_.empty() ? posts_.back().id : 0;
    if (memories_ && only_user_.empty()) api_->feed_memories(before);
    else if (following_ && only_user_.empty() && !mine_only_) api_->feed_following(before);
    else api_->feed(before, mine_only_ ? api_->handle() : only_user_);
    if (scr_ == Scr::Feed) render_feed();
    if (scr_ == Scr::Grid) render_grid();
}

// The shown photo and the next one are fetched; pictures far from the shown one are let go,
// so a long scroll doesn't fill a small device's memory.
void ImxUI::want_pictures() {
    for (int i = 0; i < static_cast<int>(posts_.size()); ++i) {
        PostItem& p = posts_[i];
        const int d = i - sel_;
        const bool on_page = grid_ && i / kGridPage == sel_ / kGridPage;
        if ((d >= -1 && d <= 1) || (on_page && !p.t)) {
            if (!p.s && !p.asked) { p.asked = true; api_->image(p.id, "s"); }
        } else if (std::abs(d) > 4 && p.s) {
            if (feed_img_ && lv_image_get_src(feed_img_) == p.s) lv_obj_add_flag(feed_img_, LV_OBJ_FLAG_HIDDEN);
            lv_draw_buf_destroy(p.s);
            p.s = nullptr;
            p.asked = false;
        }
    }
    if (more_ && !feed_loading_ && sel_ >= static_cast<int>(posts_.size()) - 2) load_feed(true);
}

void ImxUI::on_answer(const Answer& a) {
    using velvet::J;
    switch (a.kind) {
        case Req::Feed: {
            feed_loading_ = false;
            if (a.http != 200) { feed_failed_ = true; break; }
            const J j = velvet::json_parse(a.body);
            for (const J& o : j["posts"].a) {
                PostItem p;
                p.id = static_cast<int>(o["id"].n);
                p.handle = ascii(o["handle"].s);
                p.caption = ascii(o["caption"].s);
                p.status = o["status"].s;
                p.likes = static_cast<int>(o["likes"].n);
                p.created = static_cast<long>(o["created"].n);
                p.taken = static_cast<long>(o["taken"].n);
                p.camera = ascii(o["camera"].s);
                p.device = ascii(o["device"].s);
                p.badge = o["badge"].s;
                p.tags = tags_from(o);
                p.style = o["style"].s;
                p.fx = o["fx"].s;
                p.origin = ascii(o["origin"].s);
                p.w = static_cast<int>(o["w"].n);
                p.h = static_cast<int>(o["h"].n);
                p.comments = static_cast<int>(o["comments"].n);
                p.liked = o["liked"].b;
                bool have = false;
                for (const auto& q : posts_) have = have || q.id == p.id;
                if (!have && p.id > 0) posts_.push_back(p);
            }
            more_ = j["more"].b;
            want_pictures();
            break;
        }
        case Req::Image:
            if (a.tag == "s") {
                for (auto& p : posts_) {
                    if (p.id != a.id || p.s) continue;
                    if (a.http == 200) p.s = load_picture(a.body, 320, 240);
                    if (a.http == 200 && !p.t) p.t = load_picture(a.body, kTW, 200);
                    if (!p.s) p.asked = false;
                }
            } else if (scr_ == Scr::Zoom && a.id == zoom_id_) {
                if (zoom_src_) { lv_draw_buf_destroy(zoom_src_); zoom_src_ = nullptr; }
                if (a.http == 200) zoom_src_ = load_picture(a.body, 960, 720);
                if (zoom_src_) render_zoom();
                else if (zoom_info_) lv_label_set_text(zoom_info_, "Couldn't load this photo.  ESC back");
            }
            break;
        case Req::Like: {
            if (a.http != 200) { toast(error_text(a, "Couldn't like it")); break; }
            const J j = velvet::json_parse(a.body);
            for (auto& p : posts_) if (p.id == a.id) { p.likes = static_cast<int>(j["likes"].n); p.liked = j["liked"].b; }
            break;
        }
        case Req::Post: {
            comments_loading_ = false;
            if (a.http != 200) { toast(error_text(a, "Couldn't load the comments")); break; }
            const J j = velvet::json_parse(a.body);
            comments_.clear();
            for (const J& c : j["comments"].a) comments_.push_back({ascii(c["handle"].s), ascii(c["text"].s), c["style"].s});
            for (auto& p : posts_) if (p.id == a.id) p.comments = static_cast<int>(comments_.size());
            comments_scroll_ = 0;
            render_comments();
            render_detail();
            break;
        }
        case Req::Comment: {
            // it was shown at once when sent (see Scr::Comments): now mark it done, or take it back
            Outgoing o;
            if (!out_comments_.empty()) { o = out_comments_.front(); out_comments_.pop_front(); }
            const bool here = cur() && cur()->id == a.id;
            auto shown = std::find_if(comments_.begin(), comments_.end(),
                                      [&](const CommentItem& c) { return c.sending && c.text == ascii(o.text); });
            if (a.http == 201) {
                const J c = velvet::json_parse(a.body);
                if (here && shown != comments_.end()) *shown = {ascii(c["handle"].s), ascii(c["text"].s), c["style"].s, false};
            } else {
                if (here && shown != comments_.end()) {
                    comments_.erase(shown);
                    for (auto& p : posts_) if (p.id == a.id) p.comments = std::max(0, p.comments - 1);
                }
                if (here && scr_ == Scr::Comments && entry_.empty()) { entry_ = o.text; render_entry(); }   // the words back, to try again
                if (a.uncertain) toast("Comment may be posted.\nCheck before retrying.", 6000);
                else toast(error_text(a, "Comment not sent"));
            }
            if (here) render_comments();
            break;
        }
        case Req::Report:
            toast(a.http == 200 ? "Reported. Thank you." : error_text(a, "Couldn't report it"));
            break;
        case Req::Delete:
            if (a.http == 200) {
                for (size_t i = 0; i < posts_.size(); ++i) {
                    if (posts_[i].id != a.id) continue;
                    if (feed_img_) lv_obj_add_flag(feed_img_, LV_OBJ_FLAG_HIDDEN);
                    if (posts_[i].s) lv_draw_buf_destroy(posts_[i].s);
                    if (grid_box_) lv_obj_clean(grid_box_);
                    if (posts_[i].t) lv_draw_buf_destroy(posts_[i].t);
                    posts_.erase(posts_.begin() + static_cast<long>(i));
                    break;
                }
                sel_ = std::max(0, std::min(sel_, static_cast<int>(posts_.size()) - 1));
                toast("Deleted");
                want_pictures();
            } else {
                toast(error_text(a, "Couldn't delete it"));
            }
            break;
        case Req::Register:
            if (a.http == 201) {
                const J j = velvet::json_parse(a.body);
                api_->sign_in(j["handle"].s, j["token"].s);
                sync_me();
                entry_.clear();
                note_.clear();
                toast("Welcome, @" + j["handle"].s);
                show(Scr::Feed);
                load_feed(false);
            } else {
                note_ = error_text(a, "That name didn't work");
                render_entry();
            }
            break;
        case Req::Upload:
            uploading_ = false;
            if (a.http == 201) {
                const J j = velvet::json_parse(a.body);
                upload_caption_.clear();
                upload_retry_ = false;
                std::string message = j["status"].s == "pending" ? "Sent. It waits for a check." : "Posted";
                if (j["bits_earned"].n > 0)
                    message += "\n3 photos today: +" + std::to_string(static_cast<int>(j["bits_earned"].n)) + " BITS";
                else if (j["streak"]["current"].t == J::Num)
                    message += "\n" + std::to_string(static_cast<int>(j["streak"]["current"].n)) + " day streak";
                toast(message, 3500);
                if (scr_ == Scr::Feed || scr_ == Scr::Grid) {   // looking at photos: show the new one (elsewhere, leave them be)
                    memories_ = false;
                    mine_only_ = j["status"].s == "pending";   // a waiting photo shows only in your own list
                    only_user_.clear();
                    load_feed(false);
                }
            } else {
                // The photo is still here: the next camera press opens its caption again to retry.
                upload_retry_ = true;
                if (a.uncertain) toast("Photo may be posted.\nCheck your photos first.", 6000);
                else toast(error_text(a, "Photo not posted") + "\nP: try again", 4500);
            }
            break;
        case Req::Guidelines:
            if (a.http == 200) {
                const std::string t = ascii(velvet::json_parse(a.body)["text"].s);
                // json_lite turns "\n" into real new lines before ascii() sees them: split first
                const std::string raw = velvet::json_parse(a.body)["text"].s;
                if (!raw.empty()) {
                    rules_.clear();
                    size_t i = 0;
                    while (i <= raw.size()) {
                        size_t j = raw.find('\n', i);
                        if (j == std::string::npos) j = raw.size();
                        for (const auto& l : wrap(ascii(raw.substr(i, j - i)), kCols)) rules_.push_back(l);
                        if (j == i) rules_.push_back("");
                        i = j + 1;
                    }
                    render_rules();
                }
                (void)t;
            }
            break;
        case Req::Streak:
            streak_loading_ = false;
            streak_failed_ = a.http != 200;
            if (!streak_failed_) {
                const J j = velvet::json_parse(a.body);
                streak_current_ = static_cast<int>(j["current"].n);
                streak_best_ = static_cast<int>(j["best"].n);
                streak_posted_ = j["posted_today"].b;
                auto day_of = [](const std::string& d) -> long {      // "YYYY-MM-DD" -> days since 1970
                    std::tm tm{};
                    if (std::sscanf(d.c_str(), "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) != 3) return -1;
                    tm.tm_year -= 1900; tm.tm_mon -= 1;
                    return static_cast<long>(timegm(&tm) / 86400);
                };
                streak_today_ = day_of(j["today"].s);
                streak_year_.assign(371, 0);
                streak_total_ = 0;
                if (j["counts"].t == J::Obj) {
                    for (const auto& kv : j["counts"].o) {
                        const long back = streak_today_ - day_of(kv.first);
                        if (back < 0 || back >= 371) continue;
                        const int n = static_cast<int>(kv.second.n);
                        streak_year_[static_cast<size_t>(back)] = static_cast<uint8_t>(std::min(n, 255));
                        streak_total_ += n;
                    }
                } else {                                                 // an older server: the last 35 days, 1 each
                    for (const J& d : j["days"].a) {
                        const long back = streak_today_ - day_of(d.s);
                        if (back >= 0 && back < 371) { streak_year_[static_cast<size_t>(back)] = 1; ++streak_total_; }
                    }
                }
            }
            if (scr_ == Scr::Streak) render_streak();
            break;
        case Req::Me:
            if (a.http == 200) {                       // a v1.3 server says how many messages wait
                const J j = velvet::json_parse(a.body);
                v13_ = j["unread"].t == J::Num ? 1 : 0;
                // v1.9: only the CardputerZero that made the account says which model it is; a
                // second one signed in later takes the account's (older servers: as before)
                original_ = j["original_device"].t != J::Bool || j["original_device"].b;
                const std::string dev = api_->device(), acct = j["device"].s;
                if (!original_) { if (!acct.empty() && acct != dev) api_->set_device(acct); }
                else if (!dev.empty() && dev != acct && j["device"].t == J::Str) api_->me_set("{\"device\":\"" + json_escape(dev) + "\"}");
                unread_ = v13_ == 1 ? static_cast<int>(j["unread"].n) + static_cast<int>(j["group_unread"].n) : 0;   // v1.12: groups too
                if (j["posts"].t == J::Num) { my_posts_ = static_cast<int>(j["posts"].n); my_followers_ = static_cast<int>(j["followers"].n); }
                // every badge I have (drop prizes included), when the server lists them
                if (j["owned"].t == J::Arr && !j["owned"].a.empty()) {
                    my_owned_.clear();
                    for (const J& o : j["owned"].a) my_owned_.push_back(o.s);
                    if (scr_ == Scr::Badges) show(Scr::Badges);
                }
                // v1.5: badges earned since the last look, named once
                std::string fresh;
                int count = 0;
                for (const J& b : j["new_badges"].a) {
                    const TagLook* t = tag_look(b.s);
                    if (!t) continue;
                    if (std::find(my_owned_.begin(), my_owned_.end(), b.s) == my_owned_.end()) my_owned_.push_back(b.s);
                    fresh += (count++ ? ", " : "") + std::string(t->text);
                }
                if (count) {
                    toast((count > 1 ? "New badges: " : "New badge: ") + fresh + (count > 1 ? "\nWear one in Account > Badges" : "\nWear it in Account > Badges"), 6000);
                    sound_->play(Sfx::Open);
                    if (scr_ == Scr::Badges) show(Scr::Badges);
                }
                if (scr_ == Scr::Menu) render_menu();
            }
            break;
        case Req::Chats: {
            chats_loading_ = false;
            chats_note_.clear();
            if (a.http == 200) {
                const J j = velvet::json_parse(a.body);
                const std::string keep = chat_key(static_cast<size_t>(std::max(0, chats_sel_)));
                chats_.clear();
                for (const J& c : j["chats"].a) {
                    ChatRow r;
                    r.with.handle = ascii(c["with"]["handle"].s);
                    r.with.style = c["with"]["style"].s;
                    r.with.fx = c["with"]["fx"].s;
                    r.with.tags = tags_from(c["with"]);
                    r.last = ascii(c["last"]["text"].s);
                    r.last_mine = c["last"]["mine"].b;
                    r.when = static_cast<long>(c["last"]["created"].n);
                    r.unread = static_cast<int>(c["unread"].n);
                    if (!r.with.handle.empty()) chats_.push_back(r);
                }
                rebuild_chat_order();
                for (size_t i = 0; i < chat_order_.size(); ++i) if (!keep.empty() && chat_key(i) == keep) chats_sel_ = static_cast<int>(i);
            } else {
                chats_.clear();
                rebuild_chat_order();
                chats_note_ = v13_error(a, "Couldn't load your messages");
            }
            if (scr_ == Scr::Chats) render_chats();
            break;
        }
        case Req::Groups: {
            const std::string keep = chat_key(static_cast<size_t>(std::max(0, chats_sel_)));
            groups_.clear();
            if (a.http == 200) {
                const J j = velvet::json_parse(a.body);
                for (const J& g : j["groups"].a) {
                    GroupRow r;
                    r.id = static_cast<int>(g["id"].n);
                    r.name = ascii(g["name"].s);
                    r.count = static_cast<int>(g["count"].n);
                    r.unread = static_cast<int>(g["unread"].n);
                    if (g["last"].t == J::Obj) {
                        r.last = ascii(g["last"]["text"].s);
                        r.last_from = ascii(g["last"]["from"].s);
                        r.last_mine = g["last"]["mine"].b;
                        r.when = static_cast<long>(g["last"]["created"].n);
                    } else {
                        r.when = static_cast<long>(g["created"].n);
                    }
                    if (r.id > 0 && !r.name.empty()) groups_.push_back(r);
                }
            }                                                     // an older server has none: the list just shows no groups
            rebuild_chat_order();
            for (size_t i = 0; i < chat_order_.size(); ++i) if (!keep.empty() && chat_key(i) == keep) chats_sel_ = static_cast<int>(i);
            if (scr_ == Scr::Chats) render_chats();
            break;
        }
        case Req::GroupChat: {
            if (scr_ != Scr::Chat || group_id_ == 0 || a.tag != std::to_string(group_id_)) break;
            chat_loading_ = false;
            if (a.http == 200) {
                const J j = velvet::json_parse(a.body);
                if (!j["name"].s.empty()) group_name_ = ascii(j["name"].s);
                group_count_ = static_cast<int>(j["count"].n);
                chat_can_send_ = true;
                chat_note_.clear();
                std::vector<int> t0, h0;
                const int before = chat_layout(t0, h0);
                const int newest = msgs_.empty() ? 0 : msgs_.back().id;
                int got = 0;
                for (const J& m : j["messages"].a) {
                    MsgItem it;
                    it.id = static_cast<int>(m["id"].n);
                    it.text = ascii(m["text"].s);
                    it.from = ascii(m["from"].s);
                    it.mine = m["mine"].t == J::Bool ? m["mine"].b : m["from"].s == api_->handle();
                    it.created = static_cast<long>(m["created"].n);
                    ++got;
                    if (add_message(it) && it.id > newest && newest > 0 && !it.mine) sound_->play(Sfx::Open);
                }
                if (got < 50 && (a.id > 0 || msgs_.size() <= static_cast<size_t>(got))) chat_no_more_ = true;
                if (a.id == 0 && chat_scroll_ > 0) {
                    std::vector<int> t1, h1;
                    chat_scroll_ += chat_layout(t1, h1) - before;
                }
            } else if (a.http == 404) {                    // not in it any more (left, or taken out)
                chat_note_ = "You are not in this group any more.";
                chat_dead_ = true;
                chat_can_send_ = false;
            } else if (msgs_.empty()) {
                chat_note_ = v13_error(a, "Couldn't load the group");
            }
            render_chat();
            render_entry();
            break;
        }
        case Req::GroupSend: {
            // shown at once when sent (see Scr::Chat) with a stand-in id: swap in the real one, or take it back
            Outgoing o;
            if (!out_msgs_.empty()) { o = out_msgs_.front(); out_msgs_.pop_front(); }
            const bool here = scr_ == Scr::Chat && group_id_ != 0 && a.tag == std::to_string(group_id_);
            if (here) msgs_.erase(std::remove_if(msgs_.begin(), msgs_.end(), [&](const MsgItem& m) { return m.id == o.local_id; }), msgs_.end());
            if (a.http == 201 || a.http == 200) {
                const J m = velvet::json_parse(a.body);
                MsgItem it;
                it.id = static_cast<int>(m["id"].n);
                it.text = ascii(m["text"].s);
                it.from = api_->handle();
                it.mine = true;
                it.created = static_cast<long>(m["created"].n);
                if (here && it.id > 0) add_message(it);
            } else {
                if (here && entry_.empty()) { entry_ = o.text; render_entry(); }   // the words back, to try again
                if (a.uncertain) toast("Message may be sent.\nCheck before retrying.", 6000);
                else toast(v13_error(a, "Message not sent"));
            }
            if (here) render_chat();
            break;
        }
        case Req::GroupCreate:
            if (a.http == 201 || a.http == 200) {
                const J g = velvet::json_parse(a.body);
                const int gid = static_cast<int>(g["id"].n);
                if (gid > 0 && std::none_of(groups_.begin(), groups_.end(), [gid](const GroupRow& r) { return r.id == gid; })) {
                    GroupRow r;                                   // in the list straight away, before Messages reloads
                    r.id = gid;
                    r.name = ascii(g["name"].s);
                    r.count = static_cast<int>(g["count"].n);
                    r.when = static_cast<long>(g["created"].n);
                    if (!r.name.empty()) groups_.push_back(r);
                }
                if (scr_ == Scr::GroupNew && gid > 0) {
                    entry_.clear();
                    open_group(static_cast<int>(g["id"].n), ascii(g["name"].s), static_cast<int>(g["count"].n));
                }
            } else if (scr_ == Scr::GroupNew) {
                note_ = v13_error(a, "Couldn't make the group");
                render_entry();
            }
            break;
        case Req::GroupLeave:
            if (a.http != 200) {                                  // still in it: say so and show it again
                toast(v13_error(a, "Couldn't leave the group"));
                api_->groups();
            }
            break;
        case Req::Chat: {
            if (scr_ != Scr::Chat || a.tag != chat_with_.handle) break;
            chat_loading_ = false;
            if (a.http == 200) {
                const J j = velvet::json_parse(a.body);
                if (!j["with"]["handle"].s.empty()) { chat_with_.style = j["with"]["style"].s; chat_with_.fx = j["with"]["fx"].s; chat_with_.tags = tags_from(j["with"]); }
                chat_blocked_ = j["blocked"].b;
                chat_can_send_ = j["can_send"].t == J::Bool ? j["can_send"].b : true;
                chat_note_.clear();
                std::vector<int> t0, h0;
                const int before = chat_layout(t0, h0);
                const int newest = msgs_.empty() ? 0 : msgs_.back().id;
                int got = 0;
                for (const J& m : j["messages"].a) {
                    MsgItem it;
                    it.id = static_cast<int>(m["id"].n);
                    it.text = ascii(m["text"].s);
                    it.mine = m["mine"].t == J::Bool ? m["mine"].b : m["from"].s == api_->handle();
                    it.created = static_cast<long>(m["created"].n);
                    ++got;
                    if (add_message(it) && it.id > newest && newest > 0 && !it.mine) sound_->play(Sfx::Open);
                }
                sync_reactions();
                if (got < 50 && (a.id > 0 || msgs_.size() <= static_cast<size_t>(got))) chat_no_more_ = true;   // the start of the talk is here
                if (a.id == 0 && chat_scroll_ > 0) {       // reading further up: stay on the same lines
                    std::vector<int> t1, h1;
                    chat_scroll_ += chat_layout(t1, h1) - before;
                }
            } else if (a.http == 404 || a.http == 405 || msgs_.empty()) {
                chat_note_ = v13_error(a, "Couldn't load the messages");
                if (a.http == 404 || a.http == 405) { chat_dead_ = true; chat_can_send_ = false; }   // nothing to ask again for
            }
            render_chat();
            render_entry();
            break;
        }
        case Req::Send: {
            // shown at once when sent (see Scr::Chat) with a stand-in id: swap in the real one, or take it back
            Outgoing o;
            if (!out_msgs_.empty()) { o = out_msgs_.front(); out_msgs_.pop_front(); }
            const bool here = scr_ == Scr::Chat && a.tag == chat_with_.handle;
            if (here) msgs_.erase(std::remove_if(msgs_.begin(), msgs_.end(), [&](const MsgItem& m) { return m.id == o.local_id; }), msgs_.end());
            if (a.http == 201 || a.http == 200) {
                const J m = velvet::json_parse(a.body);
                MsgItem it;
                it.id = static_cast<int>(m["id"].n);
                it.text = ascii(m["text"].s);
                it.mine = true;
                it.created = static_cast<long>(m["created"].n);
                if (here && it.id > 0) add_message(it);
            } else {
                if (here && entry_.empty()) { entry_ = o.text; render_entry(); }   // the words back, to try again
                if (a.uncertain) toast("Message may be sent.\nCheck before retrying.", 6000);
                else toast(v13_error(a, "Message not sent"));
            }
            if (here) render_chat();
            break;
        }
        case Req::Reactions: {
            if (scr_ != Scr::Chat || a.tag != chat_with_.handle || a.http != 200) break;
            const J j = velvet::json_parse(a.body);
            for (const J& id : j["ids"].a) {
                const int mid = static_cast<int>(id.n);
                for (auto& m : msgs_) if (m.id == mid) {
                    m.my_reaction.clear(); m.their_reaction.clear();
                    const std::string key = std::to_string(mid);
                    for (const J& r : j["reactions"][key.c_str()].a) {
                        if (r["mine"].b) m.my_reaction = r["reaction"].s;
                        else m.their_reaction = r["reaction"].s;
                    }
                }
            }
            render_chat();
            break;
        }
        case Req::React:
            if (a.http != 200) toast(error_text(a, "Couldn't react"));
            if (scr_ == Scr::Chat) sync_reactions();
            break;
        case Req::MsgReport:
            toast(a.http == 200 ? "Reported. Thank you." : v13_error(a, "Couldn't report it"));
            break;
        case Req::Block:
            if (a.http == 200) {
                const bool on = velvet::json_parse(a.body)["blocked"].b;
                toast((on ? "Blocked @" : "Unblocked @") + a.tag);
                if (a.tag == person_.handle) {
                    person_.blocked = on;
                    if (on) { if (person_.followed) --person_.followers; person_.followed = false; person_.can_message = 0; }
                    api_->user(a.tag);                 // the counts and what is allowed now
                    if (scr_ == Scr::Profile) show(Scr::Profile);
                }
            } else toast(v13_error(a, "Couldn't do that"));
            break;
        case Req::LoginStart: {
            if (scr_ != Scr::SignIn || signin_state_ != 0) break;
            const J j = velvet::json_parse(a.body);
            if (a.http == 201 && j["id"].s.size() == 20 && j["code"].s.size() == 8) {
                signin_id_ = j["id"].s;
                signin_secret_ = j["secret"].s;
                signin_code_ = j["code"].s;
                const long secs = std::max(30L, std::min(600L, static_cast<long>(j["expires"].n) - static_cast<long>(time(nullptr))));
                signin_until_ = lv_tick_get() + static_cast<uint32_t>(secs > 30 ? secs : 180) * 1000;
                signin_polled_ = lv_tick_get();
                signin_state_ = 1;
            } else {
                signin_state_ = 2;
                signin_msg_ = a.http == 201 ? "This server can't sign a CardputerZero in this way yet."
                                            : error_text(a, "Couldn't get a code");
            }
            show(Scr::SignIn);
            break;
        }
        case Req::KeyCheck: {
            if (scr_ != Scr::KeyIn || a.tag != entry_) break;
            const J j = velvet::json_parse(a.body);
            if (a.http == 200 && !j["handle"].s.empty()) {
                api_->sign_in(j["handle"].s, a.tag);
                entry_.clear(); note_.clear();
                sync_me();
                sound_->play(Sfx::Success);
                toast("Welcome back, @" + j["handle"].s);
                show(Scr::Feed);
                load_feed(false);
            } else {
                note_ = a.http == 401 || a.http == 403 ? "That key wasn't accepted" : error_text(a, "Couldn't check the key");
                render_entry();
            }
            break;
        }
        case Req::LoginPoll: {
            if (scr_ != Scr::SignIn || signin_state_ != 1 || a.tag != signin_id_) break;
            const J j = velvet::json_parse(a.body);
            if (a.http == 200 && j["status"].s == "ok" && !j["token"].s.empty()) {
                api_->sign_in(j["handle"].s, j["token"].s);
                signin_id_.clear(); signin_secret_.clear(); signin_code_.clear();
                sync_me();
                sound_->play(Sfx::Success);
                toast("Welcome back, @" + j["handle"].s);
                show(Scr::Feed);
                load_feed(false);
            } else if ((a.http == 200 && j["status"].s == "expired") || a.http == 404 || a.http == 403) {
                signin_state_ = 2;
                signin_msg_ = "That code ran out. Press OK for a new one.";
                show(Scr::SignIn);
            }                                             // waiting, or no network for a moment: ask again
            break;
        }
        case Req::LoginApprove:
            if (scr_ != Scr::Approve || a.tag != login_id_) break;
            if (a.http == 200) {
                approve_state_ = 2;
                sound_->play(Sfx::Open);
            } else {
                approve_state_ = 3;
                const std::string e = v13_error(a, "Couldn't sign the browser in");
                approve_msg_ = e == kNoV13 ? e + "."
                               : a.http == 404 ? "That code has run out. Reload the page in the browser and scan the new one."
                               : a.http == 409 ? "That code was already used. Reload the page in the browser for a new one."
                               : e;
            }
            show(Scr::Approve);
            break;
        case Req::DropInfo:
            if (a.http == 200) {
                const J d = velvet::json_parse(a.body);
                drop_bits_ = static_cast<int>(d["bits"].n);
                drop_cost_ = static_cast<int>(d["cost"].n);
                drop_refund_ = static_cast<int>(d["refund"].n);
                drop_free_ = d["free"].b;
                drop_next_ = static_cast<long>(d["next_free"].n);
                drop_pity_left_ = d["pity_left"].t == J::Num ? static_cast<int>(d["pity_left"].n) : -1;
                drop_loaded_ = true;
            } else toast(error_text(a, "Couldn't reach the server"));
            if (scr_ == Scr::Drop && drop_state_ <= 1) show(Scr::Drop);
            break;
        case Req::DropOpen:
            if (a.http == 200) {
                const J d = velvet::json_parse(a.body);
                drop_strip_.clear();
                for (const J& c : d["strip"].a) {
                    DropCard dc;
                    dc.id = c["id"].s; dc.label = c["label"].s; dc.tier = c["tier"].s;
                    dc.color = static_cast<uint32_t>(std::strtoul(c["color"].s.c_str(), nullptr, 16));
                    drop_strip_.push_back(dc);
                }
                drop_stop_ = static_cast<int>(d["stop"].n);
                if (drop_stop_ >= 0 && drop_stop_ < static_cast<int>(drop_strip_.size())) drop_prize_ = drop_strip_[drop_stop_];
                drop_new_ = d["new"].b;
                drop_got_ = static_cast<int>(d["refund"].n);
                drop_bits_ = static_cast<int>(d["bits"].n);
                drop_free_ = d["free"].b;
                drop_pity_left_ = d["pity_left"].t == J::Num ? static_cast<int>(d["pity_left"].n) : -1;
                drop_jitter_ = static_cast<float>(static_cast<int>(lv_tick_get() % 41) - 20);   // lands somewhere on the card
                drop_last_card_ = -1;
                drop_state_ = 2;
                drop_at_ = lv_tick_get();
                sound_->play(Sfx::Swoosh);
                // the prize is mine now: into the Badges list straight away (the server agrees on the next look)
                if (!drop_prize_.id.empty() && std::find(my_owned_.begin(), my_owned_.end(), drop_prize_.id) == my_owned_.end())
                    my_owned_.push_back(drop_prize_.id);
                api_->me();
            } else {
                drop_state_ = 0;
                toast(error_text(a, "Couldn't open it"));
                api_->drop_info();
            }
            if (scr_ == Scr::Drop) show(Scr::Drop);
            break;
        case Req::AppInfo:
            if (a.http == 200) {
                const J j = velvet::json_parse(a.body);
                maybe_update(j["version"].s);
            }
            break;
        case Req::Egg:
            egg_code_ = a.http == 200 ? ascii(velvet::json_parse(a.body)["code"].s) : "(no code here yet)";
            if (about_) lv_obj_invalidate(about_);
            break;
        case Req::FollowList: {
            for (auto& view : follow_views_) {
                if (view.serial != a.id) continue;
                view.loading = false;
                if (a.http == 200) {
                    const J found = velvet::json_parse(a.body);
                    for (const J& u : found["users"].a) {
                        Person q;
                        q.handle = ascii(u["handle"].s); q.device = u["device"].s; q.badge = u["badge"].s; q.style = u["style"].s;
                        q.tags = tags_from(u); q.fx = u["fx"].s;
                        q.posts = static_cast<int>(u["posts"].n); q.followers = static_cast<int>(u["followers"].n);
                        q.following = static_cast<int>(u["following"].n); q.followed = u["followed"].b;
                        view.users.push_back(q);
                    }
                    view.next = found["next"].s;
                    view.error.clear();
                } else view.error = error_text(a, "Couldn't load people");
                break;
            }
            if (scr_ == Scr::FollowList) render_follow_list();
            break;
        }
        case Req::Users: {
            people_loading_ = false;
            people_.clear();
            const J found = velvet::json_parse(a.http == 200 ? a.body : "{}");   // kept alive for the loop below
            if (a.http == 200) for (const J& u : found["users"].a) {
                Person q;
                q.handle = ascii(u["handle"].s); q.device = u["device"].s; q.badge = u["badge"].s; q.style = u["style"].s;
                q.tags = tags_from(u);
                q.fx = u["fx"].s;
                q.posts = static_cast<int>(u["posts"].n); q.followers = static_cast<int>(u["followers"].n);
                q.following = static_cast<int>(u["following"].n); q.followed = u["followed"].b;
                people_.push_back(q);
            } else if (a.http == 404) toast("This server has no people search yet");
            else if (a.http == 0) toast("Can't reach the server");
            people_sel_ = 0;
            render_people();
            break;
        }
        case Req::User:
            if (a.http == 200) {
                const Person got = person_from(a.body);
                if (got.handle == api_->handle()) take_me(got);
                if (a.tag == person_.handle || person_.handle.empty()) {   // not my own page's answer over someone else's
                    person_ = got;
                    if (scr_ == Scr::Profile) show(Scr::Profile);
                }
            } else if (scr_ == Scr::Profile && a.tag == person_.handle) {
                if (a.http == 404) { toast("Nobody called @" + a.tag + " here"); leave_profile(); }
                else toast(error_text(a, "Couldn't open that page"));
            }
            break;
        case Req::Follow:
            if (a.http == 200) {
                const J j = velvet::json_parse(a.body);
                if (a.tag == person_.handle) { person_.followers = static_cast<int>(j["followers"].n); person_.followed = j["followed"].b; }
                if (scr_ == Scr::Profile) render_profile();
            } else {
                toast(capital(error_text(a, "Couldn't do that")));
                if (a.tag == person_.handle) api_->user(a.tag);          // put back what was shown too early
            }
            break;
        case Req::MeSet:
            if (a.http == 200) {
                const Person me = person_from(a.body);
                if (!me.handle.empty() && scr_ == Scr::Handle && renaming_) {
                    api_->set_handle(me.handle);
                    renaming_ = false;
                    entry_.clear();
                    note_.clear();
                    toast("You are @" + me.handle + " now", 3500);
                    show(Scr::Menu);
                }
                if (!me.handle.empty()) {
                    const bool more = me.owned.size() > my_owned_.size();
                    take_me(me);
                    if (scr_ == Scr::Fx) show(Scr::Fx);
                    if (scr_ == Scr::Code) { toast(more ? "Badge added" : "You already had that one", 3500); entry_.clear(); badges_sel_ = 0; show(Scr::Badges); }
                    else if (scr_ == Scr::Badges) show(Scr::Badges);
                    else if (scr_ == Scr::Menu) render_menu();
                }
            } else if (scr_ == Scr::Code || (scr_ == Scr::Handle && renaming_)) { note_ = error_text(a, "That didn't work"); render_entry(); }
            else if (scr_ == Scr::Fx) {                // e.g. 403: the holographic effect is for Kickstarter backers
                const std::string e = error_text(a, "Couldn't change it");
                toast(a.http == 404 || a.http == 405 || e.rfind("send \"", 0) == 0 ? "This server has no badge effects yet" : capital(e), 4000);
                my_fx_ = fx_before_;
                show(Scr::Fx);
            }
            else if (a.http != 404 && a.http != 405 && scr_ == Scr::Style) toast(error_text(a, "Couldn't change it"));
            break;
    }
    if (scr_ == Scr::Feed) render_feed();
    if (scr_ == Scr::Grid) render_grid();
}

// A page of six small pictures; the chosen one has a white frame.
void ImxUI::render_grid() {
    if (!grid_box_) return;
    lv_obj_clean(grid_box_);
    const int n = static_cast<int>(posts_.size());
    char buf[64];
    if (n == 0) {
        lv_label_set_text(feed_msg_, feed_loading_ ? "Loading..." : feed_failed_ ? "Can't reach the server.\nM opens the menu: check Server." : "No photos here yet.");
        lv_obj_remove_flag(feed_msg_, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(feed_count_, "0");
        lv_label_set_text(feed_cap_, "");
        return;
    }
    lv_obj_add_flag(feed_msg_, LV_OBJ_FLAG_HIDDEN);
    sel_ = std::max(0, std::min(n - 1, sel_));
    const int first = sel_ / kGridPage * kGridPage;
    for (int k = 0; k < kGridPage && first + k < n; ++k) {
        const PostItem& p = posts_[first + k];
        const int32_t x = 5 + (k % kGridCols) * (kTW + 5), y = 2 + (k / kGridCols) * (kTH + 4);
        const bool sel = first + k == sel_;
        lv_obj_t* cell = pill(grid_box_, x - 2, y - 2, kTW + 4, kTH + 4, sel ? kWhite : kBg, 4);
        lv_obj_t* win = pill(cell, 2, 2, kTW, kTH, kDark, 3);   // the picture's window: crops what sticks out
        lv_obj_set_style_clip_corner(win, true, 0);
        if (p.t) {
            lv_obj_t* im = lv_image_create(win);
            lv_image_set_src(im, p.t);
            lv_obj_set_pos(im, (kTW - static_cast<int32_t>(p.t->header.w)) / 2, (kTH - static_cast<int32_t>(p.t->header.h)) / 2);
        }
    }
    const PostItem& c = posts_[sel_];
    std::snprintf(buf, sizeof buf, "%d/%d%s", sel_ + 1, n, more_ ? "+" : "");
    lv_label_set_text(feed_count_, buf);
    lv_obj_t* cp = lv_obj_get_parent(feed_count_);
    lv_obj_set_width(cp, text_width(feed_count_) + 16);
    lv_obj_set_x(cp, 316 - lv_obj_get_width(cp));
    std::snprintf(buf, sizeof buf, "@%s  L %d  K %d", c.handle.c_str(), c.likes, c.comments);
    lv_label_set_text(feed_cap_, fit(std::string(buf) + (only_user_.empty() ? "   OK open" : "   U all"), 38).c_str());
}

// The photo's full description: caption, when and with what it was taken, likes, comments.
void ImxUI::open_detail() {
    PostItem* p = cur();
    if (!p || !page_ || scr_ != Scr::Feed) return;
    if (!detail_) {
        detail_ = pill(page_, 2, 170, 316, 146, kDark, 10);
        lv_obj_set_style_border_color(detail_, C(kWhite), 0);
        lv_obj_set_style_border_width(detail_, 1, 0);
    }
    detail_open_ = true;
    detail_top_ = 0;
    comments_.clear();
    comments_loading_ = true;
    api_->post(p->id);
    render_detail();
    lv_obj_move_foreground(detail_);
    anim_to(detail_, true, 170, 22, 200);
}

void ImxUI::close_detail() {
    if (!detail_ || !detail_open_) return;
    detail_open_ = false;
    anim_to(detail_, true, lv_obj_get_y(detail_), 170, 160);
}

void ImxUI::render_detail() {
    PostItem* p = cur();
    if (!detail_ || !detail_open_ || !p) return;
    lv_obj_clean(detail_);
    std::vector<std::pair<std::string, uint32_t>> lines;
    char b[96];
    for (const auto& l : wrap(p->caption.empty() ? "(no caption)" : p->caption, 37)) lines.emplace_back(l, p->caption.empty() ? kFaint : kWhite);
    lines.emplace_back("", kGrey);
    std::snprintf(b, sizeof b, "Posted  %s", stamp(p->created, false).c_str());
    lines.emplace_back(b, kGrey);
    if (p->taken > 0) { std::snprintf(b, sizeof b, "Taken   %s", stamp(p->taken, true).c_str()); lines.emplace_back(b, kGrey); }
    if (!p->device.empty()) {
        std::snprintf(b, sizeof b, "Model   %s", unit_words(p->device));
        lines.emplace_back(b, p->badge.empty() ? kGrey : kGreen);
    }
    if (!p->camera.empty()) { std::snprintf(b, sizeof b, "Camera  %.28s", p->camera.c_str()); lines.emplace_back(b, kGrey); }
    if (!p->origin.empty()) { std::snprintf(b, sizeof b, "From    %.28s", p->origin.c_str()); lines.emplace_back(b, kGrey); }
    if (p->w > 0) { std::snprintf(b, sizeof b, "Size    %d x %d", p->w, p->h); lines.emplace_back(b, kGrey); }
    std::snprintf(b, sizeof b, "Likes   %d%s", p->likes, p->liked ? "  (you too)" : "");
    lines.emplace_back(b, kGrey);
    lines.emplace_back("", kGrey);
    if (comments_loading_) lines.emplace_back("Loading the comments...", kFaint);
    else if (comments_.empty()) lines.emplace_back("No comments yet. K writes one.", kFaint);
    for (const auto& c : comments_) {
        lines.emplace_back("@" + c.handle, kGrey);
        for (const auto& l : wrap(c.text, 36)) lines.emplace_back(" " + l, kWhite);
    }
    const int rows = 7, n = static_cast<int>(lines.size());
    detail_top_ = std::max(0, std::min(std::max(0, n - rows), detail_top_));
    std::snprintf(b, sizeof b, "@%s", p->handle.c_str());
    lv_obj_t* dn = name_obj(detail_, b, f_.mid, p->style, kWhite, 10, 5);
    tags_row(detail_, p->tags, 10 + name_width(dn) + 6, 8, p->fx);
    lv_obj_t* hint = label(detail_, detail_top_ + rows < n ? "X more  F up" : "F back up", f_.small, kFaint, 0, 7);
    lv_obj_set_x(hint, 316 - 10 - text_width(hint));
    for (int i = 0; i < rows && detail_top_ + i < n; ++i)
        label(detail_, lines[detail_top_ + i].first.c_str(), f_.small, lines[detail_top_ + i].second, 10, 26 + i * 16);
    if (n > rows) {
        const int32_t track = rows * 16, th = std::max<int32_t>(10, track * rows / n);
        pill(detail_, 310, 26 + (track - th) * detail_top_ / std::max(1, n - rows), 2, th, kGrey);
    }
}

// The battery's charge, read from the system at most twice a minute.
void ImxUI::update_battery() {
    if (batt_at_ && lv_tick_elaps(batt_at_) < 30000) return;
    batt_at_ = lv_tick_get() ? lv_tick_get() : 1;
    batt_text_.clear();
    std::error_code ec;
    for (const auto& d : std::filesystem::directory_iterator("/sys/class/power_supply", ec)) {
        auto read = [&](const char* name) {
            std::string s;
            if (FILE* f = std::fopen((d.path().string() + "/" + name).c_str(), "r")) {
                char b[32] = {0};
                if (std::fgets(b, sizeof b, f)) s = b;
                std::fclose(f);
            }
            while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
            return s;
        };
        if (read("type") != "Battery") continue;
        const std::string cap = read("capacity");
        if (cap.empty()) continue;
        batt_text_ = cap + "%" + (read("status") == "Charging" ? "+" : "");
        break;
    }
}

// The edit, on the screen-sized copy: the same maths the server applies to the real photo
// (API.md v1.4), so what is seen here is what gets posted.
void ImxUI::apply_edit_preview() {
    if (!zoom_out_) return;
    const EditSet& e = edit_;
    if (!e.b && !e.c && !e.s && !e.w && !e.ta) return;
    auto* px = reinterpret_cast<uint32_t*>(zoom_out_->data);
    const uint32_t stride = zoom_out_->header.stride / 4;
    const float kb = 1 + e.b / 100.0f, kc = 1 + e.c / 100.0f, ks = 1 + e.s / 100.0f, a = e.ta / 100.0f;
    const float sh[3] = {static_cast<float>((e.sh >> 16) & 255) - 128, static_cast<float>((e.sh >> 8) & 255) - 128, static_cast<float>(e.sh & 255) - 128};
    const float hi[3] = {static_cast<float>((e.hi >> 16) & 255) - 128, static_cast<float>((e.hi >> 8) & 255) - 128, static_cast<float>(e.hi & 255) - 128};
    auto cl = [](float v) { return v < 0 ? 0.0f : v > 255 ? 255.0f : v; };
    for (int y = 0; y < 170; ++y) {
        for (int x = 0; x < 320; ++x) {
            const uint32_t p = px[y * stride + x];
            float c[3] = {static_cast<float>((p >> 16) & 255), static_cast<float>((p >> 8) & 255), static_cast<float>(p & 255)};
            for (float& v : c) v = cl(v * kb);
            for (float& v : c) v = cl((v - 128) * kc + 128);
            float g = 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
            for (float& v : c) v = cl(g + (v - g) * ks);
            c[0] = cl(c[0] + 0.4f * e.w);
            c[2] = cl(c[2] - 0.4f * e.w);
            if (e.ta) {
                const float L = (0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]) / 255.0f;
                for (int k = 0; k < 3; ++k) c[k] = cl(c[k] + a * ((1 - L) * sh[k] + L * hi[k]));
            }
            px[y * stride + x] = 0xFF000000u | (static_cast<uint32_t>(c[0] + 0.5f) << 16) | (static_cast<uint32_t>(c[1] + 0.5f) << 8) | static_cast<uint32_t>(c[2] + 0.5f);
        }
    }
}

std::string ImxUI::edit_header() const {
    const EditSet& e = edit_;
    if (!e.b && !e.c && !e.s && !e.w && !e.ta) return "";
    char b[120];
    std::snprintf(b, sizeof b, "b=%d,c=%d,s=%d,w=%d,ta=%d,sh=%06x,hi=%06x", e.b, e.c, e.s, e.w, e.ta, e.sh, e.hi);
    std::string h = b;
    if (*e.look) h += std::string(",p=") + e.look;
    return h;
}

// ---------------------------------------------------------------- camera

void ImxUI::open_camera() {
    if (uploading_) { toast("Your last photo is still sending"); return; }   // it is read from photo_ as it goes
    if (upload_retry_ && access(photo_.c_str(), R_OK) == 0) {               // it didn't go: its caption again
        upload_retry_ = false;
        entry_ = upload_caption_;
        note_ = "Not posted yet. OK tries again";
        show(Scr::Caption);
        return;
    }
    if (!cam_) cam_ = velvet::make_camera();
    show(Scr::Camera);
    cam_->start();
    snapping_ = false;
    shoot_at_ = 0;
}

void ImxUI::close_camera() {
    if (cam_) cam_->stop();
    scanner_.reset();                // the scan screen's reader and its buffers are only kept while it is open
}

// ---------------------------------------------------------------- v1.3: codes, messages

std::string ImxUI::v13_error(const Answer& a, const char* fallback) const {
    if (a.http == 404 || a.http == 405) {            // an older server has none of this
        const std::string e = velvet::json_parse(a.body)["error"].s;
        if (v13_ == 0 || e.empty() || e == "no such endpoint") return kNoV13;
    }
    return capital(error_text(a, fallback));
}

// Sign THIS device in to an account it had (a reflash forgets the key): get a code from the server
// and show it; the tick asks every 2 s whether someone signed in has approved it.
void ImxUI::start_signin() {
    signin_state_ = 0;
    signin_id_.clear(); signin_secret_.clear(); signin_code_.clear(); signin_msg_.clear();
    show(Scr::SignIn);
    api_->login_start();
}

void ImxUI::open_scan() {
    if (!cam_) cam_ = velvet::make_camera();
    show(Scr::Scan);
    scanner_ = std::make_unique<QrScanner>();
    cam_->start();
    scan_opened_ = lv_tick_get();
    scan_note_until_ = 0;
    scan_demo_done_ = false;
}

void ImxUI::scan_message(const std::string& text) {
    if (!cam_msg_ || text == scan_msg_) return;
    scan_msg_ = text;
    lv_label_set_text(cam_msg_, fit(text, 37).c_str());
}

// What the camera read. Only Zero IMX's two kinds of code do anything.
void ImxUI::on_scanned(const std::string& text) {
    const std::string login = login_code(text), user = user_code(text);
    if (!login.empty()) {
        login_id_ = login;
        approve_state_ = 0;
        sound_->play(Sfx::Open);
        show(Scr::Approve);
    } else if (!user.empty()) {
        Person who;
        who.handle = user;
        sound_->play(Sfx::Open);
        open_profile(who, Scr::Menu);
    } else {
        scan_message("That isn't a Zero IMX code");
        scan_note_until_ = lv_tick_get() + 2500;
    }
}

void ImxUI::open_profile(const Person& who, Scr back) {
    person_ = who;
    profile_sel_ = 0;
    profile_col_ = 0;
    profile_back_ = back;
    confirm_until_ = 0;
    show(Scr::Profile);
    api_->user(who.handle);
}

void ImxUI::leave_profile() {
    confirm_until_ = 0;
    switch (profile_back_) {
        case Scr::People: entry_ = people_q_; show(Scr::People); break;
        case Scr::FollowList: show(Scr::FollowList); break;
        case Scr::Chats: open_chats(); break;
        case Scr::Menu: show(Scr::Menu); break;
        default: show(Scr::Feed); break;
    }
}

void ImxUI::open_follow_list(const std::string& kind) {
    FollowView v;
    v.parent = person_; v.parent_back = profile_back_; v.kind = kind; v.serial = ++follow_serial_;
    follow_views_.push_back(v);
    load_follow_list();
    show(Scr::FollowList);
}

void ImxUI::load_follow_list() {
    if (follow_views_.empty()) return;
    auto& v = follow_views_.back();
    if (v.loading) return;
    v.loading = true; v.error.clear();
    api_->follow_list(v.parent.handle, v.kind, v.next, v.serial);
}

void ImxUI::render_follow_list() {
    if (!list_box_ || follow_views_.empty()) return;
    lv_obj_clean(list_box_);
    const auto& v = follow_views_.back();
    if (v.users.empty()) {
        const std::string text = v.loading ? "Loading..." : !v.error.empty() ? "Couldn't load. R retries." : "Nobody here yet.";
        label(list_box_, text.c_str(), f_.small, kGrey, 12, 6);
        return;
    }
    const int n = static_cast<int>(v.users.size()), rows = 5;
    const int top = std::max(0, std::min(n - rows, v.selected - rows / 2));
    for (int i = 0; i < rows && top + i < n; ++i) {
        const auto& q = v.users[top + i];
        const bool selected = top + i == v.selected;
        const int32_t y = i * 19;
        if (selected) pill(list_box_, 4, y, 312, 18, kWhite);
        lv_obj_t* nm = name_obj(list_box_, "@" + q.handle, f_.small, q.style, selected ? kInk : kWhite, 12, y + 2);
        tags_row(list_box_, q.tags, 12 + name_width(nm) + 6, y + 4, q.fx);
    }
    if (v.loading) label(list_box_, "Loading...", f_.small, kGrey, 12, 98);
    else if (!v.error.empty()) label(list_box_, "Couldn't load more. R retries.", f_.small, kGrey, 12, 98);
}

void ImxUI::open_chats() {
    chats_loading_ = true;
    chats_note_.clear();
    show(Scr::Chats);
    api_->chats();
    api_->groups();
}

// ---- v1.12: group chats. The talk screen is the one for a person (Scr::Chat), with group_id_ set.
void ImxUI::rebuild_chat_order() {
    chat_order_.clear();
    for (size_t i = 0; i < chats_.size(); ++i) chat_order_.push_back({false, static_cast<int>(i)});
    for (size_t i = 0; i < groups_.size(); ++i) chat_order_.push_back({true, static_cast<int>(i)});
    auto when = [&](const std::pair<bool, int>& p) { return p.first ? groups_[static_cast<size_t>(p.second)].when : chats_[static_cast<size_t>(p.second)].when; };
    std::stable_sort(chat_order_.begin(), chat_order_.end(), [&](const std::pair<bool, int>& a, const std::pair<bool, int>& b) { return when(a) > when(b); });
}

std::string ImxUI::chat_key(size_t pos) const {          // who/what a row of the list is, to keep the selection when it reloads
    if (pos >= chat_order_.size()) return std::string();
    const auto& o = chat_order_[pos];
    if (o.first) return o.second >= 0 && static_cast<size_t>(o.second) < groups_.size() ? "g" + std::to_string(groups_[static_cast<size_t>(o.second)].id) : std::string();
    return o.second >= 0 && static_cast<size_t>(o.second) < chats_.size() ? chats_[static_cast<size_t>(o.second)].with.handle : std::string();
}

std::string ImxUI::shown_text(const MsgItem& m) const {   // in a group, what others say starts with their name
    return group_id_ && !m.mine && !m.from.empty() ? m.from + ": " + m.text : m.text;
}

void ImxUI::open_group(int id, const std::string& name, int count) {
    group_id_ = id;
    group_name_ = name;
    group_count_ = count;
    chat_with_ = Person();
    chat_back_ = Scr::Chats;
    msgs_.clear();
    entry_.clear();
    reaction_mode_ = false; reaction_target_ = 0; chat_sel_ = 0;
    chat_scroll_ = 0;
    chat_can_send_ = true;
    chat_blocked_ = chat_no_more_ = chat_dead_ = false;
    chat_loading_ = true;
    chat_note_.clear();
    confirm_until_ = 0;
    show(Scr::Chat);
    api_->group_chat(id, 0);
    chat_poll_at_ = lv_tick_get();
}

void ImxUI::leave_group_key() {                           // TAB twice within 3 s
    if (lv_tick_get() < confirm_until_ && confirm_what_ == kConfirmLeave) {
        confirm_until_ = 0;
        api_->group_leave(group_id_);
        // the list drops the group at once (the server's answer only matters if it fails), and the
        // "TAB again" note is replaced instead of lingering over Messages
        const int gone = group_id_;
        groups_.erase(std::remove_if(groups_.begin(), groups_.end(), [gone](const GroupRow& r) { return r.id == gone; }), groups_.end());
        entry_.clear();
        group_id_ = 0;
        chats_sel_ = 0;
        open_chats();
        toast("You left the group");
    } else {
        confirm_what_ = kConfirmLeave;
        confirm_until_ = lv_tick_get() + 3000;
        toast("TAB again to leave\nthis group", 3000);
    }
}

void ImxUI::render_chats() {
    if (!list_box_) return;
    lv_obj_clean(list_box_);
    rebuild_chat_order();                             // the people and the groups, newest first
    const int n = static_cast<int>(chat_order_.size());
    if (n == 0) {
        if (chats_loading_) { label(list_box_, "Loading...", f_.small, kGrey, 12, 6); return; }
        if (!chats_note_.empty()) {
            const auto lines = wrap(chats_note_, kCols - 1);
            for (size_t i = 0; i < lines.size() && i < 4; ++i) label(list_box_, lines[i].c_str(), f_.small, kWhite, 12, 6 + static_cast<int32_t>(i) * 16);
            return;
        }
        label(list_box_, "No messages yet.", f_.small, kWhite, 12, 6);
        label(list_box_, "To write to someone, open their", f_.small, kGrey, 12, 30);
        label(list_box_, "page (U on a photo, or Find people)", f_.small, kGrey, 12, 46);
        label(list_box_, "and choose Message. N starts a group.", f_.small, kGrey, 12, 62);
        return;
    }
    chats_sel_ = std::max(0, std::min(n - 1, chats_sel_));
    const int rows = 4, top = std::max(0, std::min(n - rows, chats_sel_ - 1));
    for (int i = 0; i < rows && top + i < n; ++i) {
        const auto& o = chat_order_[static_cast<size_t>(top + i)];
        const bool sel = top + i == chats_sel_;
        const int32_t y = i * 30;
        pill(list_box_, 4, y, 312, 29, sel ? kWhite : kDark, 8);
        std::string when_text, last;
        int unread = 0;
        if (o.first) {                                // a group: its name, how many people, and the last line
            const GroupRow& g = groups_[static_cast<size_t>(o.second)];
            lv_obj_t* nm = label(list_box_, fit(g.name, 20).c_str(), f_.small, sel ? kInk : kWhite, 12, y + 1);
            char cnt[16];
            std::snprintf(cnt, sizeof cnt, "%d people", g.count);
            label(list_box_, cnt, f_.small, sel ? kInk : kGrey, 12 + text_width(nm) + 8, y + 1);
            when_text = ago(g.when);
            unread = g.unread;
            last = g.last.empty() ? std::string("No messages yet") : (g.last_mine ? std::string("You: ") : g.last_from + ": ") + g.last;
        } else {
            const ChatRow& r = chats_[static_cast<size_t>(o.second)];
            lv_obj_t* nm = name_obj(list_box_, "@" + r.with.handle, f_.small, r.with.style, sel ? kInk : kWhite, 12, y + 1);
            tags_row(list_box_, r.with.tags, 12 + name_width(nm) + 6, y + 3, r.with.fx);
            when_text = ago(r.when);
            unread = r.unread;
            last = (r.last_mine ? "You: " : "") + r.last;
        }
        lv_obj_t* when = label(list_box_, when_text.c_str(), f_.small, sel ? kInk : kGrey, 0, y + 1);
        lv_obj_set_x(when, 316 - 8 - text_width(when));
        int32_t room = 36;
        if (unread > 0) {                             // the unread mark: how many, on a block of the other colour
            char b[12];
            std::snprintf(b, sizeof b, "%d", std::min(unread, 99));
            lv_obj_t* u = text_pill(list_box_, b, f_.small, sel ? kInk : kWhite, sel ? kWhite : kInk, 0, y + 14, 14, 5);
            lv_obj_update_layout(u);
            lv_obj_set_x(u, 316 - 6 - lv_obj_get_width(u));
            room = 36 - (lv_obj_get_width(u) + 8 + 7) / 8;
        }
        label(list_box_, fit(last, static_cast<size_t>(room)).c_str(), f_.small, unread > 0 ? (sel ? kInk : kWhite) : (sel ? kInk : kGrey), 12, y + 14);
    }
    if (n > rows) {
        const int32_t track = rows * 30, th = std::max<int32_t>(10, track * rows / n);
        pill(list_box_, 317, (track - th) * top / std::max(1, n - rows), 2, th, kGrey);
    }
}

void ImxUI::open_chat(const Person& who, Scr back) {
    group_id_ = 0;
    chat_with_ = who;
    chat_back_ = back;
    msgs_.clear();
    entry_.clear();
    reaction_mode_ = false; reaction_target_ = 0; chat_sel_ = 0;
    chat_scroll_ = 0;
    chat_can_send_ = true;
    chat_blocked_ = chat_no_more_ = chat_dead_ = false;
    chat_loading_ = true;
    chat_note_.clear();
    confirm_until_ = 0;
    show(Scr::Chat);
    api_->chat(who.handle, 0);
    chat_poll_at_ = lv_tick_get();
}

void ImxUI::chat_show_selected() {
    std::vector<int> top, height;
    const int total = chat_layout(top, height);
    for (size_t i = 0; i < msgs_.size(); ++i) {
        if (msgs_[i].id != chat_sel_) continue;
        const int y = top[i] + chat_scroll_ - (total - kChatView);
        if (y < 0) chat_scroll_ += -y;
        else if (y + height[i] > kChatView) chat_scroll_ -= y + height[i] - kChatView;
    }
    chat_scroll_ = std::max(0, std::min(std::max(0, total - kChatView), chat_scroll_));
}

void ImxUI::sync_reactions() {
    if (group_id_) return;                     // groups have no reactions
    if (scr_ != Scr::Chat) return;
    std::string ids;
    int count = 0;
    for (const auto& m : msgs_) {
        if (m.id <= 0 || m.id >= kSendingId) continue;
        if (!ids.empty()) ids += ",";
        ids += std::to_string(m.id);
        if (++count == 100) { api_->reactions(chat_with_.handle, ids); ids.clear(); count = 0; }
    }
    if (!ids.empty()) api_->reactions(chat_with_.handle, ids);
}

bool ImxUI::add_message(const MsgItem& m) {   // kept in id order (messages being sent: kSendingId+, last)
    auto at = msgs_.begin();
    while (at != msgs_.end() && at->id < m.id) ++at;
    if (at != msgs_.end() && at->id == m.id) return false;
    msgs_.insert(at, m);
    return true;
}

int ImxUI::chat_layout(std::vector<int>& top, std::vector<int>& height) const {
    int y = 0;
    for (const auto& m : msgs_) {
        const int lines = std::max(1, static_cast<int>(wrap(shown_text(m), kChatCols).size()));
        top.push_back(y);
        height.push_back(lines * kChatLine + 4 + ((!m.my_reaction.empty() || !m.their_reaction.empty()) ? kChatLine + 4 : 0));
        y += height.back() + kChatGap;
    }
    return y > 0 ? y - kChatGap : 0;
}

int ImxUI::chat_report_target() const {
    std::vector<int> top, height;
    const int total = chat_layout(top, height);
    const int shift = chat_scroll_ - (total - kChatView);
    for (size_t i = msgs_.size(); i-- > 0;) {
        const int y = top[i] + shift;
        if (!msgs_[i].mine && y < kChatView - kChatLine && y + height[i] > kChatLine) return msgs_[i].id;
    }
    return 0;
}

// The talk: theirs on the left in dark blocks, yours on the right in white ones, the newest at
// the bottom. Scrolling moves by pixels, so a message taller than the screen can be read too.
void ImxUI::render_chat() {
    if (!chat_box_ || !chat_head_) return;
    lv_obj_clean(chat_head_);
    lv_obj_clean(chat_box_);
    const bool confirming = report_open_ && report_kind_ == 2;
    if (group_id_) {                                        // a group: its name and how many people
        char cnt[24];
        std::snprintf(cnt, sizeof cnt, "  %d people", group_count_);
        lv_obj_t* gn = label(chat_head_, fit(group_name_, 14).c_str(), f_.small, kWhite, 8, 2);
        label(chat_head_, cnt, f_.small, kGrey, 8 + text_width(gn), 2);
    } else {
        lv_obj_t* nm = name_obj(chat_head_, "@" + chat_with_.handle, f_.small, chat_with_.style, kWhite, 8, 2);
        std::vector<std::string> two(chat_with_.tags.begin(), chat_with_.tags.begin() + std::min<size_t>(3, chat_with_.tags.size()));
        tags_row(chat_head_, two, 8 + name_width(nm) + 6, 4, chat_with_.fx);
    }
    bool theirs = false;
    for (const auto& m : msgs_) theirs = theirs || !m.mine;
    {
        const MsgItem* sel = nullptr;
        for (const auto& m : msgs_) if (m.id == chat_sel_) sel = &m;
        const char* hint = group_id_ ? (sel ? "ESC back" : "TAB leave")
                         : reaction_mode_ ? "OK react  ESC close"
                         : sel ? (sel->mine ? "OK react  ESC back" : "OK react  TAB report")
                         : msgs_.empty() ? "" : "UP pick a message";
        lv_obj_t* h = label(chat_head_, hint, f_.small, kFaint, 0, 2);
        lv_obj_set_x(h, 316 - 4 - text_width(h));
        (void)theirs;
    }
    if (msgs_.empty()) {
        const std::string say = chat_loading_ ? "Loading..." : !chat_note_.empty() ? chat_note_
                                : chat_can_send_ ? "Nothing here yet. Say hello." : "Nothing here yet.";
        const auto lines = wrap(say, kCols - 1);
        for (size_t i = 0; i < lines.size() && i < 5; ++i)
            label(chat_box_, lines[i].c_str(), f_.small, chat_note_.empty() ? kGrey : kWhite, 12, 8 + static_cast<int32_t>(i) * 16);
        return;
    }
    std::vector<int> top, height;
    const int total = chat_layout(top, height);
    chat_scroll_ = std::max(0, std::min(std::max(0, total - kChatView), chat_scroll_));
    const int shift = chat_scroll_ - (total - kChatView);
    for (size_t i = 0; i < msgs_.size(); ++i) {
        const int y = top[i] + shift;
        if (y >= kChatView || y + height[i] <= 0) continue;
        const MsgItem& m = msgs_[i];
        const auto lines = wrap(shown_text(m), kChatCols);
        size_t longest = 1;
        for (const auto& l : lines) longest = std::max(longest, l.size());
        // reactions: their emoji, then yours (marked by a small dot under it)
        const char* their_ic = react_icon(m.their_reaction);
        const char* my_ic = react_icon(m.my_reaction);
        const int n_ic = (their_ic ? 1 : 0) + (my_ic ? 1 : 0);
        const int32_t w = std::min<int32_t>(312, std::max<int32_t>(static_cast<int32_t>(longest) * 8 + 14, n_ic * 20 + 12));
        const int32_t bx = m.mine ? 316 - w : 4;
        if ((confirming && m.id == report_id_) || m.id == chat_sel_) {       // the selected one: a white ring around it
            pill(chat_box_, bx - 4, y - 4, w + 8, height[i] + 8, kWhite, 11);
            pill(chat_box_, bx - 2, y - 2, w + 4, height[i] + 4, kBg, 9);
        }
        pill(chat_box_, bx, y, w, height[i], m.mine ? kWhite : kDark, 7);
        for (size_t k = 0; k < lines.size(); ++k)
            label(chat_box_, lines[k].c_str(), f_.small, m.mine ? kInk : kWhite, (m.mine ? 316 - w : 4) + 7, y + 2 + static_cast<int32_t>(k) * kChatLine);
        if (n_ic) {
            int32_t ix = (m.mine ? 316 - w : 4) + 7;
            const int32_t iy = y + height[i] - kChatLine - 2;
            if (their_ic) { emoji_obj(chat_box_, their_ic, ix, iy); ix += 20; }
            if (my_ic) {
                emoji_obj(chat_box_, my_ic, ix, iy);
                pill(chat_box_, ix + 6, iy + 13, 4, 2, m.mine ? kInk : kWhite);   // "yours"
            }
        }
    }
    if (reaction_mode_) {                                  // the emoji popup, over the talk's bottom
        const int32_t pw = 5 * 40 + 12, px = (320 - pw) / 2, py = kChatView - 40;
        pill(chat_box_, px, py, pw, 38, kDark, 19);
        std::string mine;
        for (const auto& m : msgs_) if (m.id == reaction_target_) mine = m.my_reaction;
        for (int k = 0; k < 5; ++k) {
            const int32_t cx = px + 6 + k * 40;
            if (k == reaction_choice_) pill(chat_box_, cx, py + 3, 40, 32, kWhite, 16);
            else if (mine == kReactIds[k]) pill(chat_box_, cx + 16, py + 31, 8, 2, kWhite);   // the one you gave
            emoji_obj(chat_box_, kReactIcons[k], cx + 4, py + 7, 2);
        }
    }
    if (total > kChatView) {                                // where in the talk this is
        const int32_t th = std::max<int32_t>(10, kChatView * kChatView / total);
        pill(chat_box_, 318, (kChatView - th) * (total - kChatView - chat_scroll_) / (total - kChatView), 2, th, kGrey);
    }
}

// ---------------------------------------------------------------- reporting

// R on a photo. The panel only opens when a report can be sent.
void ImxUI::ask_report_photo() {
    PostItem* p = cur();
    if (!p) return;
    if (!api_->signed_in()) toast("Join first: M, then Join");
    else if (p->status != "live") toast("Not public yet: it can't be reported");
    else open_report(1, p->id, p->handle);
}

// The red panel: it falls from above the screen and lands at the top, over whatever is there.
void ImxUI::open_report(int kind, int id, const std::string& who) {
    if (!page_) return;
    if (report_) lv_obj_delete(report_);
    report_ = pill(page_, 2, -kReportH - 2, 316, kReportH, kReportRed, 10);
    report_open_ = true;
    report_kind_ = kind;
    report_id_ = id;
    report_who_ = who;
    report_sel_ = report_top_ = 0;
    render_report();
    lv_obj_move_foreground(report_);
    anim_to(report_, true, -kReportH - 2, 0, 200);
    sound_->play(Sfx::Open);
    if (scr_ == Scr::Chat) render_chat();             // marks the message in question
}

void ImxUI::close_report() {
    if (!report_ || !report_open_) return;
    report_open_ = false;
    anim_to(report_, true, lv_obj_get_y(report_), -kReportH - 2, 160);
    if (scr_ == Scr::Chat) render_chat();
}

void ImxUI::render_report() {
    if (!report_) return;
    lv_obj_clean(report_);
    const char* title = report_kind_ == 2 ? "Report this message" : "Report this photo";
    lv_obj_t* t = label(report_, title, f_.small, 0xffffff, 10, 5);
    const int32_t tx = 10 + text_width(t) + 8;
    label(report_, fit(report_kind_ == 2 ? report_who_ : "@" + report_who_, static_cast<size_t>((316 - 8 - tx) / 8)).c_str(), f_.small, kReportTint, tx, 5);
    report_sel_ = std::max(0, std::min(kReasonCount - 1, report_sel_));
    if (report_sel_ < report_top_) report_top_ = report_sel_;
    if (report_sel_ >= report_top_ + kReportRows) report_top_ = report_sel_ - kReportRows + 1;
    for (int k = 0; k < kReportRows && report_top_ + k < kReasonCount; ++k) {
        const int i = report_top_ + k;
        const bool sel = i == report_sel_;
        const int32_t y = 23 + k * 14;
        if (sel) pill(report_, 4, y, 302, 14, 0xffffff);
        label(report_, kReasons[i], f_.small, sel ? 0x000000 : 0xffffff, 12, y);
    }
    const int32_t track = kReportRows * 14, th = track * kReportRows / kReasonCount;
    pill(report_, 310, 23 + (track - th) * report_top_ / (kReasonCount - kReportRows), 2, th, kReportTint);
    label(report_, "OK send   ESC cancel", f_.small, kReportTint, 10, 96);
}

// While the panel is open every key is its own.
void ImxUI::report_key(uint32_t key) {
    if (key == LV_KEY_ESC || key == 'r' || key == 'R' || is_tab(key)) close_report();
    else if (is_up(key)) { report_sel_ = (report_sel_ + kReasonCount - 1) % kReasonCount; sound_->play(Sfx::Move); render_report(); }
    else if (is_down(key)) { report_sel_ = (report_sel_ + 1) % kReasonCount; sound_->play(Sfx::Move); render_report(); }
    else if (is_enter(key)) {
        if (report_kind_ == 2) api_->report_message(report_id_, kReasons[report_sel_]);
        else api_->report(report_id_, kReasons[report_sel_]);
        close_report();                               // the answer brings "Reported. Thank you."
    }
}

// ---------------------------------------------------------------- keys

bool ImxUI::text_key(uint32_t key, size_t max) {
    if (key == LV_KEY_BACKSPACE || key == LV_KEY_DEL) {
        if (!entry_.empty()) entry_.pop_back();
    } else if (key >= 32 && key < 127 && entry_.size() < max) {
        entry_ += static_cast<char>(key);
    } else {
        return false;
    }
    note_.clear();
    render_entry();
    return true;
}

bool ImxUI::handle_key(uint32_t key, bool long_pressed) {
    if (long_pressed) {
        if (key == LV_KEY_ESC && quit_) quit_(quit_user_);   // hold ESC: back to the launcher
        return true;
    }
    if (report_open_) { report_key(key); return true; }
    if (help_open_) {                                        // any key closes the controls card; N: for good
        if (key == 'n' || key == 'N') {
            const char* home = std::getenv("HOME");
            if (FILE* f = std::fopen((std::string(home ? home : "/tmp") + "/.config/zero-imx/no-controls").c_str(), "w")) std::fclose(f);
            toast("Controls won't open at start. Any unused key in the feed shows them.", 3000);
        }
        close_help();
        return true;
    }
    if (key == LV_KEY_ESC && (scr_ == Scr::Feed || scr_ == Scr::Grid || scr_ == Scr::Welcome) && !detail_open_) quit_hint(true);
    switch (scr_) {
        case Scr::Welcome:
            if (is_enter(key)) { rules_agree_ = true; show(Scr::Rules); }
            else if (key == 's' || key == 'S') start_signin();
            else if (key == LV_KEY_ESC) { show(Scr::Feed); load_feed(false); }
            break;
        case Scr::Rules:
            if (is_up(key)) { --rules_top_; render_rules(); }
            else if (is_down(key)) { ++rules_top_; render_rules(); }
            else if (is_enter(key) && rules_agree_) { entry_.clear(); note_.clear(); show(Scr::Handle); }
            else if (key == LV_KEY_ESC) {
                if (rules_agree_) { rules_agree_ = false; show(Scr::Welcome); }
                else show(Scr::Menu);
            }
            break;
        case Scr::Handle:
            if (key == LV_KEY_ESC) { rules_agree_ = false; renaming_ = false; show(api_->signed_in() ? Scr::Menu : Scr::Welcome); }
            else if (is_enter(key)) {
                if (entry_.size() < 3) { note_ = "At least 3 characters"; render_entry(); }
                else if (renaming_) { note_ = "Asking the server..."; render_entry(); api_->me_set("{\"handle\":\"" + json_escape(entry_) + "\"}"); }
                else if (!api_->busy(Req::Register)) { note_ = "Asking the server..."; render_entry(); api_->sign_up(entry_); }
            } else if (key >= 32 && key < 127) {
                const char c = static_cast<char>(std::tolower(static_cast<int>(key)));
                if ((std::isalnum(static_cast<unsigned char>(c)) || c == '_') && entry_.size() < kMaxHandle) { entry_ += c; note_.clear(); render_entry(); }
            } else {
                text_key(key, kMaxHandle);
            }
            break;
        case Scr::Feed: {
            PostItem* p = cur();
            const bool confirming = lv_tick_get() < confirm_until_;
            if (key != 'd' && key != 'D') confirm_until_ = 0;
            if (detail_open_) {                       // the description is up: scroll it, or put it away
                if (key == LV_KEY_ESC || ((is_up(key)) && detail_top_ == 0)) close_detail();
                else if (is_up(key)) { --detail_top_; render_detail(); }
                else if (is_down(key)) { ++detail_top_; render_detail(); }
                else if (p && (key == 'k' || key == 'K')) { comments_loading_ = true; entry_.clear(); show(Scr::Comments); api_->post(p->id); }
                else if (p && (key == 'l' || key == 'L') && api_->signed_in() && p->status == "live") {
                    p->liked = !p->liked;
                    p->likes += p->liked ? 1 : -1;
                    api_->like(p->id, p->liked);
                    render_detail();
                    render_feed();
                }
                else if (p && (key == 'r' || key == 'R')) ask_report_photo();
                return true;
            }
            {
                const bool known = is_left(key) || is_right(key) || is_up(key) || is_down(key) || is_enter(key)
                    || key == LV_KEY_ESC || key == '\t' || key == LV_KEY_NEXT || key == LV_KEY_PREV
                    || std::strchr("mMgGuUpPlLkKrRdD", static_cast<int>(key)) != nullptr;
                if (!known && key >= 32 && key < 127) { open_help(); return true; }
            }
            if (is_down(key) && p) { open_detail(); return true; }
            if (is_left(key) && sel_ > 0) { --sel_; slide_dir_ = -1; sound_->play(Sfx::Move); want_pictures(); }
            else if (is_right(key) && sel_ + 1 < static_cast<int>(posts_.size())) { ++sel_; slide_dir_ = 1; sound_->play(Sfx::Move); want_pictures(); }
            else if (is_right(key) && !posts_.empty() && !more_ && !feed_loading_ && api_->signed_in()) {
                egg_at_ = lv_tick_get();              // nothing after the last photo... or is there
                egg_code_.clear();
                api_->egg();
                show(Scr::Egg);
                sound_->play(Sfx::Open);
                return true;
            }
            else if (key == 'm' || key == 'M' || key == '\t' || key == LV_KEY_NEXT) { menu_sel_ = 0; show(Scr::Menu); return true; }
            else if (key == 'g' || key == 'G') { show(Scr::Grid); return true; }
            else if (p && (key == 'u' || key == 'U')) {      // this person's page (or back to everyone)
                if (!only_user_.empty()) { only_user_.clear(); toast("Everyone's photos"); load_feed(false); return true; }
                Person who;
                who.handle = p->handle; who.badge = p->badge; who.style = p->style; who.device = p->device;
                who.tags = p->tags;
                who.fx = p->fx;
                open_profile(who, Scr::Feed);
                return true;
            }
            else if (key == 'p' || key == 'P') {
                if (!api_->signed_in()) toast("Join first: M, then Join");
                else { open_camera(); return true; }
            } else if (p && is_enter(key)) {
                zoom_id_ = p->id;
                zoom_ = 1.0f;
                zx_ = zy_ = 0.5f;
                if (zoom_src_) { lv_draw_buf_destroy(zoom_src_); zoom_src_ = nullptr; }
                show(Scr::Zoom);
                api_->image(p->id, "m");
                return true;
            } else if (p && (key == 'l' || key == 'L')) {
                if (!api_->signed_in()) toast("Join first: M, then Join");
                else if (p->status != "live") toast("Not visible to others yet");
                else {
                    p->liked = !p->liked;                 // shown at once; the server's answer corrects it
                    p->likes += p->liked ? 1 : -1;
                    api_->like(p->id, p->liked);
                    sound_->play(Sfx::Open);
                }
            } else if (p && (key == 'k' || key == 'K')) {
                comments_.clear();
                comments_loading_ = true;
                entry_.clear();
                show(Scr::Comments);
                api_->post(p->id);
                return true;
            } else if (p && (key == 'r' || key == 'R')) {
                ask_report_photo();
                return true;
            } else if (p && (key == 'd' || key == 'D') && p->handle == api_->handle()) {
                if (confirming && confirm_what_ == 2) { confirm_until_ = 0; api_->remove(p->id); }
                else { confirm_what_ = 2; confirm_until_ = lv_tick_get() + 3000; }
            }
            render_feed();
            break;
        }
        case Scr::Grid: {
            const int n = static_cast<int>(posts_.size());
            int to = sel_;
            if (key == LV_KEY_ESC || key == 'g' || key == 'G' || is_enter(key)) { show(Scr::Feed); want_pictures(); render_feed(); return true; }
            else if (key == 'm' || key == 'M' || key == '\t' || key == LV_KEY_NEXT) { menu_sel_ = 0; show(Scr::Menu); return true; }
            else if (key == 'p' || key == 'P') {
                if (!api_->signed_in()) toast("Join first: M, then Join");
                else { open_camera(); return true; }
            } else if (n && (key == 'u' || key == 'U')) {
                only_user_ = only_user_.empty() ? posts_[sel_].handle : "";
                mine_only_ = false; memories_ = false;
                load_feed(false);
                return true;
            }
            else if (is_left(key)) to = sel_ - 1;
            else if (is_right(key)) to = sel_ + 1;
            else if (is_up(key)) to = sel_ - kGridCols;
            else if (is_down(key)) to = sel_ + kGridCols;
            if (to != sel_ && to >= 0 && to < n) { sel_ = to; sound_->play(Sfx::Move); want_pictures(); }
            render_grid();
            break;
        }
        case Scr::Edit: {
            // looks: ready-made mixes of the sliders plus a colour tone; the sliders stay yours to nudge
            static const EditSet kLooks[] = {
                {0, 0, 0, 0, 0, 0x808080, 0x808080, ""},
                {0, 25, 30, -10, 60, 0x1e6f8c, 0xff4fd8, "cyberpunk"},
                {2, 12, 28, 4, 0, 0x808080, 0x808080, "landscape"},
                {5, -8, -5, 14, 0, 0x808080, 0x808080, "portrait"},
                {12, 20, -10, -18, 30, 0x20306a, 0x8090c0, "night"},
                {0, 18, -100, 0, 0, 0x808080, 0x808080, "mono"},
                {4, -12, -35, 22, 25, 0x6a5030, 0xf0d8a0, "vintage"},
                {4, 18, 40, 0, 0, 0x808080, 0x808080, "vivid"},
            };
            constexpr int kLookCount = static_cast<int>(sizeof kLooks / sizeof kLooks[0]);
            int* vals[5] = {nullptr, &edit_.b, &edit_.c, &edit_.s, &edit_.w};
            if (key == LV_KEY_ESC) { show(Scr::Review); render_zoom(); }
            else if (is_enter(key)) show(Scr::Caption);
            else if (key == 'r' || key == 'R') { edit_ = EditSet{}; edit_look_ = 0; render_zoom(); }
            else if (is_up(key)) { edit_tool_ = (edit_tool_ + 4) % 5; render_zoom(); }
            else if (is_down(key)) { edit_tool_ = (edit_tool_ + 1) % 5; render_zoom(); }
            else if (is_left(key) || is_right(key)) {
                const int d = is_left(key) ? -1 : 1;
                if (edit_tool_ == 0) { edit_look_ = (edit_look_ + d + kLookCount) % kLookCount; edit_ = kLooks[edit_look_]; }
                else *vals[edit_tool_] = std::max(-60, std::min(60, *vals[edit_tool_] + d * 5));
                render_zoom();
            }
            break;
        }
        case Scr::Review:
            if (key == LV_KEY_ESC) { show(Scr::Feed); render_feed(); }
            else if (is_enter(key) && zoom_src_) {
                entry_.clear();
                note_.clear();
                edit_ = EditSet{};
                edit_tool_ = edit_look_ = 0;
                show(Scr::Edit);
            }
            else if (key == 'r' || key == 'R') open_camera();
            else if (key == ' ') { zoom_ = zoom_ < 1.5f ? 2.0f : zoom_ < 3.0f ? 4.0f : 1.0f; render_zoom(); }
            else if (zoom_ > 1.01f) {
                const float step = 0.25f / zoom_;
                if (is_left(key)) zx_ -= step;
                else if (is_right(key)) zx_ += step;
                else if (is_up(key)) zy_ -= step;
                else if (is_down(key)) zy_ += step;
                render_zoom();
            }
            break;
        case Scr::Zoom:
            if (key == LV_KEY_ESC) { show(Scr::Feed); render_feed(); }
            else if (is_enter(key)) { zoom_ = zoom_ < 1.5f ? 2.0f : zoom_ < 3.0f ? 4.0f : 1.0f; render_zoom(); }
            else if (zoom_ > 1.01f) {
                const float step = 0.25f / zoom_;
                if (is_left(key)) zx_ -= step;
                else if (is_right(key)) zx_ += step;
                else if (is_up(key)) zy_ -= step;
                else if (is_down(key)) zy_ += step;
                render_zoom();
            } else if ((is_prev(key) && sel_ > 0) || (is_next(key) && sel_ + 1 < static_cast<int>(posts_.size()))) {
                sel_ += is_prev(key) ? -1 : 1;
                want_pictures();
                zoom_id_ = posts_[sel_].id;
                if (zoom_src_) { lv_draw_buf_destroy(zoom_src_); zoom_src_ = nullptr; }
                lv_obj_add_flag(zoom_img_, LV_OBJ_FLAG_HIDDEN);
                lv_label_set_text(zoom_info_, "Loading...");
                api_->image(zoom_id_, "m");
            }
            break;
        case Scr::Comments:
            if (key == LV_KEY_ESC) { entry_.clear(); show(Scr::Feed); render_feed(); }
            else if (key == LV_KEY_UP) { ++comments_scroll_; render_comments(); }
            else if (key == LV_KEY_DOWN) { comments_scroll_ = std::max(0, comments_scroll_ - 1); render_comments(); }
            else if (is_enter(key)) {
                if (!api_->signed_in()) toast("Join first: M, then Join");
                else if (!entry_.empty() && cur()) {
                    // shown as sent straight away; the send lane does the rest (a failure gives the words back)
                    out_comments_.push_back({cur()->id, "", 0, entry_});
                    comments_.push_back({api_->handle(), ascii(entry_), my_style_, true});
                    for (auto& p : posts_) if (p.id == cur()->id) ++p.comments;
                    api_->comment(cur()->id, entry_);
                    entry_.clear();
                    comments_scroll_ = 0;
                    render_comments();
                    render_entry();
                    toast("Sent", 900);
                }
            } else {
                text_key(key, kMaxComment);
            }
            break;
        case Scr::Camera:
            if (key == LV_KEY_ESC) { show(Scr::Feed); render_feed(); }
            else if (is_enter(key) && !snapping_ && !shoot_at_) {
                shoot_at_ = lv_tick_get() + 1;                         // taken by the next tick
            }
            break;
        case Scr::Caption:
            if (uploading_) break;
            if (key == LV_KEY_ESC) { entry_.clear(); note_.clear(); upload_retry_ = false; show(Scr::Feed); render_feed(); }
            else if (is_enter(key)) {
                // "Sent" at once: the photo goes up in the background while they carry on
                uploading_ = true;
                upload_retry_ = false;
                upload_caption_ = entry_;
                api_->upload(photo_, entry_, edit_header());
                entry_.clear();
                note_.clear();
                toast("Sent! Posting in the background", 2200);
                show(Scr::Feed);
                render_feed();
            } else {
                text_key(key, kMaxCaption);
            }
            break;
        case Scr::Menu: {
            auto cycle_showing = [&](int d) {
                if (!api_->signed_in()) { toast("Join first"); return; }
                int v = memories_ ? 3 : mine_only_ ? 2 : following_ ? 1 : 0;
                v = (v + d + 4) % 4;
                memories_ = v == 3;
                mine_only_ = v == 2;
                following_ = v == 1;
                only_user_.clear();
                render_menu();
            };
            const std::vector<int> items = menu_items();
            const int n = static_cast<int>(items.size());
            menu_sel_ = std::max(0, std::min(n - 1, menu_sel_));
            const int id = items[menu_sel_];
            if (key == LV_KEY_ESC) {
                if (account_menu_) {
                    account_menu_ = false;
                    const std::vector<int> main_items = menu_items();
                    menu_sel_ = static_cast<int>(std::find(main_items.begin(), main_items.end(), static_cast<int>(MAccountTab)) - main_items.begin());
                    menu_top_ = 0;
                    show(Scr::Menu);
                }
                else { show(grid_ ? Scr::Grid : Scr::Feed); load_feed(false); }
            }
            else if (is_up(key)) { menu_sel_ = (menu_sel_ + n - 1) % n; sound_->play(Sfx::Move); render_menu(); }
            else if (is_down(key)) { menu_sel_ = (menu_sel_ + 1) % n; sound_->play(Sfx::Move); render_menu(); }
            else if ((is_left(key) || is_right(key)) && id == MShowing) cycle_showing(is_left(key) ? -1 : 1);
            else if ((is_left(key) || is_right(key) || is_enter(key)) && id == MTheme) { set_theme(!white_); show(Scr::Menu); }
            else if (is_enter(key)) {
                switch (id) {
                    case MPhoto:
                        if (!api_->signed_in()) toast("Join first");
                        else open_camera();
                        break;
                    case MRefresh: show(grid_ ? Scr::Grid : Scr::Feed); load_feed(false); break;
                    case MShowing: cycle_showing(1); break;
                    case MStreak:
                        streak_loading_ = true; streak_failed_ = false;
                        streak_checked_at_ = lv_tick_get();
                        show(Scr::Streak); api_->streak(); break;
                    case MPeople: entry_.clear(); people_.clear(); people_loading_ = true; show(Scr::People); api_->users(""); break;
                    case MShare: show(Scr::Share); break;
                    case MMessages:
                        if (!api_->signed_in()) toast("Join first");
                        else { chats_.clear(); chats_sel_ = 0; open_chats(); }
                        break;
                    case MMyCode: mycode_phone_ = false; mycode_back_ = Scr::Menu; show(Scr::MyCode); break;
                    case MScan:
                        if (!api_->signed_in()) toast("Join first");
                        else open_scan();
                        break;
                    case MAccountTab:
                        if (api_->signed_in()) { account_menu_ = true; menu_sel_ = menu_top_ = 0; show(Scr::Menu); }
                        else show(Scr::Welcome);                 // Join, or Sign in to an account you had
                        break;
                    case MRules: rules_agree_ = false; show(Scr::Rules); break;
                    case MDrop:
                        if (!api_->signed_in()) toast("Join first");
                        else open_drop();
                        break;
                    case MServer: entry_ = api_->server(); note_.clear(); show(Scr::Server); break;
                    case MName: renaming_ = true; entry_.clear(); note_.clear(); show(Scr::Handle); break;
                    case MStyle: style_sel_ = style_row(my_style_); show(Scr::Style); break;
                    case MFx: fx_sel_ = fx_of(my_fx_); show(Scr::Fx); break;
                    case MBadges: badges_sel_ = 0; show(Scr::Badges); break;
                    case MKey: show(Scr::Key); break;
                    case MModel:
                        if (!original_) { toast("Change it on the CardputerZero that made this account", 3500); break; }
                        model_then_caption_ = false; model_sel_ = api_->device() == "KS Black" ? 1 : api_->device() == "KS Grey" ? 2 : 0; show(Scr::Model); break;
                    case MSignOut: api_->sign_out(); mine_only_ = following_ = memories_ = false; account_menu_ = false; my_tags_.clear(); my_owned_.clear(); my_style_.clear(); my_fx_.clear(); my_posts_ = my_followers_ = -1; toast("Signed out"); menu_sel_ = 0; show(Scr::Menu); break;
                }
            }
            break;
        }
        case Scr::Badges: {
            const auto rows = badge_rows();
            const int n = static_cast<int>(rows.size());
            if (key == LV_KEY_ESC) show(Scr::Menu);
            else if (is_up(key)) { badges_sel_ = (badges_sel_ + n) % (n + 1); show(Scr::Badges); }
            else if (is_down(key)) { badges_sel_ = (badges_sel_ + 1) % (n + 1); show(Scr::Badges); }
            else if (is_enter(key)) {
                if (badges_sel_ >= n) { entry_.clear(); note_.clear(); show(Scr::Code); }
                else if (!rows[badges_sel_].second) toast(std::string("Not yours yet: ") + badge_what(rows[badges_sel_].first, false));
                else if (rows[badges_sel_].first == "dev") toast("The developer badge is always on");
                else {
                    // v1.7: one text badge and one daily-drop item badge, worn together (shown at once).
                    // OK on the item you carry puts it away.
                    const std::string id = rows[badges_sel_].first;
                    const bool item = is_drop(id);
                    const bool worn = std::find(my_tags_.begin(), my_tags_.end(), id) != my_tags_.end();
                    std::vector<std::string> keep;
                    for (const auto& w : my_tags_) if (w == "dev" || (item ? !is_drop(w) : is_drop(w))) keep.push_back(w);
                    if (item && worn) {
                        api_->me_set("{\"wear\":\"-item\"}");
                        toast("Put away");
                    } else {
                        if (item) keep.push_back(id);
                        else keep.insert(std::find_if(keep.begin(), keep.end(), [](const std::string& w) { return is_drop(w); }), id);
                        api_->me_set("{\"wear\":\"" + id + "\"}");
                    }
                    my_tags_ = keep;
                    sound_->play(Sfx::Open);
                    show(Scr::Badges);
                }
            }
            break;
        }
        case Scr::Fx:
            if (key == LV_KEY_ESC) show(Scr::Menu);
            else if (is_up(key)) { fx_sel_ = (fx_sel_ + FxCount - 1) % FxCount; show(Scr::Fx); }
            else if (is_down(key)) { fx_sel_ = (fx_sel_ + 1) % FxCount; show(Scr::Fx); }
            else if (is_enter(key) && !api_->busy(Req::MeSet)) {
                fx_before_ = my_fx_;                   // shown at once; a refusal (holographic: backers only) puts it back
                my_fx_ = kFxId[fx_sel_];
                api_->me_set("{\"fx\":\"" + my_fx_ + "\"}");
                sound_->play(Sfx::Open);
                show(Scr::Fx);
            }
            break;
        case Scr::Splash:
            splash_until_ = 1;                    // any key: go on now
            break;
        case Scr::Drop:
            if (key == LV_KEY_ESC) {
                if (drop_state_ == 2) break;                      // let it land
                drop_state_ = 0; show(Scr::Feed); render_feed();
            } else if (drop_state_ == 2 && is_enter(key)) {
                drop_at_ = lv_tick_get() - 5200;                  // skip to the end
            } else if (drop_state_ == 3 && is_enter(key) && drop_new_) {
                api_->me_set("{\"wear\":\"" + drop_prize_.id + "\"}");
                toast("Wearing " + drop_prize_.label);
                drop_state_ = 0; show(Scr::Drop);
            } else if ((drop_state_ == 3 && (key == 'r' || key == 'R')) || (drop_state_ == 0 && is_enter(key))) {
                drop_go();
            }
            break;
        case Scr::Egg:
            if (key == LV_KEY_ESC || is_left(key)) { show(Scr::Feed); render_feed(); }
            else if (key == 'm' || key == 'M') { badges_sel_ = static_cast<int>(badge_rows().size()); show(Scr::Badges); }
            break;
        case Scr::Code:
            if (key == LV_KEY_ESC) { entry_.clear(); show(Scr::Badges); }
            else if (is_enter(key)) {
                if (entry_.size() < 8) { note_ = "That looks too short"; render_entry(); }
                else if (!api_->busy(Req::MeSet)) { note_ = "Checking..."; render_entry(); api_->me_set("{\"code\":\"" + json_escape(entry_) + "\"}"); }
            } else if (key >= 32 && key < 127 && key != ' ') {
                const char c = static_cast<char>(std::toupper(static_cast<int>(key)));
                if ((std::isalnum(static_cast<unsigned char>(c)) || c == '-') && entry_.size() < 14) { entry_ += c; note_.clear(); render_entry(); }
            } else text_key(key, 14);
            break;
        case Scr::Key:
        case Scr::Share:
            if (key == LV_KEY_ESC || is_enter(key)) show(Scr::Menu);
            break;
        case Scr::People: {
            const int n = static_cast<int>(people_.size());
            if (key == LV_KEY_ESC) { entry_.clear(); show(Scr::Menu); }
            else if (key == LV_KEY_UP && n) { people_sel_ = (people_sel_ + n - 1) % n; render_people(); }
            else if (key == LV_KEY_DOWN && n) { people_sel_ = (people_sel_ + 1) % n; render_people(); }
            else if (is_enter(key)) {
                if (n) { people_q_ = entry_; open_profile(people_[people_sel_], Scr::People); }
            } else if (key == LV_KEY_BACKSPACE || key == LV_KEY_DEL || (key >= 32 && key < 127)) {
                if (key >= 32 && key < 127) {
                    const char c = static_cast<char>(std::tolower(static_cast<int>(key)));
                    if ((std::isalnum(static_cast<unsigned char>(c)) || c == '_') && entry_.size() < kMaxHandle) entry_ += c;
                } else if (!entry_.empty()) entry_.pop_back();
                render_entry();
                people_loading_ = true;          // empty: the newest people; else whoever matches
                api_->users(entry_);
            }
            break;
        }
        case Scr::FollowList: {
            if (follow_views_.empty()) { show(Scr::Feed); break; }
            auto& v = follow_views_.back();
            const int n = static_cast<int>(v.users.size());
            if (key == LV_KEY_ESC) {
                const Person parent = v.parent; const Scr back = v.parent_back;
                follow_views_.pop_back(); person_ = parent; profile_back_ = back;
                profile_sel_ = 2; show(Scr::Profile);
            } else if (is_up(key) && n) { v.selected = std::max(0, v.selected - 1); render_follow_list(); }
            else if (is_down(key) && n) {
                if (v.selected + 1 < n) ++v.selected;
                if (v.selected >= n - 2 && !v.next.empty() && !v.loading && v.error.empty()) load_follow_list();
                render_follow_list();
            } else if ((key == 'r' || key == 'R') && !v.loading && !v.error.empty()) { load_follow_list(); render_follow_list(); }
            else if (is_enter(key) && n) open_profile(v.users[v.selected], Scr::FollowList);
            break;
        }
        case Scr::Streak:
            if (key == LV_KEY_ESC || is_enter(key)) show(Scr::Menu);
            break;
        case Scr::Profile: {
            // rows: the photos, then Message | Follow side by side (or, on your own page, My code)
            const bool me = person_.handle == api_->handle();
            const bool confirming = lv_tick_get() < confirm_until_ && confirm_what_ == kConfirmBlock;
            if (key != 'b' && key != 'B') confirm_until_ = 0;
            if (key == LV_KEY_ESC) { leave_profile(); break; }
            else if (is_up(key) || is_down(key)) { profile_sel_ = (profile_sel_ + (is_up(key) ? 2 : 1)) % 3; sound_->play(Sfx::Move); }
            else if ((is_left(key) || is_right(key)) && (profile_sel_ == 2 || (!me && profile_sel_ == 1))) { profile_col_ = is_left(key) ? 0 : 1; sound_->play(Sfx::Move); }
            else if ((key == 'b' || key == 'B') && !me && api_->signed_in()) {
                if (confirming) { confirm_until_ = 0; if (!api_->busy(Req::Block)) api_->block(person_.handle, !person_.blocked); }
                else { confirm_what_ = kConfirmBlock; confirm_until_ = lv_tick_get() + 3000; }
            }
            else if (is_enter(key)) {
                if (profile_sel_ == 2) { open_follow_list(profile_col_ == 0 ? "followers" : "following"); break; }
                if (profile_sel_ == 0) {                       // their photos
                    only_user_ = person_.handle;
                    mine_only_ = false; memories_ = false;
                    entry_.clear();
                    show(Scr::Feed);
                    load_feed(false);
                    break;
                } else if (me) { mycode_phone_ = false; mycode_back_ = Scr::Profile; show(Scr::MyCode); break; }
                else if (!api_->signed_in()) toast("Join first: M, then Join");
                else if (person_.blocked) toast("You blocked them. B unblocks.");
                else if (profile_col_ == 0) {
                    if (person_.can_message == 0) toast("They need to follow you first");
                    else { open_chat(person_, Scr::Profile); break; }
                } else {
                    person_.followed = !person_.followed;      // shown at once; the answer corrects it
                    person_.followers += person_.followed ? 1 : -1;
                    api_->follow(person_.handle, person_.followed);
                }
            }
            render_profile();
            break;
        }
        case Scr::Scan:
            if (key == LV_KEY_ESC) show(Scr::Menu);
            break;
        case Scr::KeyIn:
            if (key == LV_KEY_ESC) { entry_.clear(); note_.clear(); start_signin(); }
            else if (is_enter(key)) {
                if (entry_.size() != 32) { note_ = "A key is 32 letters and numbers"; render_entry(); }
                else if (!api_->busy(Req::KeyCheck)) { note_ = "Checking..."; render_entry(); api_->key_check(entry_); }
            } else if (key >= 32 && key < 127) {
                const char c = static_cast<char>(std::tolower(static_cast<int>(key)));
                if (std::isxdigit(static_cast<unsigned char>(c)) && entry_.size() < 32) { entry_ += c; note_.clear(); render_entry(); }
            } else text_key(key, 32);
            break;
        case Scr::SignIn:
            if (key == 'k' || key == 'K') { signin_state_ = 0; signin_id_.clear(); entry_.clear(); note_.clear(); show(Scr::KeyIn); }
            else if (key == LV_KEY_ESC) { signin_state_ = 0; signin_id_.clear(); show(Scr::Welcome); }
            else if (is_enter(key) && signin_state_ != 0) start_signin();
            break;
        case Scr::Approve:
            if (approve_state_ == 0) {
                if (is_enter(key)) { approve_state_ = 1; show(Scr::Approve); api_->login_approve(login_id_); }
                else if (key == LV_KEY_ESC) { toast("Not signed in there"); show(Scr::Menu); }
            } else if (approve_state_ == 2) {
                if (is_enter(key) || key == LV_KEY_ESC) show(Scr::Menu);
            } else if (approve_state_ == 3) {
                if (is_enter(key)) open_scan();
                else if (key == LV_KEY_ESC) show(Scr::Menu);
            } else if (key == LV_KEY_ESC) show(Scr::Menu);     // still asking: the answer is then ignored
            break;
        case Scr::MyCode:
            if (key == LV_KEY_ESC) show(mycode_back_ == Scr::Profile ? Scr::Profile : Scr::Menu);
            else if (key == 'p' || key == 'P' || key == ' ' || is_left(key) || is_right(key)) { mycode_phone_ = !mycode_phone_; sound_->play(Sfx::Move); show(Scr::MyCode); }
            break;
        case Scr::Chats: {
            const int n = static_cast<int>(chat_order_.size());
            if (n > 0) chats_sel_ = std::max(0, std::min(n - 1, chats_sel_));
            const bool group = n > 0 && chat_order_[static_cast<size_t>(chats_sel_)].first;
            const int at = n > 0 ? chat_order_[static_cast<size_t>(chats_sel_)].second : 0;
            if (key == LV_KEY_ESC) show(Scr::Menu);
            else if (is_up(key) && n) { chats_sel_ = (chats_sel_ + n - 1) % n; sound_->play(Sfx::Move); render_chats(); }
            else if (is_down(key) && n) { chats_sel_ = (chats_sel_ + 1) % n; sound_->play(Sfx::Move); render_chats(); }
            else if (is_enter(key) && n && group) open_group(groups_[static_cast<size_t>(at)].id, groups_[static_cast<size_t>(at)].name, groups_[static_cast<size_t>(at)].count);
            else if (is_enter(key) && n) open_chat(chats_[static_cast<size_t>(at)].with, Scr::Chats);
            else if ((key == 'u' || key == 'U') && n && !group) open_profile(chats_[static_cast<size_t>(at)].with, Scr::Chats);
            else if (key == 'n' || key == 'N') {                      // v1.12: a new group
                group_step_ = 0;
                group_name_.clear();
                entry_.clear();
                note_.clear();
                show(Scr::GroupNew);
            }
            break;
        }
        case Scr::GroupNew:
            if (key == LV_KEY_ESC) {
                note_.clear();
                if (group_step_ == 1) { group_step_ = 0; entry_ = group_name_; show(Scr::GroupNew); }
                else { entry_.clear(); open_chats(); }
            } else if (is_enter(key)) {
                if (group_step_ == 0) {
                    if (entry_.find_first_not_of(' ') == std::string::npos) { note_ = "Give it a name"; render_entry(); }
                    else { group_name_ = entry_; entry_.clear(); note_.clear(); group_step_ = 1; show(Scr::GroupNew); }
                } else if (!api_->busy(Req::GroupCreate)) {
                    std::vector<std::string> who;                      // handles, split at spaces and commas; @ and capitals don't matter
                    std::string cur;
                    for (size_t i = 0; i <= entry_.size(); ++i) {
                        const char c = i < entry_.size() ? entry_[i] : ' ';
                        if (c == ' ' || c == ',' || c == ';') { if (!cur.empty()) who.push_back(cur); cur.clear(); }
                        else if (c != '@') cur += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    }
                    if (who.empty()) { note_ = "Add at least one person"; render_entry(); }
                    else { note_ = "Making the group..."; render_entry(); api_->group_create(group_name_, who); }
                }
            } else {
                text_key(key, group_step_ == 0 ? 24 : 200);
            }
            break;
        case Scr::Chat:
            // The typing box is the default. UP / DOWN walk through the messages (DOWN past the newest
            // is the box again); OK on a message opens the emoji popup, TAB reports one of theirs.
            if (reaction_mode_) {
                if (key == LV_KEY_ESC) reaction_mode_ = false;
                else if (key == LV_KEY_LEFT || key == LV_KEY_RIGHT || is_left(key) || is_right(key)) {
                    reaction_choice_ = (reaction_choice_ + ((key == LV_KEY_LEFT || is_left(key)) ? 4 : 1)) % 5;
                    sound_->play(Sfx::Move);
                }
                else if (is_enter(key) && !api_->busy(Req::React)) {
                    std::string value = kReactIds[reaction_choice_];
                    for (auto& m : msgs_) if (m.id == reaction_target_) {
                        if (m.my_reaction == value) value.clear();     // the same one again takes it back
                        m.my_reaction = value;                         // shown at once; the answer confirms
                    }
                    api_->react(reaction_target_, value);
                    reaction_mode_ = false;
                }
                render_chat();
                break;
            }
            if (chat_sel_) {
                int index = -1;
                for (size_t i = 0; i < msgs_.size(); ++i) if (msgs_[i].id == chat_sel_) index = static_cast<int>(i);
                if (index < 0) { chat_sel_ = 0; render_chat(); render_entry(); }
                else if (key == LV_KEY_ESC) { chat_sel_ = 0; chat_scroll_ = 0; render_chat(); render_entry(); break; }
                else if (key == LV_KEY_UP) {
                    if (index > 0) { chat_sel_ = msgs_[index - 1].id; sound_->play(Sfx::Move); }
                    else if (!chat_no_more_ && group_id_ && !api_->busy(Req::GroupChat)) api_->group_chat(group_id_, msgs_.front().id);
                    else if (!chat_no_more_ && !group_id_ && !api_->busy(Req::Chat)) api_->chat(chat_with_.handle, msgs_.front().id);   // older ones
                    chat_show_selected(); render_chat();
                    break;
                }
                else if (key == LV_KEY_DOWN) {
                    int next = index + 1;
                    while (next < static_cast<int>(msgs_.size()) && msgs_[next].id >= kSendingId) ++next;
                    chat_sel_ = next < static_cast<int>(msgs_.size()) ? msgs_[next].id : 0;
                    if (!chat_sel_) chat_scroll_ = 0;
                    sound_->play(Sfx::Move);
                    chat_show_selected(); render_chat(); render_entry();
                    break;
                }
                else if (is_enter(key) && group_id_) break;                  // no reactions in a group
                else if (is_enter(key)) {
                    reaction_target_ = chat_sel_;
                    reaction_choice_ = 0;
                    for (int k = 0; k < 5; ++k) if (msgs_[index].my_reaction == kReactIds[k]) reaction_choice_ = k;
                    reaction_mode_ = true;
                    sound_->play(Sfx::Open);
                    render_chat();
                    break;
                }
                else if (is_tab(key) && group_id_) { leave_group_key(); break; }
                else if (is_tab(key)) {
                    if (msgs_[index].mine) toast("That one is yours");
                    else open_report(2, chat_sel_, "\"" + msgs_[index].text);
                    break;
                }
                else if (key >= 32 && key < 127) { chat_sel_ = 0; chat_scroll_ = 0; render_chat(); }   // typing: back to the box
                else break;
            }
            if (key == LV_KEY_ESC) {
                entry_.clear();
                if (chat_back_ == Scr::Profile) { show(Scr::Profile); api_->user(person_.handle); }
                else open_chats();
            }
            else if (key == LV_KEY_UP) {
                for (size_t i = msgs_.size(); i-- > 0;) if (msgs_[i].id > 0 && msgs_[i].id < kSendingId) { chat_sel_ = msgs_[i].id; break; }
                if (chat_sel_) { sound_->play(Sfx::Move); chat_show_selected(); render_chat(); render_entry(); }
            }
            else if (key == LV_KEY_DOWN) {}
            else if (is_tab(key) && group_id_) leave_group_key();
            else if (is_tab(key)) {
                const int id = chat_report_target();
                std::string said;                      // the panel names the message by how it starts
                for (const auto& m : msgs_) if (m.id == id) said = "\"" + m.text;
                if (id) open_report(2, id, said);
                else toast("Nothing of theirs here to report");
            }
            else if (is_enter(key)) {
                if (!chat_can_send_) toast(group_id_ ? "You are not in this group" : chat_blocked_ ? "You blocked them" : chat_dead_ ? kNoV13 : "They need to follow you first");
                else if (entry_.find_first_not_of(' ') != std::string::npos) {
                    // shown as sent straight away, last in the talk; the send lane does the rest
                    MsgItem it;
                    it.id = kSendingId + (++out_seq_);
                    it.text = ascii(entry_);
                    it.mine = true;
                    it.created = static_cast<long>(std::time(nullptr));
                    add_message(it);
                    out_msgs_.push_back({group_id_, chat_with_.handle, it.id, entry_});
                    if (group_id_) api_->group_send(group_id_, entry_);
                    else api_->send_message(chat_with_.handle, entry_);
                    entry_.clear();
                    chat_scroll_ = 0;
                    render_chat();
                    render_entry();
                    toast("Sent", 900);
                }
            }
            else if (chat_can_send_) text_key(key, kMaxMessage);
            break;
        case Scr::Style: {
            const int n = kickstarter_ ? kStyleCount : kStyleOpen;
            style_sel_ = std::max(0, std::min(n - 1, style_sel_));
            const StyleRow& row = kStyles[style_sel_];
            if (key == LV_KEY_ESC) show(Scr::Menu);
            else if (is_up(key)) { style_sel_ = (style_sel_ + n - 1) % n; show(Scr::Style); }
            else if (is_down(key)) { style_sel_ = (style_sel_ + 1) % n; show(Scr::Style); }
            else if (is_enter(key)) {
                if (row.pick) {                                // pick the colour(s) first
                    pick_two_ = row.pick == 2;
                    pick_pulse_ = row.pick == 3;
                    pick_sel_ = 0;
                    show(Scr::Colour);
                } else {
                    my_style_ = row.look;
                    api_->me_set("{\"style\":\"" + my_style_ + "\"}");
                    toast(row.said);
                    show(Scr::Menu);
                }
            }
            break;
        }
        case Scr::Colour:
            if (key == LV_KEY_ESC) show(Scr::Style);
            else if (is_left(key)) { pick_hue_[pick_sel_] = (pick_hue_[pick_sel_] + 350) % 360; show(Scr::Colour); }
            else if (is_right(key)) { pick_hue_[pick_sel_] = (pick_hue_[pick_sel_] + 10) % 360; show(Scr::Colour); }
            else if (pick_two_ && (is_up(key) || is_down(key))) { pick_sel_ = 1 - pick_sel_; show(Scr::Colour); }
            else if (is_enter(key)) {
                char st[24];
                if (pick_two_) std::snprintf(st, sizeof st, "c:%06x-%06x", hue_rgb(pick_hue_[0]), hue_rgb(pick_hue_[1]));
                else std::snprintf(st, sizeof st, pick_pulse_ ? "pulse:%06x" : "c:%06x", hue_rgb(pick_hue_[0]));
                my_style_ = st;
                api_->me_set("{\"style\":\"" + my_style_ + "\"}");
                toast(pick_pulse_ ? "Your name pulses" : pick_two_ ? "Your name fades between the two" : "Your name has its own colour");
                show(Scr::Menu);
            }
            break;
        case Scr::Model:
            if (is_up(key)) { model_sel_ = (model_sel_ + 2) % 3; show(Scr::Model); }
            else if (is_down(key)) { model_sel_ = (model_sel_ + 1) % 3; show(Scr::Model); }
            else if (is_enter(key)) {
                api_->set_device(model_sel_ == 1 ? "KS Black" : model_sel_ == 2 ? "KS Grey" : "KS");
                sync_me();
                toast(model_sel_ == 0 ? "The colour stays private" : model_sel_ == 1 ? "Kickstarter Black it is" : "Kickstarter Grey it is");
                show(Scr::Menu);
            } else if (key == LV_KEY_ESC) show(Scr::Menu);
            break;
        case Scr::About:
            if (key == LV_KEY_ESC) { show(Scr::Menu); break; }
            if (about_view_ == 2 && (is_up(key) || is_down(key))) about_btc_ = !about_btc_;
            else if (is_right(key)) about_view_ = about_view_ == 0 ? 1 : about_view_ == 2 ? 0 : 1;
            else if (is_left(key)) about_view_ = about_view_ == 0 ? 2 : about_view_ == 1 ? 0 : 2;
            sound_->play(Sfx::Move);
            if (about_) lv_obj_invalidate(about_);
            break;
        case Scr::Server:
            if (key == LV_KEY_ESC) { entry_.clear(); show(Scr::Menu); }
            else if (is_enter(key)) {
                if (!entry_.empty()) api_->set_server(entry_);
                entry_.clear();
                show(Scr::Feed);
                load_feed(false);
            } else {
                text_key(key, kMaxServer);
            }
            break;
    }
    return true;
}

// ESC held on the main screens quits: a bar fills for as long as the hold takes (as in Optic Suite).
void ImxUI::quit_hint(bool on) {
    if (quit_bar_) { lv_obj_delete(quit_bar_); quit_bar_ = nullptr; }
    if (!on || !page_) return;
    quit_bar_ = pill(page_, 90, 76, 140, 20, kWhite);
    lv_obj_t* fill = pill(quit_bar_, 2, 2, 4, 16, kDark);
    label(quit_bar_, "Hold to quit", f_.small, kGrey, 22, 3);
    lv_obj_move_foreground(quit_bar_);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, fill);
    lv_anim_set_exec_cb(&a, [](void* o, int32_t v) { lv_obj_set_width(static_cast<lv_obj_t*>(o), v); });
    lv_anim_set_values(&a, 4, 136);
    lv_anim_set_duration(&a, 650);
    lv_anim_start(&a);
}

void ImxUI::handle_key_release(uint32_t key) {
    if (key == LV_KEY_ESC) quit_hint(false);
}

// ALT in the menu opens the credits (as ALT does on Optic Suite's System page).
void ImxUI::mod_tap(int which) {
    if (which == 5 && scr_ == Scr::Menu) { about_view_ = 0; about_btc_ = false; about_qx_ = 18; show(Scr::About); }
}

void ImxUI::set_theme(bool white) {
    white_ = white;
    palette(white);
    const char* home = std::getenv("HOME");
    if (FILE* f = std::fopen((std::string(home ? home : "/tmp") + "/.config/zero-imx/theme").c_str(), "w")) {
        std::fputc(white ? 'w' : 'b', f);
        std::fclose(f);
    }
    lv_obj_set_style_bg_color(root_, C(kBg), 0);
    if (toast_) { lv_obj_delete(toast_); toast_ = nullptr; toast_lbl_ = nullptr; }
}

// The server learns which CardputerZero this is (for the backer badge) without waiting for a photo.
void ImxUI::sync_me() {
    // the model is sent once /api/me says whether this is the device that made the account
    if (api_->signed_in()) api_->user(api_->handle());
    if (api_->signed_in()) api_->me();               // unread messages, and whether the server knows v1.3
}

ImxUI::Person ImxUI::person_from(const std::string& json) {
    const velvet::J u = velvet::json_parse(json);
    Person q;
    q.handle = ascii(u["handle"].s); q.device = u["device"].s; q.badge = u["badge"].s; q.style = u["style"].s;
    q.tags = tags_from(u);
    q.fx = u["fx"].s;
    for (const auto& o : u["owned"].a) q.owned.push_back(o.s);
    if (q.owned.empty()) q.owned = q.tags;            // a server from before "owned"
    q.posts = static_cast<int>(u["posts"].n); q.followers = static_cast<int>(u["followers"].n);
    q.following = static_cast<int>(u["following"].n); q.followed = u["followed"].b;
    q.can_message = u["can_message"].t == velvet::J::Bool ? (u["can_message"].b ? 1 : 0) : -1;
    q.blocked = u["blocked"].b;
    return q;
}

// ---- v1.8: an update reminder
// The server passes on this app's version in the M5 store. If it is newer than what dpkg says is
// installed, the app says so once (on the feed or the menu); installing stays with the Store.
namespace {
std::vector<int> version_parts(const std::string& v) {
    std::vector<int> out;
    int cur = -1;
    for (char ch : v) {
        if (ch >= '0' && ch <= '9') cur = (cur < 0 ? 0 : cur * 10) + (ch - '0');
        else if (ch == '.') { out.push_back(cur < 0 ? 0 : cur); cur = -1; }
        else break;                                    // "0.12.3~dev1": the rest does not count
    }
    if (cur >= 0) out.push_back(cur);
    return out;
}
bool version_newer(const std::string& a, const std::string& b) {   // a > b
    const auto x = version_parts(a), y = version_parts(b);
    for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
        const int p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
        if (p != q) return p > q;
    }
    return false;
}
}  // namespace

void ImxUI::maybe_update(const std::string& version) {
    if (version.empty() || version.size() > 20 || version.find_first_not_of("0123456789.") != std::string::npos) return;
    std::string installed;
    if (FILE* p = popen("dpkg-query -W -f='${Version}' zero-imx 2>/dev/null", "r")) {
        char b[64] = {0};
        if (std::fgets(b, sizeof b, p)) installed = b;
        pclose(p);
    }
    if (installed.empty() || !version_newer(version, installed)) return;   // up to date (or a PC build)
    update_version_ = version;
}

// called from the tick: remind once, at a calm moment (not while taking or typing something)
void ImxUI::tick_update() {
    if (update_version_.empty() || update_told_) return;
    if (scr_ != Scr::Feed && scr_ != Scr::Grid && scr_ != Scr::Menu) return;
    update_told_ = true;
    toast("Zero IMX " + update_version_ + " is out\nUpdate it in the Store", 6000);
    sound_->play(Sfx::Open);
}

// what the server says about my own account
void ImxUI::take_me(const Person& me) {
    my_style_ = me.style;
    my_tags_ = me.tags;
    my_owned_ = me.owned;
    my_fx_ = me.fx;
    my_posts_ = me.posts;
    my_followers_ = me.followers;
}

// The Badges list: every badge I have, then the earned kind I do not have yet (dimmed, with what
// earns each). dev / tester / seeker / ks / zero only ever show once they are mine.
std::vector<std::pair<std::string, bool>> ImxUI::badge_rows() const {
    std::vector<std::pair<std::string, bool>> rows;
    for (const auto& id : my_owned_) if (tag_look(id)) rows.emplace_back(id, true);
    for (const char* id : {"og", "snap", "pro", "star", "crew"})
        if (std::find(my_owned_.begin(), my_owned_.end(), id) == my_owned_.end()) rows.emplace_back(id, false);
    return rows;
}

void ImxUI::render_people() {
    if (!list_box_) return;
    lv_obj_clean(list_box_);
    const int n = static_cast<int>(people_.size());
    if (n == 0) {
        label(list_box_, people_loading_ ? "Looking..." : entry_.empty() ? "Nobody here yet." : "Nobody by that name.", f_.small, kGrey, 12, 6);
        return;
    }
    const int rows = 5, top = std::max(0, std::min(n - rows, people_sel_ - rows / 2));
    for (int i = 0; i < rows && top + i < n; ++i) {
        const Person& q = people_[top + i];
        const bool sel = top + i == people_sel_;
        const int32_t y = i * 19;
        if (sel) pill(list_box_, 4, y, 312, 18, kWhite);
        lv_obj_t* nm = name_obj(list_box_, "@" + q.handle, f_.small, q.style, sel ? kInk : kWhite, 12, y + 2);
        tags_row(list_box_, q.tags, 12 + name_width(nm) + 6, y + 4, q.fx);
        char b[40];
        std::snprintf(b, sizeof b, "%d photo%s", q.posts, q.posts == 1 ? "" : "s");
        lv_obj_t* r = label(list_box_, b, f_.small, sel ? kInk : kGrey, 0, y + 2);
        lv_obj_set_x(r, 316 - 8 - text_width(r));
    }
}

void ImxUI::render_profile() {
    if (!list_box_) return;
    lv_obj_clean(list_box_);
    const Person& q = person_;
    lv_obj_t* nm = name_obj(list_box_, "@" + q.handle, f_.big, q.style, kWhite, 10, 8);
    tags_row(list_box_, q.tags, 10 + name_width(nm) + 8, 13, q.fx);
    if (!q.badge.empty()) {
        label(list_box_, (std::string("Kickstarter backer: ") + (q.device == "KS Grey" ? "Grey" : "Black")).c_str(), f_.small, kGreen, 10, 34);
    } else if (!q.device.empty()) {
        label(list_box_, unit_words(q.device), f_.small, kGrey, 10, 34);
    }
    const bool me = q.handle == api_->handle();
    auto button = [&](const char* text, int32_t x, int32_t y, int32_t w, bool sel, bool dim, bool compact = false) {
        pill(list_box_, x, y, w, 22, sel ? kWhite : kDark);
        lv_obj_t* l = label(list_box_, text, compact ? f_.small : f_.mid, sel ? kInk : dim ? kFaint : kWhite, 0, y + (compact ? 4 : 3));
        lv_obj_set_x(l, x + (w - text_width(l)) / 2);
    };
    const std::string followers = std::to_string(q.followers) + " followers";
    const std::string following = std::to_string(q.following) + " following";
    button(followers.c_str(), 4, 52, 154, profile_sel_ == 2 && profile_col_ == 0, false, true);
    button(following.c_str(), 162, 52, 154, profile_sel_ == 2 && profile_col_ == 1, false, true);
    const std::string photos = "See photos (" + std::to_string(q.posts) + ")";
    button(photos.c_str(), 4, 78, 312, profile_sel_ == 0, false);
    if (me) {
        button("My code", 4, 104, 312, profile_sel_ == 1, false);
    } else {
        button("Message", 4, 104, 154, profile_sel_ == 1 && profile_col_ == 0, q.can_message == 0 || q.blocked);
        button(q.followed ? "Following" : "Follow", 162, 104, 154, profile_sel_ == 1 && profile_col_ == 1, q.blocked);
        if (lv_tick_get() < confirm_until_ && confirm_what_ == kConfirmBlock)
            label(list_box_, fit(std::string(q.blocked ? "B again unblocks @" : "B again blocks @") + q.handle, 38).c_str(), f_.small, kWhite, 10, 131);
        else if (q.blocked) label(list_box_, "You have blocked them.", f_.small, kGrey, 10, 131);
        else if (q.followed && profile_sel_ == 1 && profile_col_ == 1) label(list_box_, "OK stops following.", f_.small, kFaint, 10, 131);
    }
}

// ---------------------------------------------------------------- ticking

void ImxUI::tick_cb(lv_timer_t* t) {
    auto* self = static_cast<ImxUI*>(lv_timer_get_user_data(t));
    Answer a;
    while (self->api_->take(a)) self->on_answer(a);
    if (self->scr_ == Scr::Streak && lv_tick_elaps(self->streak_checked_at_) >= 60000 &&
        !self->api_->busy(Req::Streak)) {
        self->streak_checked_at_ = lv_tick_get();
        self->api_->streak();
    }
    if (self->toast_ && self->toast_until_ && lv_tick_get() > self->toast_until_) {
        lv_obj_add_flag(self->toast_, LV_OBJ_FLAG_HIDDEN);
        self->toast_until_ = 0;
    }
    {
        const auto t0 = std::chrono::steady_clock::now();
        tick_names();                                          // the flowing names move on
        self->tick_update();
        tick_tags();                                           // and the badges with an effect
        // The report panel lies over the page. A chat or feed redraw adds rows (names, badges) after it,
        // which LVGL draws on top: put the panel back in front whenever something was added after it.
        if (self->report_ && self->page_ && lv_obj_get_parent(self->report_) == self->page_ &&
            lv_obj_get_index(self->report_) != static_cast<int32_t>(lv_obj_get_child_count(self->page_)) - 1)
            lv_obj_move_foreground(self->report_);
        if (g_bench.on) { g_bench.tick_us += us_since(t0); ++g_bench.ticks; }
    }
    if (self->scr_ == Scr::Egg && self->about_ && lv_tick_elaps(self->egg_at_) < 1600) lv_obj_invalidate(self->about_);
    if (self->scr_ == Scr::Drop && self->about_) {
        if (self->drop_state_ == 2) {
            const float t = std::min(1.0f, lv_tick_elaps(self->drop_at_) / 5200.0f);
            const float ease = 1.0f - std::pow(1.0f - t, 4.0f);
            const int card = static_cast<int>((ease * (self->drop_stop_ * 64 + self->drop_jitter_) + 32) / 64);
            if (card != self->drop_last_card_) { self->drop_last_card_ = card; self->sound_->play(Sfx::Key); }   // the tick
            lv_obj_invalidate(self->about_);
            if (t >= 1.0f) {
                self->drop_state_ = 3;
                self->drop_at_ = lv_tick_get();
                self->sound_->play(self->drop_new_ ? Sfx::Success : Sfx::Open);
                self->show(Scr::Drop);
            }
        } else if (self->drop_state_ == 0 && self->drop_warn_at_ && lv_tick_elaps(self->drop_warn_at_) >= 2200) {
            self->drop_warn_at_ = 0;                                   // the warning's time is up: the usual line again
            lv_obj_invalidate(self->about_);
        } else if (self->drop_state_ == 3) {
            // the card grows for 0.6 s, then the prize keeps moving: a redraw each new icon frame (80 ms)
            const uint32_t el = lv_tick_elaps(self->drop_at_);
            const long frame = static_cast<long>(el / 80);
            if (el < 600 || frame != self->drop_last_card_) { self->drop_last_card_ = static_cast<int>(frame); lv_obj_invalidate(self->about_); }
        }
    }
    if (self->scr_ == Scr::SignIn && self->signin_state_ == 1) {
        const uint32_t nowt = lv_tick_get();
        const long left = self->signin_until_ > nowt ? static_cast<long>((self->signin_until_ - nowt + 999) / 1000) : 0;
        if (left <= 0) {
            self->signin_state_ = 2;
            self->signin_msg_ = "That code ran out. Press OK for a new one.";
            self->show(Scr::SignIn);
        } else {
            if (self->signin_left_ && left != self->signin_left_shown_) {
                self->signin_left_shown_ = left;
                char t[32];
                std::snprintf(t, sizeof t, "Works for %ld:%02ld", left / 60, left % 60);
                lv_label_set_text(self->signin_left_, t);
            }
            if (lv_tick_elaps(self->signin_polled_) >= 2000 && !self->api_->busy(Req::LoginPoll)) {
                self->signin_polled_ = nowt;
                self->api_->login_poll(self->signin_id_, self->signin_secret_);
            }
        }
    }
    if (self->scr_ == Scr::Splash && lv_tick_get() >= self->splash_until_) {
        self->show(self->api_->signed_in() ? Scr::Feed : Scr::Welcome);
        if (self->scr_ == Scr::Feed) { self->want_pictures(); self->render_feed(); }
        // the controls card at every start, until N on it says never again (not in screenshot runs)
        const char* home = std::getenv("HOME");
        if (self->scr_ == Scr::Feed && !std::getenv("IMX_SHOTS") &&
            !std::filesystem::exists(std::string(home ? home : "/tmp") + "/.config/zero-imx/no-controls"))
            self->open_help();
    }
    if (self->scr_ == Scr::About && self->about_) {       // the QR slides to its view's place
        const float want = self->about_view_ == 2 ? 320 - 8 - 132 : 18;
        if (std::fabs(want - self->about_qx_) > 0.5f) { self->about_qx_ += (want - self->about_qx_) * 0.35f; lv_obj_invalidate(self->about_); }
        else if (self->about_qx_ != want) { self->about_qx_ = want; lv_obj_invalidate(self->about_); }
    }
    if (self->scr_ == Scr::Feed && self->confirm_until_ && lv_tick_get() > self->confirm_until_) {
        self->confirm_until_ = 0;
        self->render_feed();
    }
    if (self->scr_ == Scr::Profile && self->confirm_until_ && lv_tick_get() > self->confirm_until_) {
        self->confirm_until_ = 0;
        self->render_profile();
    }
    // an open chat asks for news every 5 s (never two requests at once)
    if (self->scr_ == Scr::Chat && !self->chat_dead_ && lv_tick_elaps(self->chat_poll_at_) >= 5000 &&
        !self->api_->busy(self->group_id_ ? Req::GroupChat : Req::Chat)) {
        self->chat_poll_at_ = lv_tick_get();
        if (self->group_id_) self->api_->group_chat(self->group_id_, 0);
        else self->api_->chat(self->chat_with_.handle, 0);
    }
    if (self->scr_ == Scr::Scan && self->cam_ && self->cam_img_ && self->cam_msg_) {
        if (self->cam_->frame(self->cam_frame_) && self->cam_buf_) {
            auto* px = reinterpret_cast<uint32_t*>(self->cam_buf_->data);
            const uint32_t stride = self->cam_buf_->header.stride / 4;
            for (int y = 0; y < velvet::Camera::kH; ++y)
                for (int x = 0; x < velvet::Camera::kW; ++x) px[y * stride + x] = self->cam_frame_[y * velvet::Camera::kW + x] | 0xFF000000u;
            lv_image_cache_drop(self->cam_buf_);
            lv_obj_remove_flag(self->cam_img_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_invalidate(self->cam_img_);
            // the reader takes a copy when it is free and rested (about 4 a second at most)
            if (self->scanner_) self->scanner_->offer(self->cam_frame_.data(), velvet::Camera::kW, velvet::Camera::kH);
        }
        if (lv_tick_get() >= self->scan_note_until_) {
            if (self->cam_->live()) self->scan_message("Point at a Zero IMX code   ESC back");
            else if (lv_tick_elaps(self->scan_opened_) > 400) self->scan_message(self->cam_->status() + "   ESC back");
        }
        std::string seen;
        if (const char* demo = std::getenv("IMX_DEMO_SCAN"); demo && *demo && !self->scan_demo_done_ && lv_tick_elaps(self->scan_opened_) > 1000) {
            self->scan_demo_done_ = true;              // PC testing: the demo camera shows no code
            seen = demo;
        }
        if (!seen.empty() || (self->scanner_ && self->scanner_->take(seen))) { self->on_scanned(seen); return; }
    }
    if (self->scr_ == Scr::Camera && self->cam_ && self->cam_img_ && self->cam_msg_) {
        if (self->cam_->frame(self->cam_frame_) && self->cam_buf_) {
            auto* px = reinterpret_cast<uint32_t*>(self->cam_buf_->data);
            const uint32_t stride = self->cam_buf_->header.stride / 4;
            for (int y = 0; y < velvet::Camera::kH; ++y)
                for (int x = 0; x < velvet::Camera::kW; ++x) px[y * stride + x] = self->cam_frame_[y * velvet::Camera::kW + x] | 0xFF000000u;
            lv_image_cache_drop(self->cam_buf_);
            lv_obj_remove_flag(self->cam_img_, LV_OBJ_FLAG_HIDDEN);
            lv_obj_invalidate(self->cam_img_);
            if (!self->snapping_ && !self->shoot_at_)
                lv_label_set_text(self->cam_msg_, "OK photo   ESC back");
        } else if (!self->cam_->live() && !self->snapping_) {
            lv_label_set_text(self->cam_msg_, fit(self->cam_->status() + "   ESC back", 38).c_str());
        }
        // the taken photo is looked at before it is posted: full screen, zoomable, R takes another
        auto review = [self](const std::string& path) {
            self->photo_ = path;
            self->zoom_ = 1.0f;
            self->zx_ = self->zy_ = 0.5f;
            if (self->zoom_src_) { lv_draw_buf_destroy(self->zoom_src_); self->zoom_src_ = nullptr; }
            self->show(Scr::Review);
            self->zoom_src_ = load_picture(path, 960, 720);
            if (self->zoom_src_) self->render_zoom();
            else lv_label_set_text(self->zoom_info_, "Can't open the photo.  R again  ESC");
        };
        if (self->shoot_at_) {
            const uint32_t now = lv_tick_get();
            if (now < self->shoot_at_) {
                char c[4];
                std::snprintf(c, sizeof c, "%d", static_cast<int>((self->shoot_at_ - now + 999) / 1000));
                if (self->timer_on_ && self->cam_count_) {
                    const int left = static_cast<int>((self->shoot_at_ - now + 999) / 1000);
                    if (left != self->count_shown_) {                      // a new second: show it and tick
                        self->count_shown_ = left;
                        lv_label_set_text(self->cam_count_, c);
                        lv_obj_center(self->cam_count_);
                        lv_obj_remove_flag(self->cam_count_box_, LV_OBJ_FLAG_HIDDEN);
                        self->sound_->play(Sfx::Key);
                        lv_label_set_text(self->cam_msg_, "Get ready...   OK cancels");
                    }
                }
            } else {
                self->shoot_at_ = 0;
                if (self->cam_count_box_) lv_obj_add_flag(self->cam_count_box_, LV_OBJ_FLAG_HIDDEN);
                self->count_shown_ = -1;
                if (const char* demo = std::getenv("IMX_DEMO_PHOTO"); demo && *demo) {   // PC testing: no real camera
                    review(demo);
                    return;
                }
                if (self->cam_->live()) {
                    self->snapping_ = true;
                    self->cam_->snap();
                    self->sound_->play(Sfx::Shutter);
                    lv_label_set_text(self->cam_msg_, "Taking the photo: hold still...");
                }
            }
        }
        bool ok = false;
        std::string msg;
        if (self->snapping_ && self->cam_->snap_result(ok, msg)) {
            self->snapping_ = false;
            const std::string path = self->cam_->last_photo();
            if (ok && !path.empty()) review(path);
            else lv_label_set_text(self->cam_msg_, "The camera didn't answer. OK tries again");
        }
    }
}

// ---------------------------------------------------------------- scripted screenshots

namespace {
struct Step { uint32_t key; uint32_t wait_ms; const char* shot; const char* type; };
// Runs against a local test server (see IMX_SHOTS in app.cpp). Types `type` if set.
const Step kScript[] = {
    {0, 1200, "01-welcome", nullptr},
    {LV_KEY_ENTER, 1500, "02-rules", nullptr},
    {LV_KEY_ENTER, 600, nullptr, "shot_user"},
    {0, 400, "03-name", nullptr},
    {LV_KEY_ENTER, 3500, "04-feed", nullptr},
    {LV_KEY_RIGHT, 90, "05a-sliding", nullptr},
    {0, 2400, "05-feed-next", nullptr},
    {LV_KEY_DOWN, 1500, "05b-detail", nullptr},
    {LV_KEY_DOWN, 500, "05c-detail-scrolled", nullptr},
    {LV_KEY_UP, 300, nullptr, nullptr},
    {LV_KEY_UP, 600, nullptr, nullptr},
    {'l', 1500, "06-liked", nullptr},
    {LV_KEY_ENTER, 3000, "07-zoom", nullptr},
    {LV_KEY_ENTER, 800, "08-zoom-2x", nullptr},
    {LV_KEY_ESC, 600, nullptr, nullptr},
    {'k', 2000, nullptr, "nice shot"},
    {0, 400, "09-comments", nullptr},
    {LV_KEY_ENTER, 2000, "10-comment-sent", nullptr},
    {LV_KEY_ESC, 600, nullptr, nullptr},
    {'g', 2500, "10b-grid", nullptr},
    {LV_KEY_RIGHT, 600, "10c-grid-next", nullptr},
    {LV_KEY_ENTER, 800, nullptr, nullptr},
    {'p', 2500, nullptr, nullptr},
    {'t', 400, "11-camera", nullptr},
    {LV_KEY_ENTER, 1500, "11b-timer", nullptr},
    {0, 3500, "11c-review", nullptr},
    {' ', 700, "11d-review-zoom", nullptr},
    {LV_KEY_ENTER, 800, "11e-edit", nullptr},              // v1.4: the editor sits between the review and the caption
    {LV_KEY_ENTER, 800, nullptr, "first light"},
    {0, 400, "12-caption", nullptr},
    {LV_KEY_ENTER, 4000, "13-posted", nullptr},
    {'m', 800, "14-menu", nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_ENTER, 1800, "15a-people-all", nullptr},
    {0, 300, nullptr, "ze"},
    {0, 1800, "15-people", nullptr},
    {LV_KEY_ENTER, 1500, "16-profile", nullptr},
    {LV_KEY_DOWN, 300, nullptr, nullptr},
    {LV_KEY_RIGHT, 300, nullptr, nullptr},
    {LV_KEY_ENTER, 1200, "17-followed", nullptr},
    {LV_KEY_ESC, 400, nullptr, nullptr},
    {LV_KEY_ESC, 400, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_ENTER, 1200, "17b-messages", nullptr},
    {LV_KEY_ESC, 300, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_ENTER, 500, "18a-share", nullptr},
    {LV_KEY_ESC, 300, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_ENTER, 500, "18b-account", nullptr},
    {LV_KEY_ENTER, 1500, "18f-streak", nullptr},           // Photo streak, the first in the list: GitHub's calendar
    {LV_KEY_ESC, 300, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_ENTER, 400, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},                  // the list opens on the backer's green, its last row: on to the first,
    {LV_KEY_DOWN, 400, "19-style", nullptr},               // then "My own colour"
    {LV_KEY_ENTER, 400, nullptr, nullptr},
    {LV_KEY_RIGHT, 150, nullptr, nullptr},
    {LV_KEY_RIGHT, 400, "19b-colour", nullptr},
    {LV_KEY_ENTER, 900, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_ENTER, 500, "18c-badges", nullptr},
    {LV_KEY_ESC, 300, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_ENTER, 500, "18e-fx", nullptr},
    {LV_KEY_ESC, 300, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_ENTER, 500, "18-key", nullptr},
    {LV_KEY_ESC, 300, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_ENTER, 500, "18d-model", nullptr},
    {LV_KEY_ESC, 300, nullptr, nullptr},
    {LV_KEY_ESC, 300, nullptr, nullptr},
    {LV_KEY_DOWN, 150, nullptr, nullptr},
    {LV_KEY_ENTER, 600, "20-menu-white", nullptr},
    {LV_KEY_ESC, 2500, "21-feed-white", nullptr},
    {LV_KEY_DOWN, 1200, "22-detail-white", nullptr},
    {LV_KEY_UP, 500, nullptr, nullptr},
    {LV_KEY_RIGHT, 500, "24-egg-closed", nullptr},
    {0, 650, "25-egg-opening", nullptr},
    {0, 1500, "26-egg-open", nullptr},
    {LV_KEY_ESC, 500, nullptr, nullptr},
    {LV_KEY_ESC, 250, "23-quit-bar", nullptr},
    {0, 300, nullptr, nullptr},
};
}  // namespace

void ImxUI::start_autoshot(const std::string& dir) {
    shot_dir_ = dir;
    if (kickstarter_ && api_->device().empty()) api_->set_device("KS Grey");   // scripted runs don't stop at the model question
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    sound_->set_gain(0.0f);
    shot_step_ = 0;
    // One screen only, for a quick look: IMX_OPEN=<name> saves open-<name>.png (or open-$IMX_OPEN_AS.png).
    // Names: badges model splash welcome mark code | menu account scan mycode profile messages chat report
    // | style fx names names-plain names-style names-fx people feed (v1.5; IMX_OPEN_FX / IMX_OPEN_STYLE set my effect / style).
    // IMX_BENCH=1 prints what drawing cost while the screen was open. IMX_OPEN_TICK=<mod>:<ms> takes
    // the picture at a chosen moment of the clock (see below). IMX_FX_CLOCK=<ms> stops the effects'
    // clock at one moment (the same picture every run); IMX_GLITCH=<n> holds every glitching name
    // and badge in frame n of a burst.
    // IMX_OPEN_USER=<handle> is whose page / chat (default: your own page). IMX_OPEN_KEYS types keys
    // after the screen opened: plain characters, and {ok} {esc} {up} {down} {left} {right} {tab} {bs},
    // {wait} (a second). IMX_OPEN_WAIT=<ms> is how long to let things settle before the picture.
    if (const char* open = std::getenv("IMX_OPEN"); open && *open) {
        static std::string which, keys, as;
        static size_t key_at;
        static int phase;
        which = open;
        as = which;
        if (const char* e = std::getenv("IMX_OPEN_AS"); e && *e) as = e;
        keys = std::getenv("IMX_OPEN_KEYS") ? std::getenv("IMX_OPEN_KEYS") : "";
        key_at = 0;
        phase = 0;
        lv_timer_create([](lv_timer_t* t) {
            auto* self = static_cast<ImxUI*>(lv_timer_get_user_data(t));
            if (phase == 0) {
                phase = 1;
                const char* u = std::getenv("IMX_OPEN_USER");
                Person who;
                who.handle = u && *u ? u : self->api_->handle();
                const char* fx = std::getenv("IMX_OPEN_FX");           // my badge effect, for badges / fx / mycode
                if (fx) self->my_fx_ = fx;
                if (const char* st = std::getenv("IMX_OPEN_STYLE")) self->my_style_ = st;   // my name style, for style
                if (which == "badges") {                              // some mine (two worn), the rest still to earn
                    self->my_owned_ = {"dev", "seeker", "og", "snap"}; self->my_tags_ = {"dev", "snap"};
                    self->my_posts_ = 23; self->my_followers_ = 4; self->badges_sel_ = 3; self->show(Scr::Badges);
                }
                else if (which == "style") { self->style_sel_ = style_row(self->my_style_); self->show(Scr::Style); }
                else if (which == "fx") {                             // IMX_OPEN_TAGS=none: nothing worn
                    const char* tg = std::getenv("IMX_OPEN_TAGS");
                    if (tg && std::string(tg) == "none") self->my_tags_.clear();
                    else { self->my_owned_ = {"dev", "seeker", "og", "snap"}; self->my_tags_ = {"dev", "snap"}; }
                    self->fx_sel_ = fx_of(self->my_fx_); self->show(Scr::Fx);
                }
                else if (which.rfind("names", 0) == 0) {
                    // the people list filled with made-up people in every style and effect
                    // (names-plain: the same list with nothing moving, to compare the cost;
                    // names-style / names-fx: only the names, or only the badges, move;
                    // names-glitch: every name and badge glitches)
                    struct Demo { const char* handle; const char* style; const char* fx; const char* t1; const char* t2; int posts; };
                    static const Demo demo[] = {
                        {"ember", "fire", "gold", "dev", "og", 57},          {"frostbyte", "ice", "shine", "snap", "", 12},
                        {"neon_tom", "neon", "pulse", "pro", "", 64},        {"goldie", "gold", "glitch", "star", "", 31},
                        {"trinity", "matrix", "holo", "ks", "", 9},          {"dusk", "sunset", "shine", "crew", "", 18},
                        {"b0rked", "glitch", "glitch", "tester", "", 3},     {"pulsar", "pulse:ff4fd8", "pulse", "zero", "", 7},
                        {"holo_hana", "holo", "holo", "dev", "seeker", 22},  {"two_tone", "c:ff8a3c-3cb8ff", "gold", "og", "", 5},
                    };
                    self->people_.clear();
                    for (const Demo& d : demo) {
                        Person q;
                        q.handle = d.handle; q.posts = d.posts;
                        q.tags.push_back(d.t1);
                        if (*d.t2) q.tags.push_back(d.t2);
                        if (which == "names" || which == "names-style") q.style = d.style;
                        if (which == "names" || which == "names-fx") q.fx = d.fx;
                        if (which == "names-glitch") { q.style = "glitch"; q.fx = "glitch"; }   // everyone glitches: the cost of that
                        self->people_.push_back(q);
                    }
                    self->people_loading_ = false; self->people_sel_ = 0; self->entry_.clear(); self->show(Scr::People);
                }
                else if (which == "people") { self->entry_.clear(); self->people_.clear(); self->people_loading_ = true; self->show(Scr::People); self->api_->users(""); }
                else if (which == "feed") { if (self->scr_ != Scr::Feed) { self->show(Scr::Feed); self->render_feed(); } }
                else if (which == "model") { self->model_sel_ = 0; self->show(Scr::Model); }
                else if (which == "splash") { self->show(Scr::Splash); self->splash_until_ = lv_tick_get() + 60000; }
                else if (which.rfind("edit", 0) == 0) {            // edit, edit-cyber, edit-mono: the editor on the demo photo
                    const char* demo = std::getenv("IMX_DEMO_PHOTO");
                    if (self->zoom_src_) { lv_draw_buf_destroy(self->zoom_src_); self->zoom_src_ = nullptr; }
                    self->zoom_src_ = load_picture(demo ? demo : "", 960, 720);
                    self->edit_ = EditSet{};
                    if (which == "edit-cyber") self->edit_ = EditSet{0, 25, 30, -10, 60, 0x1e6f8c, 0xff4fd8, "cyberpunk"};
                    if (which == "edit-mono") { self->edit_ = EditSet{0, 18, -100, 0, 0, 0x808080, 0x808080, "mono"}; self->edit_tool_ = 2; }
                    self->show(Scr::Edit);
                }
                else if (which == "welcome") self->show(Scr::Welcome);
                else if (which == "signin") self->start_signin();
                else if (which == "keyin") { self->entry_.clear(); self->show(Scr::KeyIn); }
                else if (which == "drop") self->open_drop();                // v1.6 daily drop (keys: {enter} opens)
                else if (which == "help") { if (self->scr_ != Scr::Feed) { self->show(Scr::Feed); self->render_feed(); } self->open_help(); }
                else if (which == "mark") { self->about_view_ = 1; self->show(Scr::About); }
                else if (which == "code") { self->entry_ = "ABCDE-FGH"; self->show(Scr::Code); }
                else if (which == "menu") { self->account_menu_ = false; self->menu_sel_ = 0; self->show(Scr::Menu); }
                else if (which == "account") { self->account_menu_ = true; self->menu_sel_ = 0; self->show(Scr::Menu); }
                else if (which == "scan") { self->account_menu_ = true; self->open_scan(); }
                else if (which == "mycode") { self->mycode_phone_ = false; self->mycode_back_ = Scr::Menu; self->show(Scr::MyCode); }
                else if (which == "profile") self->open_profile(who, Scr::Feed);
                else if (which == "messages") { self->chats_.clear(); self->open_chats(); }
                else if (which == "chat") self->open_chat(who, Scr::Chats);
                else if (which == "report") { if (self->scr_ != Scr::Feed) self->show(Scr::Feed); self->ask_report_photo(); }
                lv_timer_set_period(t, 150);
                return;
            }
            if (phase == 1 && key_at < keys.size()) {              // the typed keys, one per beat
                uint32_t key = static_cast<unsigned char>(keys[key_at]);
                uint32_t pause = 150;
                size_t used = 1;
                if (key == '{') {
                    const size_t end = keys.find('}', key_at);
                    const std::string name = end == std::string::npos ? "" : keys.substr(key_at + 1, end - key_at - 1);
                    used = end == std::string::npos ? 1 : end - key_at + 1;
                    key = name == "ok" ? LV_KEY_ENTER : name == "esc" ? LV_KEY_ESC : name == "up" ? LV_KEY_UP : name == "down" ? LV_KEY_DOWN
                          : name == "left" ? LV_KEY_LEFT : name == "right" ? LV_KEY_RIGHT : name == "tab" ? '\t' : name == "backtab" ? velvet::kKeyBackTab : name == "bs" ? LV_KEY_BACKSPACE : 0;
                    if (name == "wait") pause = 1000;
                }
                key_at += used;
                if (key) self->handle_key(key, false);
                lv_timer_set_period(t, pause);
                return;
            }
            if (phase == 1) {
                phase = 2;
                if (const char* b = std::getenv("IMX_BENCH"); b && *b == '1') {   // measured from here to the picture
                    lv_display_add_event_cb(lv_display_get_default(), [](lv_event_t*) { g_bench.render_began = std::chrono::steady_clock::now(); },
                                            LV_EVENT_RENDER_START, nullptr);
                    lv_display_add_event_cb(lv_display_get_default(), [](lv_event_t*) {
                        const uint64_t us = us_since(g_bench.render_began);
                        g_bench.render_us += us;
                        ++g_bench.renders;
                        g_bench.worst_us = std::max(g_bench.worst_us, static_cast<uint32_t>(us));
                    }, LV_EVENT_RENDER_READY, nullptr);
                    g_bench.began = std::chrono::steady_clock::now();
                    g_bench.cpu_began = std::clock();
                    g_bench.on = true;
                }
                const char* w = std::getenv("IMX_OPEN_WAIT");
                lv_timer_set_period(t, w && *w ? static_cast<uint32_t>(std::atoi(w)) : 600);
                return;
            }
            if (const char* at = std::getenv("IMX_OPEN_TICK"); at && phase == 2) {
                // "2500:250": the picture is taken when the clock, modulo 2500 ms, reads 250: a chosen
                // moment of an effect (the shine's glint runs for the first 500 of every 2500)
                int mod = 0, want = 0;
                if (std::sscanf(at, "%d:%d", &mod, &want) == 2 && mod > 0) {
                    const int now = static_cast<int>(lv_tick_get() % static_cast<uint32_t>(mod));
                    if (now < want || now > want + 25) { lv_timer_set_period(t, 5); return; }
                }
                phase = 3;
            }
            if (g_bench.on) {
                g_bench.on = false;
                const double secs = us_since(g_bench.began) / 1e6, cpu = static_cast<double>(std::clock() - g_bench.cpu_began) / CLOCKS_PER_SEC;
                std::printf("[imx] bench %s: %.1f s, %u redraws (%.1f/s), drawing %.0f us each (worst %u), %.2f ms of drawing per second; "
                            "tick %.1f us each (%u ticks); whole process %.2f%% of one core; %zu moving names, %zu badges with an effect\n",
                            as.c_str(), secs, g_bench.renders, g_bench.renders / secs, g_bench.renders ? static_cast<double>(g_bench.render_us) / g_bench.renders : 0.0,
                            g_bench.worst_us, g_bench.render_us / 1000.0 / secs, g_bench.ticks ? static_cast<double>(g_bench.tick_us) / g_bench.ticks : 0.0,
                            g_bench.ticks, cpu / secs * 100, g_moving_names.size(), g_fx_tags.size());
            }
            self->save_screen(self->shot_dir_ + "/open-" + as + ".png");
            lv_timer_delete(t);
            if (self->quit_) self->quit_(self->quit_user_);
        }, 1800, this);
        return;
    }
    shot_timer_ = lv_timer_create(shot_cb, kScript[0].wait_ms, this);
}

// The screen as it is now, toasts included (they live on the top layer), as a PNG.
void ImxUI::save_screen(const std::string& path) {
    lv_draw_buf_t* snap = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_ARGB8888);
    lv_draw_buf_t* top = snap ? lv_snapshot_take(lv_layer_top(), LV_COLOR_FORMAT_ARGB8888) : nullptr;
    if (top && top->header.w == snap->header.w && top->header.h == snap->header.h) {
        for (uint32_t y = 0; y < snap->header.h; ++y) {
            auto* d = reinterpret_cast<uint8_t*>(snap->data) + y * snap->header.stride;
            const auto* s = reinterpret_cast<const uint8_t*>(top->data) + y * top->header.stride;
            for (uint32_t x = 0; x < snap->header.w; ++x) {
                const uint32_t al = s[x * 4 + 3];
                for (int c = 0; c < 3; ++c) d[x * 4 + c] = static_cast<uint8_t>((s[x * 4 + c] * al + d[x * 4 + c] * (255 - al)) / 255);
            }
        }
    }
    if (top) lv_draw_buf_destroy(top);
    if (snap) {
        std::printf("[imx] shot %s %s\n", path.c_str(), write_png(path, snap) ? "ok" : "FAILED");
        lv_draw_buf_destroy(snap);
    }
}

void ImxUI::shot_cb(lv_timer_t* t) {
    auto* self = static_cast<ImxUI*>(lv_timer_get_user_data(t));
    const size_t n = sizeof(kScript) / sizeof(kScript[0]);
    const Step& cur = kScript[self->shot_step_];
    if (cur.shot) self->save_screen(self->shot_dir_ + "/" + cur.shot + ".png");
    if (++self->shot_step_ >= n) {
        lv_timer_delete(t);
        self->shot_timer_ = nullptr;
        if (self->quit_) self->quit_(self->quit_user_);
        return;
    }
    const Step& next = kScript[self->shot_step_];
    if (next.key) self->handle_key(next.key, false);
    if (next.type) for (const char* c = next.type; *c; ++c) self->handle_key(static_cast<uint32_t>(*c), false);
    lv_timer_set_period(t, next.wait_ms);
}

}  // namespace imx
