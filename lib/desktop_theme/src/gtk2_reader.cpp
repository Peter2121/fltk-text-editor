// SPDX-License-Identifier: MIT
// GTK2 reader (THEMING_PLAN.md §8): gtkrc files, styles, symbolic colors,
// bindings and the merged styles of the widgets the palette uses.

#include "internal.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <set>

namespace desktop_theme {

const char* gtk2_kind_name(Gtk2Kind k) {
    static const char* const n[] = {"fg", "bg", "base", "text"};
    return n[static_cast<int>(k)];
}

const char* gtk2_state_name(Gtk2State s) {
    static const char* const n[] = {"NORMAL", "ACTIVE", "PRELIGHT", "SELECTED", "INSENSITIVE"};
    return n[static_cast<int>(s)];
}

std::optional<Rgba> Gtk2ThemeData::color(std::string_view symbolic_name) const {
    for (const auto& s : symbolic)
        if (s.first == symbolic_name) return s.second.value;
    return std::nullopt;
}

const Gtk2Style* Gtk2ThemeData::style(std::string_view name) const {
    auto it = styles.find(std::string(name));
    return it == styles.end() ? nullptr : &it->second;
}

namespace detail {
namespace {

// ---------------------------------------------------------------------------
// Tokenizer (GScanner-like, as configured by gtkrc.c)

struct Token {
    enum class Type { End, Ident, String, Int, Float, Symbol } type = Type::End;
    std::string text;  // identifier / string contents / number text
    char sym = 0;
    double num = 0;
    int line = 0;
};

class Lexer {
public:
    explicit Lexer(std::string_view s) : s_(s) {}

    Token next() {
        skip();
        Token t;
        t.line = line_;
        if (p_ >= s_.size()) return t;
        const char c = s_[p_];
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            const std::size_t b = p_;
            while (p_ < s_.size() &&
                   (std::isalnum(static_cast<unsigned char>(s_[p_])) || s_[p_] == '_' || s_[p_] == '-'))
                ++p_;
            t.type = Token::Type::Ident;
            t.text = std::string(s_.substr(b, p_ - b));
            return t;
        }
        if (c == '"') {
            ++p_;
            t.type = Token::Type::String;
            while (p_ < s_.size() && s_[p_] != '"') {
                if (s_[p_] == '\n') ++line_;
                if (s_[p_] == '\\' && p_ + 1 < s_.size()) {
                    const char e = s_[++p_];
                    t.text += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e;
                } else {
                    t.text += s_[p_];
                }
                ++p_;
            }
            if (p_ < s_.size()) ++p_;
            return t;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && p_ + 1 < s_.size() &&
                                                            std::isdigit(static_cast<unsigned char>(s_[p_ + 1]))) ||
            (c == '-' && p_ + 1 < s_.size() &&
             (std::isdigit(static_cast<unsigned char>(s_[p_ + 1])) || s_[p_ + 1] == '.'))) {
            const std::size_t b = p_;
            ++p_;
            bool is_float = c == '.';
            while (p_ < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[p_])) || s_[p_] == '.')) {
                if (s_[p_] == '.') is_float = true;
                ++p_;
            }
            t.text = std::string(s_.substr(b, p_ - b));
            t.num = std::atof(t.text.c_str());
            t.type = is_float ? Token::Type::Float : Token::Type::Int;
            return t;
        }
        t.type = Token::Type::Symbol;
        t.sym = c;
        ++p_;
        return t;
    }

private:
    void skip() {
        for (;;) {
            while (p_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[p_]))) {
                if (s_[p_] == '\n') ++line_;
                ++p_;
            }
            if (p_ < s_.size() && s_[p_] == '#') {
                while (p_ < s_.size() && s_[p_] != '\n') ++p_;
                continue;
            }
            if (p_ + 1 < s_.size() && s_[p_] == '/' && s_[p_ + 1] == '*') {
                p_ += 2;
                while (p_ + 1 < s_.size() && !(s_[p_] == '*' && s_[p_ + 1] == '/')) {
                    if (s_[p_] == '\n') ++line_;
                    ++p_;
                }
                p_ = std::min(s_.size(), p_ + 2);
                continue;
            }
            return;
        }
    }

    std::string_view s_;
    std::size_t p_ = 0;
    int line_ = 1;
};

// ---------------------------------------------------------------------------
// Color expressions (gtk_rc_parse_color_full)

struct G2Expr {
    enum class Kind { Lit, Ref, Shade, Mix } kind = Kind::Lit;
    Rgbd lit;
    std::string ref;
    double f = 0;
    std::shared_ptr<const G2Expr> a, b;
};
using G2ExprPtr = std::shared_ptr<const G2Expr>;

