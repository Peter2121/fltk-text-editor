// SPDX-License-Identifier: MIT
// Environment, files, strings, INI decoding, named colors.

#include "internal.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace desktop_theme {
namespace detail {

// ---------------------------------------------------------------------------
// Context

Context::Context(const Options& o) : options(o) {}

std::optional<std::string> Context::env(const char* name) const {
    std::optional<std::string> v;
    if (options.getenv) {
        v = options.getenv(name);
    } else if (const char* s = std::getenv(name)) {
        v = std::string(s);
    }
    if (v && v->empty()) v.reset();
    return v;
}

std::string Context::home() const {
    auto h = env("HOME");
    return h ? *h : std::string("/");
}

static bool is_absolute(const std::string& p) { return !p.empty() && p[0] == '/'; }

std::string Context::config_home() const {
    auto v = env("XDG_CONFIG_HOME");
    return v && is_absolute(*v) ? *v : path_join(home(), ".config");
}

std::string Context::data_home() const {
    auto v = env("XDG_DATA_HOME");
    return v && is_absolute(*v) ? *v : path_join(home(), ".local/share");
}

static std::vector<std::string> path_list(const std::optional<std::string>& v, const char* fallback) {
    std::vector<std::string> out;
    for (auto& p : split(v ? *v : fallback, ':'))
        if (is_absolute(p)) out.push_back(p);
    return out;
}

std::vector<std::string> Context::data_dirs() const {
    return path_list(env("XDG_DATA_DIRS"), "/usr/local/share:/usr/share");
}

std::vector<std::string> Context::config_dirs() const {
    return path_list(env("XDG_CONFIG_DIRS"), "/usr/local/etc/xdg:/etc/xdg");
}

bool Context::read_file(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    if (in.bad()) return false;
    out = ss.str();
    files_read.push_back(path);
    return true;
}

bool file_exists(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool dir_exists(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string path_join(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (!b.empty() && b[0] == '/') return b;
    return a.back() == '/' ? a + b : a + "/" + b;
}

std::string dir_name(const std::string& path) {
    const auto pos = path.find_last_of('/');
    if (pos == std::string::npos) return ".";
    return pos == 0 ? "/" : path.substr(0, pos);
}

std::vector<std::string> split(std::string_view s, char sep) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (;;) {
        const auto pos = s.find(sep, start);
        out.emplace_back(s.substr(start, pos == std::string_view::npos ? std::string_view::npos : pos - start));
        if (pos == std::string_view::npos) break;
        start = pos + 1;
    }
    return out;
}

std::string trim(std::string_view s) {
    std::size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return std::string(s.substr(b, e - b));
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    return true;
}

// ---------------------------------------------------------------------------
// INI

std::optional<std::string> IniFile::raw(const std::string& group, const std::string& key) const {
    auto g = groups.find(group);
    if (g == groups.end()) return std::nullopt;
    std::optional<std::string> v;
    for (auto& kv : g->second)
        if (kv.first == key) v = kv.second;
    return v;
}

IniFile parse_ini(std::string_view text) {
    IniFile ini;
    std::string group;
    std::vector<std::string> lines = split(text, '\n');
    for (std::size_t i = 0; i < lines.size(); ++i) {
        std::string line = lines[i];
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        if (t[0] == '[') {
            const auto close = t.find(']');
            group = t.substr(1, close == std::string::npos ? std::string::npos : close - 1);
            ini.groups[group];
            continue;
        }
        const auto eq = t.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(std::string_view(t).substr(0, eq));
        std::string value = trim(std::string_view(t).substr(eq + 1));
        // QSettings line continuation: an odd number of trailing backslashes.
        while (!value.empty() && value.back() == '\\' && i + 1 < lines.size()) {
            std::size_t n = 0;
            while (n < value.size() && value[value.size() - 1 - n] == '\\') ++n;
            if (n % 2 == 0) break;
            value.pop_back();
            std::string next = lines[++i];
            if (!next.empty() && next.back() == '\r') next.pop_back();
            value += trim(next);
        }
        ini.groups[group].emplace_back(std::move(key), std::move(value));
    }
    return ini;
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::optional<std::vector<std::string>> qsettings_list(const std::string& raw) {
    if (!raw.empty() && raw[0] == '@' && (raw.size() < 2 || raw[1] != '@')) return std::nullopt;
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false, any_quoted = false;
    std::size_t i = (raw.size() >= 2 && raw[0] == '@' && raw[1] == '@') ? 1 : 0;
    std::size_t last_significant = 0;  // length of cur up to the last quoted/escaped char
    auto finish = [&]() {
        // Trailing unquoted whitespace is not part of the value.
        std::size_t end = cur.size();
        while (end > last_significant && std::isspace(static_cast<unsigned char>(cur[end - 1]))) --end;
        out.push_back(cur.substr(0, end));
        cur.clear();
        last_significant = 0;
    };
    for (; i < raw.size(); ++i) {
        const char c = raw[i];
        if (c == '"') {
            quoted = !quoted;
            any_quoted = true;
            last_significant = cur.size();
            continue;
        }
        if (c == '\\' && i + 1 < raw.size()) {
            const char e = raw[++i];
            switch (e) {
            case 'a': cur += '\a'; break;
            case 'b': cur += '\b'; break;
            case 'f': cur += '\f'; break;
            case 'n': cur += '\n'; break;
            case 'r': cur += '\r'; break;
            case 't': cur += '\t'; break;
            case 'v': cur += '\v'; break;
            case 'x': {
                int v = 0, n = 0;
                while (i + 1 < raw.size() && hex_digit(raw[i + 1]) >= 0 && n < 4) v = v * 16 + hex_digit(raw[++i]), ++n;
                if (v < 128) cur += static_cast<char>(v);  // non-ASCII code points are not needed here
                break;
            }
            default:
                if (e >= '0' && e <= '7') {
                    int v = e - '0', n = 1;
                    while (i + 1 < raw.size() && raw[i + 1] >= '0' && raw[i + 1] <= '7' && n < 3)
                        v = v * 8 + (raw[++i] - '0'), ++n;
                    if (v < 128) cur += static_cast<char>(v);
                } else {
                    cur += e;  // \\ \" \' \? and unknown escapes
                }
            }
            last_significant = cur.size();
            continue;
        }
        if (c == ',' && !quoted) {
            finish();
            while (i + 1 < raw.size() && std::isspace(static_cast<unsigned char>(raw[i + 1]))) ++i;
            continue;
        }
        if (cur.empty() && !quoted && std::isspace(static_cast<unsigned char>(c))) continue;
        cur += c;
        if (quoted) last_significant = cur.size();
    }
    (void)any_quoted;
    finish();
    return out;
}

std::optional<std::string> qsettings_string(const std::string& raw) {
    // A raw value with an unquoted comma is a list for QSettings; toString() of a
    // list is empty, but no key read as a string here is ever written as a list.
    auto l = qsettings_list(raw);
    if (!l) return std::nullopt;
    std::string s;
    for (std::size_t i = 0; i < l->size(); ++i) s += (i ? ", " : "") + (*l)[i];
    return s;
}

bool qsettings_bool(const std::string& raw, bool fallback) {
    auto s = qsettings_string(raw);
    if (!s) return fallback;
    const std::string v = lower(trim(*s));
    // QVariant(QString).toBool(): false only for "", "0" and "false".
    return !(v.empty() || v == "0" || v == "false");
}

std::string keyfile_string(const std::string& raw) {
    std::string out;
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            const char e = raw[++i];
            out += e == 's' ? ' ' : e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e;
        } else {
            out += raw[i];
        }
    }
    return out;
}

bool keyfile_bool(const std::string& raw, bool fallback) {
    const std::string v = lower(trim(raw));
    if (v == "true" || v == "1") return true;
    if (v == "false" || v == "0") return false;
    return fallback;
}

// ---------------------------------------------------------------------------
// Colors

static std::uint8_t to_u8(double x) {
    if (!(x > 0.0)) return 0;
    if (x >= 1.0) return 255;
    return static_cast<std::uint8_t>(std::lround(x * 255.0));
}

Rgba to_rgba(const Rgbd& c) { return Rgba(to_u8(c.r), to_u8(c.g), to_u8(c.b), to_u8(c.a)); }
Rgbd to_rgbd(Rgba c) { return Rgbd{c.r / 255.0, c.g / 255.0, c.b / 255.0, c.a / 255.0}; }

namespace {
struct NamedColor {
    const char* name;
    std::uint32_t rgba;
};
#include "color_names.inc"

std::string normalize_name(std::string_view n) {
    std::string out;
    for (char c : n)
        if (c != ' ') out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

template <std::size_t N>
std::optional<Rgba> find_name(const NamedColor (&table)[N], std::string_view name) {
    const std::string n = normalize_name(name);
    for (const auto& e : table)
        if (n == e.name)
            return Rgba(static_cast<std::uint8_t>(e.rgba >> 24), static_cast<std::uint8_t>(e.rgba >> 16),
                        static_cast<std::uint8_t>(e.rgba >> 8), static_cast<std::uint8_t>(e.rgba));
    return std::nullopt;
}
}  // namespace

std::optional<Rgba> svg_named_color(std::string_view name) { return find_name(kSvgColorNames, name); }
std::optional<Rgba> x11_named_color(std::string_view name) { return find_name(kX11ColorNames, name); }

static unsigned div257(unsigned x) {
    x += 128;
    return (x - (x >> 8)) >> 8;
}

std::optional<Rgba> parse_qcolor(std::string_view s) {
    if (s.empty()) return std::nullopt;
    if (s[0] != '#') return svg_named_color(s);
    const std::string_view h = s.substr(1);
    for (char c : h)
        if (hex_digit(c) < 0) return std::nullopt;
    auto num = [&](std::size_t pos, std::size_t len) {
        unsigned v = 0;
        for (std::size_t i = 0; i < len; ++i) v = v * 16 + static_cast<unsigned>(hex_digit(h[pos + i]));
        return v;
    };
    auto u8 = [](unsigned v) { return static_cast<std::uint8_t>(v); };
    switch (h.size()) {
    case 3:
        return Rgba(u8(num(0, 1) * 17), u8(num(1, 1) * 17), u8(num(2, 1) * 17));
    case 6:
        return Rgba(u8(num(0, 2)), u8(num(2, 2)), u8(num(4, 2)));
    case 8:  // #AARRGGBB
        return Rgba(u8(num(2, 2)), u8(num(4, 2)), u8(num(6, 2)), u8(num(0, 2)));
    case 9: {  // #RRRGGGBBB → 16 bit → 8 bit
        auto c = [&](std::size_t p) { const unsigned v = num(p, 3); return u8(div257((v << 4) | (v >> 8))); };
        return Rgba(c(0), c(3), c(6));
    }
    case 12: {
        auto c = [&](std::size_t p) { return u8(div257(num(p, 4))); };
        return Rgba(c(0), c(4), c(8));
    }
    default:
        return std::nullopt;
    }
}

// GTK's RGB ↔ HLS conversion (gtkstyle.c rgb_to_hls / hls_to_rgb, GTK3 GtkHSLA).
Rgbd gtk_shade(const Rgbd& c, double f) {
    const double r = c.r, g = c.g, b = c.b;
    const double mx = std::max({r, g, b}), mn = std::min({r, g, b});
    double h = 0, l = (mx + mn) / 2, s = 0;
    if (mx != mn) {
        s = l <= 0.5 ? (mx - mn) / (mx + mn) : (mx - mn) / (2 - mx - mn);
        const double d = mx - mn;
        if (r == mx)
            h = (g - b) / d;
        else if (g == mx)
            h = 2 + (b - r) / d;
        else
            h = 4 + (r - g) / d;
        h *= 60;
        if (h < 0) h += 360;
    }
    l = std::clamp(l * f, 0.0, 1.0);
    s = std::clamp(s * f, 0.0, 1.0);

    Rgbd out;
    out.a = c.a;
    if (s == 0) {
        out.r = out.g = out.b = l;
        return out;
    }
    const double m2 = l <= 0.5 ? l * (1 + s) : l + s - l * s;
    const double m1 = 2 * l - m2;
    auto channel = [&](double hue) {
        while (hue > 360) hue -= 360;
        while (hue < 0) hue += 360;
        if (hue < 60) return m1 + (m2 - m1) * hue / 60;
        if (hue < 180) return m2;
        if (hue < 240) return m1 + (m2 - m1) * (240 - hue) / 60;
        return m1;
    };
    out.r = channel(h + 120);
    out.g = channel(h);
    out.b = channel(h - 120);
    return out;
}

namespace {
double u16(double v) { return std::floor(v * 65535.0 + 0.5); }  // exact for n / 65535.0
}  // namespace

Rgbd gtk2_quantize(const Rgbd& c) {
    auto q = [](double v) { return std::trunc(std::clamp(v, 0.0, 1.0) * 65535.0) / 65535.0; };
    return Rgbd{q(c.r), q(c.g), q(c.b), c.a};
}

Rgbd gtk2_shade(const Rgbd& c, double f) { return gtk2_quantize(gtk_shade(c, f)); }

Rgbd gtk2_mix(const Rgbd& a, const Rgbd& b, double f) {
    // gtkrc.c: color->red = l.red * factor + r.red * (1.0 - factor), stored in a guint16.
    auto m = [f](double x, double y) {
        return std::trunc(std::clamp(u16(x) * f + u16(y) * (1.0 - f), 0.0, 65535.0)) / 65535.0;
    };
    return Rgbd{m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), 1};
}

Rgbd gtk2_average(const Rgbd& a, const Rgbd& b) {
    auto m = [](double x, double y) { return std::floor((u16(x) + u16(y)) / 2.0) / 65535.0; };
    return Rgbd{m(a.r, b.r), m(a.g, b.g), m(a.b, b.b), 1};
}

double pango_hex_channel(unsigned long v, std::size_t digits) {
    unsigned bits = static_cast<unsigned>(digits * 4);
    if (bits == 0 || bits > 16) return 0;
    unsigned long r = v << (16 - bits);
    while (bits < 16) {
        r |= r >> bits;
        bits *= 2;
    }
    return static_cast<double>(r & 0xffff) / 65535.0;
}

}  // namespace detail
}  // namespace desktop_theme
