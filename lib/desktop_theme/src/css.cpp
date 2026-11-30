// SPDX-License-Identifier: MIT
// Minimal CSS support for GTK3 themes (THEMING_PLAN.md §7.4, §7.4.1).

#include "css.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace desktop_theme {
namespace detail {
namespace css {

namespace {

bool is_ident_char(char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) || c == '-' || c == '_' || u >= 0x80;
}

bool is_space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

// Replace /* … */ comments with spaces, keeping newlines (line numbers stay right).
std::string strip_comments(std::string_view in) {
    std::string out(in);
    char quote = 0;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const char c = out[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '/' && i + 1 < out.size() && out[i + 1] == '*') {
            std::size_t j = i;
            for (; j < out.size(); ++j) {
                if (out[j] == '*' && j + 1 < out.size() && out[j + 1] == '/') {
                    out[j] = out[j + 1] = ' ';
                    break;
                }
                if (out[j] != '\n') out[j] = ' ';
            }
            i = j;
        }
    }
    return out;
}

// First index >= pos whose char is in `set`, outside strings, (), [].
std::size_t find_top(std::string_view t, std::size_t pos, std::string_view set) {
    int paren = 0, bracket = 0;
    char quote = 0;
    for (std::size_t i = pos; i < t.size(); ++i) {
        const char c = t[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') { quote = c; continue; }
        if (paren == 0 && bracket == 0 && set.find(c) != std::string_view::npos) return i;
        if (c == '(') ++paren;
        else if (c == ')' && paren > 0) --paren;
        else if (c == '[') ++bracket;
        else if (c == ']' && bracket > 0) --bracket;
    }
    return std::string_view::npos;
}

// t[k] == '{': index just after the matching '}' (or t.size()).
std::size_t skip_block(std::string_view t, std::size_t k) {
    int depth = 0;
    char quote = 0;
    for (std::size_t i = k; i < t.size(); ++i) {
        const char c = t[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '{') ++depth;
        else if (c == '}' && --depth == 0) return i + 1;
    }
    return t.size();
}

std::string unquote(std::string_view s) {
    std::string t = trim(s);
    if (t.size() >= 2 && (t.front() == '"' || t.front() == '\'') && t.back() == t.front())
        return t.substr(1, t.size() - 2);
    return t;
}

std::string import_url(std::string_view prelude) {
    std::string p = trim(prelude);
    if (p.size() > 4 && iequals(std::string_view(p).substr(0, 4), "url(")) {
        const auto close = p.find(')');
        return unquote(std::string_view(p).substr(4, close == std::string::npos ? std::string::npos : close - 4));
    }
    if (!p.empty() && (p[0] == '"' || p[0] == '\'')) {
        const auto close = p.find(p[0], 1);
        return p.substr(1, close == std::string::npos ? std::string::npos : close - 1);
    }
    return p;
}

}  // namespace

std::vector<std::string> split_top(std::string_view s, char sep) {
    std::vector<std::string> out;
    int paren = 0, bracket = 0;
    char quote = 0;
    std::string cur;
    auto push = [&]() {
        std::string t = trim(cur);
        if (!t.empty() || sep != ' ') out.push_back(t);
        cur.clear();
    };
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) {
            cur += c;
            if (c == '\\' && i + 1 < s.size()) cur += s[++i];
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') quote = c;
        else if (c == '(') ++paren;
        else if (c == ')' && paren > 0) --paren;
        else if (c == '[') ++bracket;
        else if (c == ']' && bracket > 0) --bracket;
        const bool at_sep = paren == 0 && bracket == 0 && (sep == ' ' ? is_space(c) : c == sep);
        if (at_sep) push();
        else cur += c;
    }
    push();
    if (sep == ' ') out.erase(std::remove(out.begin(), out.end(), std::string()), out.end());
    return out;
}