// gdk_color_parse: #rgb, #rrggbb, #rrrgggbbb, #rrrrggggbbbb or an X11/Pango name.
std::optional<Rgbd> parse_gdk_color(const std::string& s) {
    if (!s.empty() && s[0] == '#') {
        const std::string h = s.substr(1);
        const std::size_t n = h.size();
        if (n != 3 && n != 6 && n != 9 && n != 12) return std::nullopt;
        for (char c : h)
            if (!std::isxdigit(static_cast<unsigned char>(c))) return std::nullopt;
        const std::size_t w = n / 3;
        Rgbd c;
        double* ch[3] = {&c.r, &c.g, &c.b};
        for (std::size_t i = 0; i < 3; ++i)
            *ch[i] = pango_hex_channel(std::strtoul(h.substr(i * w, w).c_str(), nullptr, 16), w);
        return c;
    }
    if (auto c = x11_named_color(s)) return to_rgbd(*c);
    return std::nullopt;
}

struct Settings {
    std::string theme_name;
    // gtk-color-scheme / gtk_color_scheme entries in definition order (later wins).
    std::vector<std::pair<std::string, Gtk2Value>> scheme;
    std::map<std::string, Rgbd> scheme_exact;  // the same, 16-bit precision
};

// A parsed style before evaluation.
struct RawStyle {
    std::string parent;
    std::array<std::array<std::optional<std::pair<Gtk2Value, G2ExprPtr>>, 5>, 4> colors{};
    std::map<std::string, std::pair<Gtk2Value, G2ExprPtr>> properties;
    std::map<std::string, std::pair<Gtk2Value, G2ExprPtr>> symbolic;
    std::map<std::string, Rgbd> symbolic_exact;  // resolved color["name"], 16-bit precision
};

int priority_value(const std::string& p) {
    if (p == "lowest") return 0;
    if (p == "gtk") return 4;
    if (p == "application") return 8;
    if (p == "theme") return 10;
    if (p == "rc") return 12;
    if (p == "highest") return 15;
    return -1;
}

constexpr int kPrioTheme = 10, kPrioRc = 12;

struct State {
    Settings settings;
    std::map<std::string, RawStyle> styles;
    std::vector<std::string> style_order;
    std::vector<Gtk2Binding> bindings;
    int binding_order = 0;
};

// ---------------------------------------------------------------------------
// Evaluation. GTK2 resolves a style's colors while parsing it (gtk_rc_parse_color_full):
// @name is looked up in the style's own color["name"] entries (including those copied
// from its parent), then in the color scheme as merged so far (F2).

class Evaluator {
public:
    explicit Evaluator(const State& st) : st_(st) {}

    std::optional<Rgbd> eval(const G2ExprPtr& e, const RawStyle* style) const {
        if (!e) return std::nullopt;
        switch (e->kind) {
        case G2Expr::Kind::Lit: return e->lit;
        case G2Expr::Kind::Ref: return symbolic(e->ref, style);
        case G2Expr::Kind::Shade: {
            auto a = eval(e->a, style);
            if (!a) return std::nullopt;
            return gtk2_shade(*a, e->f);
        }
        case G2Expr::Kind::Mix: {
            auto a = eval(e->a, style), b = eval(e->b, style);
            if (!a || !b) return std::nullopt;
            return gtk2_mix(*a, *b, e->f);  // GTK2: a·f + b·(1−f), 16-bit
        }
        }
        return std::nullopt;
    }

private:
    std::optional<Rgbd> symbolic(const std::string& name, const RawStyle* style) const {
        if (style) {
            auto it = style->symbolic_exact.find(name);
            if (it != style->symbolic_exact.end()) return it->second;
        }
        auto it = st_.settings.scheme_exact.find(name);
        if (it != st_.settings.scheme_exact.end()) return it->second;
        return std::nullopt;
    }

    const State& st_;
};

class Parser {
public:
    Parser(Context& ctx, State& st, std::map<std::string, std::string>& cache, std::vector<std::string>& rc_files)
        : ctx_(ctx), st_(st), cache_(cache), rc_files_(rc_files), ev_(st) {}

    void parse_file(const std::string& path, int priority, int depth) {
        if (depth > ctx_.options.max_include_depth) {
            ctx_.warn("gtk2: include nested too deeply at " + path);
            return;
        }
        auto it = cache_.find(path);
        if (it == cache_.end()) {
            std::string text;
            if (!file_exists(path) || !ctx_.read_file(path, text)) return;
            it = cache_.emplace(path, std::move(text)).first;
        }
        if (std::find(rc_files_.begin(), rc_files_.end(), path) == rc_files_.end()) rc_files_.push_back(path);
        const std::string saved_file = file_;
        const int saved_prio = priority_;
        const int saved_depth = depth_;
        file_ = path;
        priority_ = priority;
        depth_ = depth;
        Lexer lex(it->second);
        lex_ = &lex;
        advance();
        while (tok_.type != Token::Type::End) statement();
        file_ = saved_file;
        priority_ = saved_prio;
        depth_ = saved_depth;
        lex_ = nullptr;
    }

private:
    void advance() { tok_ = lex_->next(); }
    bool is_sym(char c) const { return tok_.type == Token::Type::Symbol && tok_.sym == c; }
    bool is_ident(const char* s) const { return tok_.type == Token::Type::Ident && tok_.text == s; }

    void skip_block() {  // tok_ is '{'
        int depth = 0;
        while (tok_.type != Token::Type::End) {
            if (is_sym('{')) ++depth;
            else if (is_sym('}') && --depth == 0) {
                advance();
                return;
            }
            advance();
        }
    }

    // Skip one value (string, number, identifier, { … } block, function call).
    void skip_value() {
        if (is_sym('{')) {
            skip_block();
            return;
        }
        if (tok_.type == Token::Type::Ident) {
            advance();
            if (is_sym('(')) {
                int depth = 0;
                while (tok_.type != Token::Type::End) {
                    if (is_sym('(')) ++depth;
                    else if (is_sym(')') && --depth == 0) {
                        advance();
                        return;
                    }
                    advance();
                }
            }
            return;
        }
        if (is_sym('@')) {
            advance();
            if (tok_.type == Token::Type::Ident) advance();
            return;
        }
        if (tok_.type != Token::Type::End) advance();
    }

    std::string where() const { return file_ + ":" + std::to_string(tok_.line); }

    void statement() {
        if (tok_.type != Token::Type::Ident) {
            if (is_sym('{')) skip_block();
            else advance();
            return;
        }
        const std::string kw = tok_.text;
        const int line = tok_.line;
        advance();
        if (kw == "include") {
            if (tok_.type == Token::Type::String) {
                std::string inc = tok_.text;
                advance();
                if (!inc.empty() && inc[0] != '/') inc = path_join(dir_name(file_), inc);
                const std::string f = file_;
                const int p = priority_, d = depth_;
                Lexer* l = lex_;
                const Token t = tok_;
                parse_file(inc, p, d + 1);
                file_ = f;
                priority_ = p;
                depth_ = d;
                lex_ = l;
                tok_ = t;
            }
            return;
        }
        if (kw == "style") {
            style();
            return;
        }
        if (kw == "class" || kw == "widget_class" || kw == "widget") {
            binding(kw);
            return;
        }
        if (kw == "binding") {
            while (tok_.type != Token::Type::End && !is_sym('{')) advance();
            if (is_sym('{')) skip_block();
            return;
        }
        if (kw == "pixmap_path" || kw == "module_path" || kw == "im_module_file") {
            if (tok_.type == Token::Type::String) advance();
            return;
        }
        // Settings: gtk-xxx = value (dashes and underscores are equivalent).
        std::string setting = kw;
        std::replace(setting.begin(), setting.end(), '_', '-');
        if (setting.rfind("gtk-", 0) == 0 && is_sym('=')) {
            advance();
            if (setting == "gtk-theme-name" && tok_.type == Token::Type::String) {
                st_.settings.theme_name = tok_.text;
                advance();
            } else if (setting == "gtk-color-scheme" && tok_.type == Token::Type::String) {
                color_scheme(tok_.text, line);
                advance();
            } else {
                skip_value();
            }
            return;
        }
        // Unknown statement: skip an "= value" if present.
        if (is_sym('=')) {
            advance();
            skip_value();
        }
    }

    // "name:#color\nname2:#color2" (also ';'-separated).
    void color_scheme(const std::string& s, int line) {
        std::string norm = s;
        std::replace(norm.begin(), norm.end(), ';', '\n');
        for (const std::string& entry : split(norm, '\n')) {
            const auto colon = entry.find(':');
            if (colon == std::string::npos) continue;
            const std::string name = trim(entry.substr(0, colon));
            const std::string value = trim(entry.substr(colon + 1));
            if (name.empty()) continue;
            Gtk2Value v;
            v.text = value;
            v.file = file_;
            v.line = line;
            if (auto c = parse_gdk_color(value)) {
                v.value = to_rgba(*c);
                st_.settings.scheme_exact[name] = *c;
            } else {
                ctx_.warn("gtk2: invalid color '" + value + "' for '" + name + "' in color scheme at " + file_);
            }
            auto& sc = st_.settings.scheme;
            auto it = std::find_if(sc.begin(), sc.end(), [&](const auto& p) { return p.first == name; });
            if (it != sc.end()) it->second = v;
            else sc.emplace_back(name, v);
        }
    }