std::vector<Statement> parse_stylesheet(std::string_view in) {
    const std::string t = strip_comments(in);
    std::vector<std::size_t> line_starts{0};
    for (std::size_t i = 0; i < t.size(); ++i)
        if (t[i] == '\n') line_starts.push_back(i + 1);
    auto line_of = [&](std::size_t pos) {
        return static_cast<int>(std::upper_bound(line_starts.begin(), line_starts.end(), pos) - line_starts.begin());
    };

    std::vector<Statement> out;
    std::size_t i = 0;
    const std::size_t n = t.size();
    while (i < n) {
        while (i < n && is_space(t[i])) ++i;
        if (i >= n) break;
        const std::size_t start = i;
        if (t[i] == '@') {
            std::size_t j = i + 1;
            while (j < n && is_ident_char(t[j])) ++j;
            const std::string kw = lower(std::string_view(t).substr(i + 1, j - i - 1));
            const std::size_t k = find_top(t, j, ";{");
            if (k == std::string_view::npos) break;
            if (t[k] == '{') {  // @keyframes, @binding-set, … : skip the block
                i = skip_block(t, k);
                continue;
            }
            const std::string prelude = trim(std::string_view(t).substr(j, k - j));
            if (kw == "import") {
                Statement s;
                s.kind = Statement::Kind::Import;
                s.text = import_url(prelude);
                s.line = line_of(start);
                out.push_back(std::move(s));
            } else if (kw == "define-color") {
                std::size_t e = 0;
                while (e < prelude.size() && is_ident_char(prelude[e])) ++e;
                Statement s;
                s.kind = Statement::Kind::DefineColor;
                s.text = prelude.substr(0, e);
                s.value = trim(std::string_view(prelude).substr(e));
                s.line = line_of(start);
                if (!s.text.empty()) out.push_back(std::move(s));
            }
            i = k + 1;
            continue;
        }
        const std::size_t k = find_top(t, i, "{;}");
        if (k == std::string_view::npos) break;
        if (t[k] != '{') {  // stray text: skip it
            i = k + 1;
            continue;
        }
        Statement s;
        s.kind = Statement::Kind::Rule;
        s.text = trim(std::string_view(t).substr(i, k - i));
        s.line = line_of(start);
        const std::size_t end = skip_block(t, k);  // just after '}'
        const std::size_t body_end = end > k + 1 ? end - 1 : k + 1;
        std::size_t p = k + 1;
        while (p < body_end) {
            std::size_t q = find_top(std::string_view(t).substr(0, body_end), p, ";");
            if (q == std::string_view::npos) q = body_end;
            const std::string_view piece = std::string_view(t).substr(p, q - p);
            const std::size_t colon = piece.find(':');
            if (colon != std::string_view::npos) {
                Declaration d;
                d.property = lower(trim(piece.substr(0, colon)));
                d.value = trim(piece.substr(colon + 1));
                std::size_t first = p;
                while (first < q && is_space(t[first])) ++first;
                d.line = line_of(first);
                if (!d.property.empty()) s.decls.push_back(std::move(d));
            }
            p = q + 1;
        }
        out.push_back(std::move(s));
        i = end;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Color expressions

struct Expr {
    enum class Kind { Lit, Ref, Shade, Lighter, Darker, Mix, Alpha, Current } kind = Kind::Lit;
    Rgbd lit;
    std::string ref;
    double num = 0;
    ExprPtr a, b;
};

namespace {

class ExprParser {
public:
    explicit ExprParser(std::string_view s) : s_(s) {}

    ExprPtr parse_all() {
        ExprPtr e = color();
        ws();
        return e && p_ == s_.size() ? e : nullptr;
    }

private:
    void ws() {
        while (p_ < s_.size() && is_space(s_[p_])) ++p_;
    }
    bool eat(char c) {
        ws();
        if (p_ < s_.size() && s_[p_] == c) {
            ++p_;
            return true;
        }
        return false;
    }
    std::string ident() {
        const std::size_t b = p_;
        while (p_ < s_.size() && is_ident_char(s_[p_])) ++p_;
        return std::string(s_.substr(b, p_ - b));
    }
    std::optional<double> number(bool* percent = nullptr) {
        ws();
        const char* begin = s_.data() + p_;
        char* end = nullptr;
        const std::string tmp(s_.substr(p_));
        const double v = std::strtod(tmp.c_str(), &end);
        const std::size_t used = static_cast<std::size_t>(end - tmp.c_str());
        (void)begin;
        if (used == 0) return std::nullopt;
        p_ += used;
        if (percent) {
            *percent = p_ < s_.size() && s_[p_] == '%';
            if (*percent) ++p_;
        }
        return v;
    }
    static ExprPtr lit(Rgbd c) {
        auto e = std::make_shared<Expr>();
        e->kind = Expr::Kind::Lit;
        e->lit = c;
        return e;
    }
    static std::optional<Rgbd> hex(std::string_view h) {
        for (char c : h)
            if (!std::isxdigit(static_cast<unsigned char>(c))) return std::nullopt;
        const std::size_t n = h.size();
        if (n != 3 && n != 6 && n != 9 && n != 12) return std::nullopt;  // gdk_rgba_parse forms
        const std::size_t w = n / 3;
        Rgbd c;
        double* ch[3] = {&c.r, &c.g, &c.b};
        for (std::size_t i = 0; i < 3; ++i)
            *ch[i] = pango_hex_channel(std::strtoul(std::string(h.substr(i * w, w)).c_str(), nullptr, 16), w);
        return c;
    }

    ExprPtr color() {
        ws();
        if (p_ >= s_.size()) return nullptr;
        if (s_[p_] == '@') {
            ++p_;
            auto e = std::make_shared<Expr>();
            e->kind = Expr::Kind::Ref;
            e->ref = ident();
            return e->ref.empty() ? nullptr : e;
        }
        if (s_[p_] == '#') {
            ++p_;
            const std::size_t b = p_;
            while (p_ < s_.size() && std::isalnum(static_cast<unsigned char>(s_[p_]))) ++p_;
            auto c = hex(s_.substr(b, p_ - b));
            return c ? lit(*c) : nullptr;
        }
        const std::string name = ident();
        if (name.empty()) return nullptr;
        ws();
        if (p_ < s_.size() && s_[p_] == '(') {
            ++p_;
            return function(lower(name));
        }
        const std::string ln = lower(name);
        if (ln == "transparent") return lit(Rgbd{0, 0, 0, 0});
        if (ln == "currentcolor") {
            auto e = std::make_shared<Expr>();
            e->kind = Expr::Kind::Current;
            return e;
        }
        if (auto c = x11_named_color(name)) return lit(to_rgbd(*c));
        return nullptr;
    }

    ExprPtr function(const std::string& fn) {
        if (fn == "rgb" || fn == "rgba") {
            Rgbd c;
            double* ch[3] = {&c.r, &c.g, &c.b};
            for (int i = 0; i < 3; ++i) {
                if (i && !eat(',')) return nullptr;
                bool pct = false;
                auto v = number(&pct);
                if (!v) return nullptr;
                *ch[i] = std::clamp(pct ? *v / 100.0 : *v / 255.0, 0.0, 1.0);
            }
            if (eat(',')) {
                bool pct = false;
                auto v = number(&pct);
                if (!v) return nullptr;
                c.a = std::clamp(pct ? *v / 100.0 : *v, 0.0, 1.0);
            }
            if (!eat(')')) return nullptr;
            return lit(c);
        }
        auto e = std::make_shared<Expr>();
        if (fn == "shade" || fn == "alpha") {
            e->kind = fn == "shade" ? Expr::Kind::Shade : Expr::Kind::Alpha;
            e->a = color();
            if (!e->a || !eat(',')) return nullptr;
            auto v = number();
            if (!v || !eat(')')) return nullptr;
            e->num = *v;
            return e;
        }
        if (fn == "lighter" || fn == "darker") {
            e->kind = fn == "lighter" ? Expr::Kind::Lighter : Expr::Kind::Darker;
            e->a = color();
            if (!e->a || !eat(')')) return nullptr;
            return e;
        }
        if (fn == "mix") {
            e->kind = Expr::Kind::Mix;
            e->a = color();
            if (!e->a || !eat(',')) return nullptr;
            e->b = color();
            if (!e->b || !eat(',')) return nullptr;
            auto v = number();
            if (!v || !eat(')')) return nullptr;
            e->num = *v;
            return e;
        }
        return nullptr;  // unknown function (-gtk-win32-color, …)
    }

    std::string_view s_;
    std::size_t p_ = 0;
};

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

}  // namespace

ExprPtr parse_color(std::string_view text) { return ExprParser(text).parse_all(); }

Value evaluate(const ExprPtr& e, const DefineLookup& lookup, const Rgbd* current) {
    Value v;
    if (!e) return v;
    switch (e->kind) {
    case Expr::Kind::Lit:
        v.ok = true;
        v.color = e->lit;
        return v;
    case Expr::Kind::Current:
        if (current) {
            v.ok = true;
            v.color = *current;
        } else {
            v.current = true;
        }
        return v;
    case Expr::Kind::Ref:
        if (auto c = lookup(e->ref)) {
            v.ok = true;
            v.color = *c;
        }
        return v;
    default:
        break;
    }
    const Value a = evaluate(e->a, lookup, current);
    if (!a.ok) return a.current ? a : Value{};
    v.ok = true;
    switch (e->kind) {
    case Expr::Kind::Shade: v.color = gtk_shade(a.color, e->num); break;
    case Expr::Kind::Lighter: v.color = gtk_shade(a.color, 1.3); break;
    case Expr::Kind::Darker: v.color = gtk_shade(a.color, 0.7); break;
    case Expr::Kind::Alpha:
        v.color = a.color;
        v.color.a = clamp01(a.color.a * e->num);
        break;
    case Expr::Kind::Mix: {
        const Value b = evaluate(e->b, lookup, current);
        if (!b.ok) return b.current ? b : Value{};
        const double f = e->num;
        v.color.r = clamp01(a.color.r + (b.color.r - a.color.r) * f);
        v.color.g = clamp01(a.color.g + (b.color.g - a.color.g) * f);
        v.color.b = clamp01(a.color.b + (b.color.b - a.color.b) * f);
        v.color.a = clamp01(a.color.a + (b.color.a - a.color.a) * f);
        break;
    }
    default: return Value{};
    }
    return v;
}

void collect_refs(const ExprPtr& e, std::vector<std::string>& out) {
    if (!e) return;
    if (e->kind == Expr::Kind::Ref) out.push_back(e->ref);
    collect_refs(e->a, out);
    collect_refs(e->b, out);
}

// ---------------------------------------------------------------------------
// Images / gradients

namespace {

// "color [position]" → stop. The position is used only when it is a percentage.
bool parse_stop(const std::string& arg, Gradient::Stop& stop) {
    const auto parts = split_top(arg, ' ');
    if (parts.empty()) return false;
    std::string color_text = arg;
    if (parts.size() >= 2) {
        const std::string& last = parts.back();
        const bool looks_like_pos =
            !last.empty() && (std::isdigit(static_cast<unsigned char>(last[0])) || last[0] == '.' || last[0] == '-');
        if (looks_like_pos) {
            color_text.clear();
            for (std::size_t i = 0; i + 1 < parts.size(); ++i) color_text += (i ? " " : "") + parts[i];
            if (last.back() == '%') stop.pos = std::atof(last.c_str()) / 100.0;
        }
    }
    stop.color = parse_color(color_text);
    return stop.color != nullptr;
}

}  // namespace

namespace {

ImageKind parse_layer(const std::string& first, Gradient& out);

}  // namespace

ImageKind parse_image(std::string_view text, Gradient& out) {
    out.stops.clear();
    const auto layers = split_top(text, ',');
    bool other = false;
    for (const std::string& layer : layers) {
        Gradient g;
        switch (parse_layer(trim(layer), g)) {
        case ImageKind::Gradient: out = std::move(g); return ImageKind::Gradient;
        case ImageKind::Other: other = true; break;
        case ImageKind::None: break;
        }
    }
    return other || layers.empty() ? ImageKind::Other : ImageKind::None;
}

namespace {

ImageKind parse_layer(const std::string& first, Gradient& out) {
    if (iequals(first, "none")) return ImageKind::None;
    const auto open = first.find('(');
    if (open == std::string::npos || first.empty() || first.back() != ')') return ImageKind::Other;
    const std::string fn = lower(trim(std::string_view(first).substr(0, open)));
    const std::string inner = first.substr(open + 1, first.size() - open - 2);
    const auto args = split_top(inner, ',');

    if (fn == "linear-gradient" || fn == "repeating-linear-gradient" || fn == "radial-gradient" ||
        fn == "repeating-radial-gradient") {
        for (std::size_t i = 0; i < args.size(); ++i) {
            Gradient::Stop st;
            if (parse_stop(args[i], st)) {
                out.stops.push_back(st);
            } else if (i != 0) {
                out.stops.push_back(Gradient::Stop{});  // unparsable stop: makes the midpoint fail
            }
            // i == 0 and not a color: direction / shape / size — skipped
        }
        return out.stops.empty() ? ImageKind::Other : ImageKind::Gradient;
    }
    if (fn == "-gtk-gradient") {
        for (const std::string& a : args) {
            const std::string la = lower(a);
            auto inner_of = [&](std::size_t skip) { return a.substr(skip, a.size() - skip - 1); };
            if (la.rfind("from(", 0) == 0 && a.back() == ')') {
                out.stops.push_back(Gradient::Stop{0.0, parse_color(inner_of(5))});
            } else if (la.rfind("to(", 0) == 0 && a.back() == ')') {
                out.stops.push_back(Gradient::Stop{1.0, parse_color(inner_of(3))});
            } else if (la.rfind("color-stop(", 0) == 0 && a.back() == ')') {
                const auto cs = split_top(inner_of(11), ',');
                if (cs.size() == 2) {
                    double pos = std::atof(cs[0].c_str());
                    if (!cs[0].empty() && cs[0].back() == '%') pos /= 100.0;
                    out.stops.push_back(Gradient::Stop{pos, parse_color(cs[1])});
                }
            }
        }
        // -gtk-gradient lists stops in any order; sort the explicit positions.
        std::stable_sort(out.stops.begin(), out.stops.end(),
                         [](const Gradient::Stop& x, const Gradient::Stop& y) { return *x.pos < *y.pos; });
        return out.stops.empty() ? ImageKind::Other : ImageKind::Gradient;
    }
    if (fn == "image" && args.size() == 1) {  // image(<color>): a solid-color image (Adwaita)
        if (ExprPtr c = parse_color(args[0])) {
            out.stops.push_back(Gradient::Stop{std::nullopt, c});
            return ImageKind::Gradient;
        }
    }
    return ImageKind::Other;  // url(), -gtk-scaled(), -gtk-icontheme(), image(url), …
}

}  // namespace

std::optional<Rgbd> gradient_midpoint(const Gradient& g, const DefineLookup& lookup,
                                      std::vector<std::optional<Rgba>>* stops_out) {
    const std::size_t n = g.stops.size();
    std::vector<Rgbd> col(n);
    bool all_ok = true;
    if (stops_out) stops_out->clear();
    for (std::size_t i = 0; i < n; ++i) {
        const Value v = evaluate(g.stops[i].color, lookup);
        if (!v.ok) all_ok = false;
        else col[i] = v.color;
        if (stops_out) stops_out->push_back(v.ok ? std::optional<Rgba>(to_rgba(v.color)) : std::nullopt);
    }
    if (n == 0 || !all_ok) return std::nullopt;
    if (n == 1) return col[0];

    // CSS stop position fix-up: first defaults to 0, last to 1, positions never
    // decrease, missing ones are spaced evenly between their neighbours.
    std::vector<std::optional<double>> pos(n);
    for (std::size_t i = 0; i < n; ++i) pos[i] = g.stops[i].pos;
    if (!pos[0]) pos[0] = 0.0;
    if (!pos[n - 1]) pos[n - 1] = 1.0;
    double maxp = *pos[0];
    for (std::size_t i = 1; i < n; ++i)
        if (pos[i]) {
            if (*pos[i] < maxp) pos[i] = maxp;
            maxp = *pos[i];
        }
    for (std::size_t i = 1; i < n;) {
        if (pos[i]) {
            ++i;
            continue;
        }
        std::size_t j = i;
        while (!pos[j]) ++j;  // pos[n-1] is set
        const double a = *pos[i - 1], b = *pos[j];
        for (std::size_t k = i; k < j; ++k)
            pos[k] = a + (b - a) * static_cast<double>(k - i + 1) / static_cast<double>(j - i + 1);
        i = j;
    }
    const double mid = 0.5;
    if (mid <= *pos[0]) return col[0];
    if (mid >= *pos[n - 1]) return col[n - 1];
    for (std::size_t k = 0; k + 1 < n; ++k) {
        if (*pos[k] <= mid && mid <= *pos[k + 1]) {
            const double span = *pos[k + 1] - *pos[k];
            if (span <= 0) return col[k + 1];
            const double t = (mid - *pos[k]) / span;
            Rgbd c;
            c.r = col[k].r + (col[k + 1].r - col[k].r) * t;
            c.g = col[k].g + (col[k + 1].g - col[k].g) * t;
            c.b = col[k].b + (col[k + 1].b - col[k].b) * t;
            c.a = col[k].a + (col[k + 1].a - col[k].a) * t;
            return c;
        }
    }
    return col[n - 1];
}

// ---------------------------------------------------------------------------
// Selectors

namespace {

const char* canonical_state(const std::string& s) {
    static const char* const kStates[] = {"hover", "active", "checked",  "selected", "focus",
                                          "disabled", "backdrop", "link", "visited", "indeterminate"};
    for (const char* k : kStates)
        if (s == k) return k;
    // Pre-3.20 names.
    if (s == "prelight") return "hover";
    if (s == "insensitive") return "disabled";
    if (s == "inconsistent") return "indeterminate";
    return nullptr;
}

class SelectorParser {
public:
    explicit SelectorParser(std::string_view s) : s_(s) {}

    // Parses one compound selector. `simple_only` (inside :not()) accepts exactly one
    // simple selector. Returns false if nothing was parsed.
    bool compound(Compound& c, bool& supported, bool simple_only = false) {
        bool any = false;
        if (p_ < s_.size() && s_[p_] == '*') {
            c.element = "*";
            ++p_;
            any = true;
        } else if (p_ < s_.size() && is_ident_char(s_[p_])) {
            c.element = ident();
            any = true;
        }
        while (p_ < s_.size() && !(simple_only && any)) {
            const char ch = s_[p_];
            if (ch == '.') {
                ++p_;
                const std::string n = ident();
                if (n.empty()) supported = false;
                c.classes.push_back(n);
            } else if (ch == ':') {
                ++p_;
                if (p_ < s_.size() && s_[p_] == ':') {  // ::pseudo-element
                    supported = false;
                    ++p_;
                    ident();
                    skip_parens();
                    any = true;
                    continue;
                }
                const std::string n = lower(ident());
                if (n == "not" && p_ < s_.size() && s_[p_] == '(') {
                    ++p_;
                    Compound inner;
                    bool inner_ok = true;
                    while (p_ < s_.size() && is_space(s_[p_])) ++p_;
                    if (!compound(inner, inner_ok, true)) supported = false;
                    while (p_ < s_.size() && is_space(s_[p_])) ++p_;
                    if (p_ < s_.size() && s_[p_] == ')') ++p_;
                    else {
                        supported = false;
                        skip_to(')');
                    }
                    if (!inner_ok) supported = false;
                    c.nots.push_back(std::move(inner));
                } else if (n == "dir" && p_ < s_.size() && s_[p_] == '(') {  // :dir(ltr) / :dir(rtl)
                    ++p_;
                    while (p_ < s_.size() && is_space(s_[p_])) ++p_;
                    const std::string d = lower(ident());
                    while (p_ < s_.size() && is_space(s_[p_])) ++p_;
                    if ((d == "ltr" || d == "rtl") && p_ < s_.size() && s_[p_] == ')') {
                        ++p_;
                        c.states.push_back("dir-" + d);
                    } else {
                        supported = false;
                        skip_to(')');
                    }
                } else if (p_ < s_.size() && s_[p_] == '(') {  // :nth-child(), :drop()
                    supported = false;
                    skip_parens();
                } else if (const char* st = canonical_state(n)) {
                    c.states.emplace_back(st);
                } else {
                    supported = false;  // :first-child, unknown pseudo-classes
                }
            } else if (ch == '#') {
                ++p_;
                ident();
                supported = false;
            } else if (ch == '[') {
                skip_to(']');
                supported = false;
            } else {
                break;
            }
            any = true;
        }
        return any;
    }

    Selector parse() {
        Selector sel;
        sel.text = trim(s_);
        char pending = 0;
        bool supported = true;
        for (;;) {
            bool space = false;
            while (p_ < s_.size() && is_space(s_[p_])) ++p_, space = true;
            if (p_ >= s_.size()) break;
            const char ch = s_[p_];
            if (ch == '>') {
                pending = '>';
                ++p_;
                continue;
            }
            if (ch == '+' || ch == '~') {
                supported = false;
                pending = ' ';
                ++p_;
                continue;
            }
            if (space && !sel.parts.empty() && !pending) pending = ' ';
            Compound c;
            if (!compound(c, supported)) {
                supported = false;
                break;
            }
            if (!sel.parts.empty()) sel.combinators.push_back(pending ? pending : ' ');
            pending = 0;
            sel.parts.push_back(std::move(c));
        }
        if (sel.parts.empty() || pending) supported = false;
        sel.supported = supported;
        auto add_spec = [&](const Compound& c, auto& self) -> void {
            if (!c.element.empty() && c.element != "*") ++sel.spec_elements;
            sel.spec_classes += static_cast<int>(c.classes.size() + c.states.size());
            for (const Compound& n : c.nots) self(n, self);
        };
        for (const Compound& c : sel.parts) add_spec(c, add_spec);
        return sel;
    }

    bool at_end() {
        while (p_ < s_.size() && is_space(s_[p_])) ++p_;
        return p_ >= s_.size();
    }
    bool eat(char c) {
        while (p_ < s_.size() && is_space(s_[p_])) ++p_;
        if (p_ < s_.size() && s_[p_] == c) {
            ++p_;
            return true;
        }
        return false;
    }

private:
    std::string ident() {
        const std::size_t b = p_;
        while (p_ < s_.size() && is_ident_char(s_[p_])) ++p_;
        return std::string(s_.substr(b, p_ - b));
    }
    void skip_to(char c) {
        while (p_ < s_.size() && s_[p_] != c) ++p_;
        if (p_ < s_.size()) ++p_;
    }
    void skip_parens() {
        if (p_ >= s_.size() || s_[p_] != '(') return;
        int depth = 0;
        for (; p_ < s_.size(); ++p_) {
            if (s_[p_] == '(') ++depth;
            else if (s_[p_] == ')' && --depth == 0) {
                ++p_;
                return;
            }
        }
    }

    std::string_view s_;
    std::size_t p_ = 0;
};

bool contains(const std::vector<std::string>& v, const std::string& x) {
    return std::find(v.begin(), v.end(), x) != v.end();
}

bool match_compound(const Compound& c, const Node& n) {
    // GTK 3.24 matches CSS node names only: GTK 3.0–3.18 type names (GtkMenuItem) and
    // style classes (.menuitem) are not on the nodes, so such selectors never match (F1).
    if (!c.element.empty() && c.element != "*" && c.element != n.element) return false;
    for (const auto& cl : c.classes)
        if (!contains(n.classes, cl)) return false;
    for (const auto& st : c.states)
        if (!contains(n.states, st)) return false;
    for (const auto& no : c.nots)
        if (match_compound(no, n)) return false;
    return true;
}

bool match_from(const Selector& sel, std::size_t part, const std::vector<Node>& path, std::size_t node) {
    if (!match_compound(sel.parts[part], path[node])) return false;
    if (part == 0) return true;
    const char comb = sel.combinators[part - 1];
    if (comb == '>') return node > 0 && match_from(sel, part - 1, path, node - 1);
    for (std::size_t a = node; a-- > 0;)
        if (match_from(sel, part - 1, path, a)) return true;
    return false;
}

}  // namespace

Selector parse_selector(std::string_view text) { return SelectorParser(text).parse(); }

std::optional<std::vector<Node>> parse_descriptor(std::string_view text) {
    std::vector<Node> nodes;
    for (const std::string& part : split_top(text, '>')) {
        SelectorParser p(part);
        Compound c;
        bool supported = true;
        if (!p.compound(c, supported) || !supported || !p.at_end() || !c.nots.empty()) return std::nullopt;
        Node n;
        n.element = c.element;
        n.classes = c.classes;
        n.states = c.states;
        if (!contains(n.states, "dir-ltr") && !contains(n.states, "dir-rtl")) n.states.emplace_back("dir-ltr");
        nodes.push_back(std::move(n));
    }
    if (nodes.empty()) return std::nullopt;
    return nodes;
}

bool matches(const Selector& sel, const std::vector<Node>& path, std::size_t target) {
    if (!sel.supported || sel.parts.empty() || target >= path.size()) return false;
    return match_from(sel, sel.parts.size() - 1, path, target);
}

}  // namespace css
}  // namespace detail
}  // namespace desktop_theme