    void binding(const std::string& type) {
        if (tok_.type != Token::Type::String) return;
        Gtk2Binding b;
        b.type = type;
        b.pattern = tok_.text;
        b.priority = priority_;
        advance();
        if (tok_.type != Token::Type::Ident) return;
        const bool is_style = tok_.text == "style";
        advance();
        if (is_sym(':')) {
            advance();
            if (tok_.type == Token::Type::Ident) {
                const int p = priority_value(tok_.text);
                if (p >= 0) b.priority = p;
                else ctx_.warn("gtk2: unknown priority '" + tok_.text + "' at " + where());
                advance();
            }
        }
        if (tok_.type != Token::Type::String) return;
        b.style = tok_.text;
        advance();
        if (!is_style) return;  // "binding" (key bindings): not about colors
        b.order = st_.binding_order++;
        st_.bindings.push_back(std::move(b));
    }

    G2ExprPtr color_expr() {
        auto e = std::make_shared<G2Expr>();
        if (tok_.type == Token::Type::String) {
            const std::string s = tok_.text;
            advance();
            auto c = parse_gdk_color(s);
            if (!c) return nullptr;
            e->lit = *c;
            return e;
        }
        if (is_sym('{')) {
            advance();
            double ch[3] = {0, 0, 0};
            for (int i = 0; i < 3; ++i) {
                if (i) {
                    if (!is_sym(',')) return nullptr;
                    advance();
                }
                // gtkrc.c: an int is the 16-bit value, a float is truncated (float × 65535).
                double v;
                if (tok_.type == Token::Type::Int) v = tok_.num;
                else if (tok_.type == Token::Type::Float) v = std::trunc(tok_.num * 65535.0);
                else return nullptr;
                ch[i] = std::clamp(v, 0.0, 65535.0) / 65535.0;
                advance();
            }
            if (!is_sym('}')) return nullptr;
            advance();
            e->lit = Rgbd{ch[0], ch[1], ch[2], 1};
            return e;
        }
        if (is_sym('@')) {
            advance();
            if (tok_.type != Token::Type::Ident) return nullptr;
            e->kind = G2Expr::Kind::Ref;
            e->ref = tok_.text;
            advance();
            return e;
        }
        if (tok_.type == Token::Type::Ident) {
            const std::string fn = tok_.text;
            advance();
            if (!is_sym('(')) return nullptr;
            advance();
            auto number = [&](double& out) {
                if (tok_.type != Token::Type::Int && tok_.type != Token::Type::Float) return false;
                out = tok_.num;
                advance();
                return true;
            };
            auto comma = [&]() {
                if (!is_sym(',')) return false;
                advance();
                return true;
            };
            if (fn == "shade") {
                e->kind = G2Expr::Kind::Shade;
                if (!number(e->f) || !comma()) return nullptr;
                e->a = color_expr();
            } else if (fn == "lighter" || fn == "darker") {
                e->kind = G2Expr::Kind::Shade;
                e->f = fn == "lighter" ? 1.3 : 0.7;
                e->a = color_expr();
            } else if (fn == "mix") {
                e->kind = G2Expr::Kind::Mix;
                if (!number(e->f) || !comma()) return nullptr;
                e->a = color_expr();
                if (!e->a || !comma()) return nullptr;
                e->b = color_expr();
                if (!e->b) return nullptr;
            } else {
                return nullptr;
            }
            if (!e->a || !is_sym(')')) return nullptr;
            advance();
            return e;
        }
        return nullptr;
    }

    // Parses "= color" for a style entry; on failure the value is skipped.
    std::optional<std::pair<Gtk2Value, G2ExprPtr>> assigned_color(bool warn_on_fail) {
        if (!is_sym('=')) return std::nullopt;
        advance();
        Gtk2Value v;
        v.file = file_;
        v.line = tok_.line;
        v.text = describe_value();
        Lexer* saved = lex_;
        (void)saved;
        G2ExprPtr e = color_expr();
        if (!e) {
            if (warn_on_fail) ctx_.warn("gtk2: cannot parse color at " + file_ + ":" + std::to_string(v.line));
            return std::nullopt;
        }
        return std::make_pair(v, e);
    }

    // A short text for the value at the current token (for provenance).
    std::string describe_value() const {
        switch (tok_.type) {
        case Token::Type::String: return "\"" + tok_.text + "\"";
        case Token::Type::Ident: return tok_.text + "(…)";
        case Token::Type::Int:
        case Token::Type::Float: return tok_.text;
        case Token::Type::Symbol: return tok_.sym == '@' ? "@…" : std::string(1, tok_.sym) + "…";
        default: return "";
        }
    }

    static int state_index(const std::string& s) {
        const std::string u = [&] {
            std::string x = s;
            for (char& c : x) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            return x;
        }();
        static const char* const n[] = {"NORMAL", "ACTIVE", "PRELIGHT", "SELECTED", "INSENSITIVE"};
        for (int i = 0; i < 5; ++i)
            if (u == n[i]) return i;
        return -1;
    }

    void style() {
        if (tok_.type != Token::Type::String) return;
        const std::string name = tok_.text;
        advance();
        if (!st_.styles.count(name)) st_.style_order.push_back(name);
        RawStyle& s = st_.styles[name];
        if (is_sym('=')) {
            advance();
            if (tok_.type == Token::Type::String) {
                const std::string parent = tok_.text;
                advance();
                auto p = st_.styles.find(parent);
                if (p != st_.styles.end() && parent != name) {
                    // gtk_rc_parse_style: the parent's settings are copied now.
                    const RawStyle copy = p->second;
                    for (int k = 0; k < 4; ++k)
                        for (int st = 0; st < 5; ++st)
                            if (copy.colors[k][st]) s.colors[k][st] = copy.colors[k][st];
                    for (const auto& kv : copy.properties) s.properties[kv.first] = kv.second;
                    for (const auto& kv : copy.symbolic) s.symbolic[kv.first] = kv.second;
                    for (const auto& kv : copy.symbolic_exact) s.symbolic_exact[kv.first] = kv.second;
                } else if (p == st_.styles.end()) {
                    ctx_.warn("gtk2: parent style \"" + parent + "\" of \"" + name + "\" not defined at " + where());
                }
                s.parent = parent;
            }
        }
        if (!is_sym('{')) return;
        advance();
        while (tok_.type != Token::Type::End && !is_sym('}')) style_item(s);
        if (is_sym('}')) advance();
    }

    void style_item(RawStyle& s) {
        if (tok_.type != Token::Type::Ident) {
            if (is_sym('{')) skip_block();
            else advance();
            return;
        }
        const std::string kw = tok_.text;
        advance();
        static const char* const kinds[] = {"fg", "bg", "base", "text"};
        for (int k = 0; k < 4; ++k) {
            if (kw != kinds[k]) continue;
            if (!is_sym('[')) return;
            advance();
            const int stt = tok_.type == Token::Type::Ident ? state_index(tok_.text) : -1;
            advance();
            if (!is_sym(']')) return;
            advance();
            auto c = assigned_color(true);
            if (stt >= 0 && c) {
                resolve(*c, s, std::string(kinds[k]) + "[" + gtk2_state_name(static_cast<Gtk2State>(stt)) + "]");
                s.colors[k][stt] = *c;
            }
            return;
        }
        if (kw == "color") {  // color["name"] = value
            if (!is_sym('[')) return;
            advance();
            std::string n;
            if (tok_.type == Token::Type::String) {
                n = tok_.text;
                advance();
            }
            if (!is_sym(']')) return;
            advance();
            auto c = assigned_color(true);
            if (!n.empty() && c) {
                if (auto exact = resolve(*c, s, "color[\"" + n + "\"]")) s.symbolic_exact[n] = *exact;
                else s.symbolic_exact.erase(n);
                s.symbolic[n] = *c;
            }
            return;
        }
        if (kw == "engine") {
            if (tok_.type == Token::Type::String) advance();
            if (is_sym('{')) skip_block();
            return;
        }
        if (kw == "stock" || kw == "bg_pixmap" || kw == "icons") {
            // stock["x"] = { … }, bg_pixmap[STATE] = "file"
            if (is_sym('[')) {
                while (tok_.type != Token::Type::End && !is_sym(']')) advance();
                if (is_sym(']')) advance();
            }
            if (is_sym('=')) {
                advance();
                skip_value();
            }
            return;
        }
        // Style property: Class::prop = value
        if (is_sym(':')) {
            advance();
            if (!is_sym(':')) return;
            advance();
            if (tok_.type != Token::Type::Ident) return;
            // GTK2 canonicalizes property names: '_' and '-' are the same (F3).
            std::string pname = tok_.text;
            std::replace(pname.begin(), pname.end(), '_', '-');
            const std::string prop = kw + "::" + pname;
            advance();
            if (!is_sym('=')) return;
            // Only color-valued properties are kept; others are skipped silently.
            Lexer probe = *lex_;
            const Token saved = tok_;
            auto c = assigned_color(false);
            if (c) {
                resolve(*c, s, prop);
                s.properties[prop] = *c;
            } else {
                *lex_ = probe;  // rewind and skip the value properly
                tok_ = saved;
                advance();      // '='
                skip_value();
            }
            return;
        }
        // font_name = "…", xthickness = 2, …
        if (is_sym('=')) {
            advance();
            skip_value();
        }
    }

    // Resolves a style entry now, as GTK2 does; warns when it can't.
    std::optional<Rgbd> resolve(std::pair<Gtk2Value, G2ExprPtr>& entry, const RawStyle& s, const std::string& what) {
        const auto c = ev_.eval(entry.second, &s);
        if (c) entry.first.value = to_rgba(*c);
        else ctx_.warn("gtk2: unresolved color " + what + " at " + entry.first.file + ":" +
                       std::to_string(entry.first.line));
        return c;
    }

    Context& ctx_;
    State& st_;
    std::map<std::string, std::string>& cache_;
    std::vector<std::string>& rc_files_;
    Evaluator ev_;
    Lexer* lex_ = nullptr;
    Token tok_;
    std::string file_;
    int priority_ = kPrioRc;
    int depth_ = 0;
};

// ---------------------------------------------------------------------------
// Bindings → merged styles (§8.4)

// GTK2 class hierarchy for the classes the palette and common themes use.
const std::map<std::string, std::string>& parents() {
    static const std::map<std::string, std::string> p = {
        {"GtkWidget", "GtkObject"},          {"GtkContainer", "GtkWidget"},
        {"GtkBin", "GtkContainer"},          {"GtkWindow", "GtkBin"},
        {"GtkButton", "GtkBin"},             {"GtkToggleButton", "GtkButton"},
        {"GtkCheckButton", "GtkToggleButton"}, {"GtkRadioButton", "GtkCheckButton"},
        {"GtkMenuShell", "GtkContainer"},    {"GtkMenu", "GtkMenuShell"},
        {"GtkMenuBar", "GtkMenuShell"},      {"GtkItem", "GtkBin"},
        {"GtkMenuItem", "GtkItem"},          {"GtkTextView", "GtkContainer"},
        {"GtkTreeView", "GtkContainer"},     {"GtkRange", "GtkWidget"},
        {"GtkScrollbar", "GtkRange"},        {"GtkVScrollbar", "GtkScrollbar"},
        {"GtkHScrollbar", "GtkScrollbar"},   {"GtkScale", "GtkRange"},
        {"GtkMisc", "GtkWidget"},            {"GtkLabel", "GtkMisc"},
        {"GtkAlignment", "GtkBin"},          {"GtkBox", "GtkContainer"},
        {"GtkHBox", "GtkBox"},               {"GtkVBox", "GtkBox"},
        {"GtkScrolledWindow", "GtkBin"},     {"GtkEntry", "GtkWidget"},
        {"GtkSpinButton", "GtkEntry"},       {"GtkNotebook", "GtkContainer"},
        {"GtkFrame", "GtkBin"},              {"GtkComboBox", "GtkBin"},
        {"GtkProgress", "GtkWidget"},        {"GtkProgressBar", "GtkProgress"},
        {"GtkStatusbar", "GtkHBox"},         {"GtkToolbar", "GtkContainer"},
    };
    return p;
}

std::vector<std::string> hierarchy(const std::string& cls) {  // derived first
    std::vector<std::string> out;
    std::string c = cls;
    while (!c.empty() && out.size() < 16) {
        out.push_back(c);
        auto it = parents().find(c);
        c = it == parents().end() ? "" : it->second;
    }
    return out;
}

bool is_a(const std::string& cls, const std::string& base) {
    for (const auto& c : hierarchy(cls))
        if (c == base) return true;
    return false;
}

// Glob ('*', '?') over a dotted path; "<Type>" matches one whole component that is-a Type.
class PathMatcher {
public:
    PathMatcher(const std::vector<std::string>& comps, bool typed) : comps_(comps), typed_(typed) {
        for (std::size_t i = 0; i < comps.size(); ++i) {
            if (i) s_ += '.';
            starts_[s_.size()] = i;
            s_ += comps[i];
        }
    }

    bool match(const std::string& pattern) const { return m(pattern, 0, 0); }

private:
    bool m(const std::string& p, std::size_t pi, std::size_t si) const {
        if (pi == p.size()) return si == s_.size();
        const char c = p[pi];
        if (c == '*') {
            for (std::size_t k = si; k <= s_.size(); ++k)
                if (m(p, pi + 1, k)) return true;
            return false;
        }
        if (c == '?') return si < s_.size() && m(p, pi + 1, si + 1);
        if (c == '<') {
            const auto close = p.find('>', pi);
            if (close != std::string::npos) {
                auto st = starts_.find(si);
                if (st == starts_.end()) return false;
                const std::string& comp = comps_[st->second];
                const std::string type = p.substr(pi + 1, close - pi - 1);
                if (!(typed_ ? is_a(comp, type) : comp == type)) return false;
                return m(p, close + 1, si + comp.size());
            }
        }
        return si < s_.size() && s_[si] == c && m(p, pi + 1, si + 1);
    }

    const std::vector<std::string>& comps_;
    bool typed_;
    std::string s_;
    std::map<std::size_t, std::size_t> starts_;
};

struct Target {
    const char* key;
    const char* cls;
    const char* class_path;
    const char* name_path;
};

const Target kTargets[] = {
    {"GtkWindow", "GtkWindow", "GtkWindow", "GtkWindow"},
    {"GtkTextView", "GtkTextView", "GtkWindow.GtkScrolledWindow.GtkTextView",
     "GtkWindow.GtkScrolledWindow.GtkTextView"},
    {"GtkTreeView", "GtkTreeView", "GtkWindow.GtkScrolledWindow.GtkTreeView",
     "GtkWindow.GtkScrolledWindow.GtkTreeView"},
    {"GtkEntry", "GtkEntry", "GtkWindow.GtkEntry", "GtkWindow.GtkEntry"},
    {"GtkButton", "GtkButton", "GtkWindow.GtkButton", "GtkWindow.GtkButton"},
    {"GtkMenu", "GtkMenu", "GtkWindow.GtkMenu", "GtkWindow.GtkMenu"},
    {"GtkMenuItem", "GtkMenuItem", "GtkWindow.GtkMenu.GtkMenuItem", "GtkWindow.GtkMenu.GtkMenuItem"},
    {"GtkMenuBar", "GtkMenuBar", "GtkWindow.GtkVBox.GtkMenuBar", "GtkWindow.GtkVBox.GtkMenuBar"},
    {"GtkMenuBar.GtkMenuItem", "GtkMenuItem", "GtkWindow.GtkVBox.GtkMenuBar.GtkMenuItem",
     "GtkWindow.GtkVBox.GtkMenuBar.GtkMenuItem"},
    {"GtkScrollbar", "GtkVScrollbar", "GtkWindow.GtkScrolledWindow.GtkVScrollbar",
     "GtkWindow.GtkScrolledWindow.GtkVScrollbar"},
    {"gtk-tooltip", "GtkWindow", "GtkWindow", "gtk-tooltip"},
    {"gtk-tooltip.GtkLabel", "GtkLabel", "GtkWindow.GtkAlignment.GtkHBox.GtkLabel",
     "gtk-tooltip.GtkAlignment.GtkHBox.GtkLabel"},
};

Gtk2Style merge_for(const Target& t, const Gtk2ThemeData& d) {
    const std::vector<std::string> cls_path = split(t.class_path, '.');
    const std::vector<std::string> name_path = split(t.name_path, '.');
    const PathMatcher class_m(cls_path, true), name_m(name_path, false);
    const std::vector<std::string> hier = hierarchy(t.cls);

    struct Cand {
        const Gtk2Binding* b;
        int kind;   // class 0 < widget_class 1 < widget 2
        int depth;  // class bindings: base classes first
    };
    std::vector<Cand> cands;
    for (const Gtk2Binding& b : d.bindings) {
        if (b.type == "class") {
            // Matched against the type names of the widget's class hierarchy.
            for (std::size_t i = 0; i < hier.size(); ++i) {
                const std::vector<std::string> one{hier[i]};
                if (PathMatcher(one, false).match(b.pattern)) {
                    cands.push_back({&b, 0, static_cast<int>(hier.size() - i)});
                    break;
                }
            }
        } else if (b.type == "widget_class") {
            if (class_m.match(b.pattern)) cands.push_back({&b, 1, 0});
        } else if (b.type == "widget") {
            if (name_m.match(b.pattern)) cands.push_back({&b, 2, 0});
        }
    }
    std::stable_sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) {
        if (x.b->priority != y.b->priority) return x.b->priority < y.b->priority;
        if (x.kind != y.kind) return x.kind < y.kind;
        if (x.depth != y.depth) return x.depth < y.depth;
        return x.b->order < y.b->order;
    });

    // Start from GTK2's built-in style (§8.4, the gtk2-default table): what GTK shows for
    // every entry no theme style sets.
    Gtk2Style out = gtk2_default_style(t.key);
    out.name = t.key;
    std::string applied;
    for (const Cand& c : cands) {  // later candidates override earlier ones
        const Gtk2Style* s = d.style(c.b->style);
        if (!s) continue;
        applied += (applied.empty() ? "" : ", ") + c.b->style;
        for (int k = 0; k < 4; ++k)
            for (int st = 0; st < 5; ++st)
                if (s->colors[k][st]) out.colors[k][st] = s->colors[k][st];
        for (const auto& kv : s->properties) out.properties[kv.first] = kv.second;
    }
    out.parent = applied;  // the styles applied, least important first

    // F3: a widget looks a style property up along its class chain, most derived class
    // first (GtkEntry::cursor-color before GtkWidget::cursor-color). The result is stored
    // under the property's owner, the name GTK reports it with.
    static const char* const kOwned[][2] = {
        {"GtkWidget", "cursor-color"},     {"GtkWidget", "secondary-cursor-color"},
        {"GtkWidget", "link-color"},       {"GtkWidget", "visited-link-color"},
        {"GtkTreeView", "even-row-color"}, {"GtkTreeView", "odd-row-color"},
    };
    for (const auto& op : kOwned) {
        if (!is_a(t.cls, op[0])) continue;
        for (const std::string& cls : hier) {  // derived first
            auto it = out.properties.find(cls + "::" + op[1]);
            if (it == out.properties.end()) continue;
            if (cls != op[0]) out.properties[std::string(op[0]) + "::" + op[1]] = it->second;
            break;
        }
    }
    return out;
}

std::optional<std::string> find_theme_rc(const Context& ctx, const std::string& name, std::string& dir) {
    std::vector<std::string> dirs;
    dirs.push_back(path_join(ctx.data_home(), "themes/" + name));
    dirs.push_back(path_join(ctx.home(), ".themes/" + name));
    for (const std::string& d : ctx.data_dirs()) dirs.push_back(path_join(d, "themes/" + name));
    for (const std::string& d : dirs) {
        const std::string p = d + "/gtk-2.0/gtkrc";
        if (file_exists(p)) {
            dir = d;
            return p;
        }
    }
    return std::nullopt;
}

}  // namespace

std::optional<Gtk2ThemeData> read_gtk2(Context& ctx) {
    // Default rc files: GTK2_RC_FILES, or the system file and ~/.gtkrc-2.0.
    std::vector<std::string> defaults;
    if (auto rc = ctx.env("GTK2_RC_FILES")) {
        for (const std::string& f : split(*rc, ':'))
            if (!f.empty()) defaults.push_back(f);
    } else {
        defaults.push_back("/usr/local/etc/gtk-2.0/gtkrc");
        defaults.push_back(path_join(ctx.home(), ".gtkrc-2.0"));
    }

    std::map<std::string, std::string> cache;
    std::vector<std::string> rc_files;

    // GTK2's order (gtk_rc_reparse_all_for_settings): the default files first (priority
    // "rc"), then the theme gtkrc named in them (priority "theme"). Priorities decide the
    // style bindings (§8.4); the order decides the color scheme and, because styles are
    // resolved while parsing, which scheme values each style sees (F2).
    State st;
    Parser p(ctx, st, cache, rc_files);
    for (const std::string& f : defaults) p.parse_file(f, kPrioRc, 0);

    Gtk2ThemeData d;
    d.theme_name = st.settings.theme_name;
    std::string theme_rc;
    if (!d.theme_name.empty()) {
        if (auto rc = find_theme_rc(ctx, d.theme_name, d.theme_dir)) theme_rc = *rc;
        else ctx.note("gtk2: theme " + d.theme_name + " has no gtk-2.0/gtkrc");
    }
    if (theme_rc.empty() && cache.empty()) return std::nullopt;  // nothing at all
    if (!theme_rc.empty()) p.parse_file(theme_rc, kPrioTheme, 0);
    d.rc_files = rc_files;
    d.found = !theme_rc.empty();

    for (const auto& kv : st.settings.scheme) d.symbolic.push_back(kv);
    for (const std::string& name : st.style_order) {
        const RawStyle& rs = st.styles.at(name);
        Gtk2Style s;
        s.name = name;
        s.parent = rs.parent;
        for (int k = 0; k < 4; ++k)
            for (int stt = 0; stt < 5; ++stt)
                if (rs.colors[k][stt]) s.colors[k][stt] = rs.colors[k][stt]->first;
        for (const auto& kv : rs.properties) s.properties[kv.first] = kv.second.first;
        for (const auto& kv : rs.symbolic) s.symbolic[kv.first] = kv.second.first;
        d.styles[name] = std::move(s);
    }
    d.bindings = st.bindings;
    for (const Target& t : kTargets) d.class_styles[t.key] = merge_for(t, d);
    return d;
}

}  // namespace detail
}  // namespace desktop_theme
