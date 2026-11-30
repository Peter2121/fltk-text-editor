// SPDX-License-Identifier: MIT
// GTK3 reader (THEMING_PLAN.md §7): theme resolution, CSS reading, defines,
// rules and the selector matcher queries.

#include "css.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>

namespace desktop_theme {
namespace detail {

// Compiled data used by the matcher; shared by copies of Gtk3ThemeData.
struct CssIndex {
    struct Decl {
        std::size_t rule = 0;  // index into Gtk3ThemeData::rules (not for Keyword)
        std::shared_ptr<const css::Selector> sel;
        int priority = 0;
        std::size_t order = 0;
        // Current: depends on currentColor (`expr`, evaluated per widget).
        // ImageOther: an image of unknown color (url(), -gtk-scaled(), …).
        // Keyword: a border / outline style or width (`keyword`).
        enum class Kind { Color, Current, Unresolved, ImageNone, ImageOther, Gradient, Keyword } kind = Kind::Color;
        std::optional<Rgba> value;
        css::ExprPtr expr;
        std::string keyword;
    };
    std::map<std::string, std::vector<Decl>> by_property;
    std::map<std::string, std::size_t> define_winner;  // name → index into defines
    std::map<std::string, Rgbd> define_values;        // resolved winners, full precision
};

namespace {

using css::Statement;

struct Item {
    Statement st;
    std::string file;
    int priority = 0;
};

const char kResourcePrefix[] = "resource:///org/gtk/libgtk/theme/";

// GTK's built-in themes and their variants (resource gtk[-variant].css): Adwaita,
// Adwaita:dark, HighContrast and HighContrastInverse (a theme of its own).
bool builtin_variant_ok(const std::string& name, const std::string& variant) {
    if (variant.empty()) return true;
    return name == "Adwaita" && variant == "dark";
}

std::string table_name(const std::string& name, const std::string& variant) {
    // HighContrastInverse/gtk.css imports HighContrast/gtk-contained-inverse.css.
    if (name == "HighContrast" && variant == "inverse") return "HighContrastInverse";
    return variant.empty() ? name : name + ":" + variant;
}

// _gtk_css_find_theme: <dir>/<name>/gtk-3.<minor>/gtk[-variant].css, minor 24, 22, … 0.
std::optional<std::string> find_theme_css(const Context& ctx, const std::string& name, const std::string& variant,
                                          std::string& theme_dir) {
    std::vector<std::string> dirs;
    dirs.push_back(path_join(ctx.data_home(), "themes/" + name));
    dirs.push_back(path_join(ctx.home(), ".themes/" + name));
    for (const std::string& d : ctx.data_dirs()) dirs.push_back(path_join(d, "themes/" + name));
    const std::string file = variant.empty() ? "gtk.css" : "gtk-" + variant + ".css";
    for (const std::string& dir : dirs) {
        for (int minor = 24; minor >= 0; minor -= 2) {
            const std::string p = dir + "/gtk-3." + std::to_string(minor) + "/" + file;
            if (file_exists(p)) {
                theme_dir = dir;
                return p;
            }
        }
    }
    return std::nullopt;
}

class Reader {
public:
    Reader(Context& ctx, Gtk3ThemeData& d) : ctx_(ctx), d_(d) {}

    void read(const std::string& path, int priority, int depth) {
        if (depth > ctx_.options.max_include_depth) {
            ctx_.warn("gtk3: @import nested too deeply at " + path);
            return;
        }
        if (!seen_.insert(path).second) return;
        std::string text;
        if (!ctx_.read_file(path, text)) {
            ctx_.warn("gtk3: cannot read " + path);
            return;
        }
        d_.css_files.push_back(path);
        for (Statement& st : css::parse_stylesheet(text)) {
            if (st.kind == Statement::Kind::Import) {
                import(st.text, path, st.line, priority, depth);
                continue;
            }
            items.push_back(Item{std::move(st), path, priority});
        }
    }

    std::vector<Item> items;

private:
    void import(std::string url, const std::string& from, int line, int priority, int depth) {
        if (url.rfind(kResourcePrefix, 0) == 0) {
            // e.g. resource:///org/gtk/libgtk/theme/Adwaita/gtk-contained-dark.css
            const std::string rest = url.substr(sizeof(kResourcePrefix) - 1);
            const auto slash = rest.find('/');
            const std::string name = rest.substr(0, slash);
            std::string file = slash == std::string::npos ? "" : rest.substr(slash + 1);
            std::string variant;
            for (const char* prefix : {"gtk-contained-", "gtk-"})
                if (file.rfind(prefix, 0) == 0 && file.size() > 4 && file.compare(file.size() - 4, 4, ".css") == 0) {
                    variant = file.substr(std::string(prefix).size(), file.size() - std::string(prefix).size() - 4);
                    break;
                }
            if (variant == "contained") variant.clear();
            if (is_gtk3_builtin_theme(name)) {
                d_.builtin = true;
                d_.builtin_table = table_name(name, variant);
                ctx_.note("gtk3: " + from + ":" + std::to_string(line) + " imports GTK's built-in theme " +
                          d_.builtin_table + " (fixed table)");
            } else {
                ctx_.warn("gtk3: unsupported resource import " + url + " at " + from + ":" + std::to_string(line));
            }
            return;
        }
        if (url.rfind("file://", 0) == 0) url = url.substr(7);
        read(path_join(dir_name(from), url), priority, depth + 1);
    }

    Context& ctx_;
    Gtk3ThemeData& d_;
    std::set<std::string> seen_;
};

std::string collapse_ws(std::string_view s) {
    std::string out;
    bool space = false;
    for (char c : s) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            space = true;
            continue;
        }
        if (space && !out.empty()) out += ' ';
        space = false;
        out += c;
    }
    return out;
}

bool is_keyword(const std::string& v) {
    const std::string l = lower(trim(v));
    return l == "inherit" || l == "initial" || l == "unset";
}

const std::set<std::string> kPlainColorProps = {
    "color", "background-color", "border-top-color", "border-right-color", "border-bottom-color",
    "border-left-color", "outline-color", "caret-color", "-gtk-secondary-caret-color", "text-decoration-color"};

class Builder {
public:
    Builder(Context& ctx, Gtk3ThemeData& d, CssIndex& idx) : ctx_(ctx), d_(d), idx_(idx) {}

    void build(const std::vector<Item>& items) {
        // Defines: record all, then resolve each lazily with a cycle guard.
        for (const Item& it : items) {
            if (it.st.kind != Statement::Kind::DefineColor) continue;
            Gtk3Define def;
            def.name = it.st.text;
            def.text = it.st.value;
            def.file = it.file;
            def.line = it.st.line;
            def.priority = it.priority;
            d_.defines.push_back(def);
            define_expr_.push_back(css::parse_color(def.text));
            const std::size_t i = d_.defines.size() - 1;
            auto w = idx_.define_winner.find(def.name);
            if (w == idx_.define_winner.end() || d_.defines[w->second].priority <= def.priority)
                idx_.define_winner[def.name] = i;
        }
        for (std::size_t i = 0; i < d_.defines.size(); ++i) {
            const css::Value v = css::evaluate(define_expr_[i], lookup());
            if (v.ok) d_.defines[i].value = to_rgba(v.color);
            else unresolved(d_.defines[i].file, d_.defines[i].line, "@define-color " + d_.defines[i].name,
                            d_.defines[i].text);
        }
        for (const auto& w : idx_.define_winner)
            if (auto c = resolve_define(w.first)) idx_.define_values[w.first] = *c;
        // Rules.
        std::size_t order = 0;
        for (const Item& it : items) {
            if (it.st.kind != Statement::Kind::Rule) continue;
            std::vector<std::shared_ptr<const css::Selector>> sels;
            for (const std::string& s : css::split_top(it.st.text, ',')) {
                if (s.empty()) continue;
                sels.push_back(std::make_shared<const css::Selector>(css::parse_selector(collapse_ws(s))));
            }
            for (const css::Declaration& decl : it.st.decls) {
                ++order;
                record(it, decl, sels, order);
            }
        }
        if (unresolved_count_ > kMaxWarnings)
            ctx_.warn("gtk3: " + std::to_string(unresolved_count_ - kMaxWarnings) +
                      " more unresolved color values not listed");
    }

private:
    static constexpr int kMaxWarnings = 40;

    css::DefineLookup lookup() {
        return [this](const std::string& name) { return resolve_define(name); };
    }

    std::optional<Rgbd> resolve_define(const std::string& name) {
        auto m = memo_.find(name);
        if (m != memo_.end()) return m->second;
        auto w = idx_.define_winner.find(name);
        if (w == idx_.define_winner.end()) return std::nullopt;
        if (!visiting_.insert(name).second) {
            ctx_.warn("gtk3: @define-color reference cycle through @" + name);
            return std::nullopt;
        }
        const css::Value v = css::evaluate(define_expr_[w->second], lookup());
        visiting_.erase(name);
        std::optional<Rgbd> r = v.ok ? std::optional<Rgbd>(v.color) : std::nullopt;
        memo_[name] = r;
        return r;
    }

    void unresolved(const std::string& file, int line, const std::string& what, const std::string& text) {
        if (++unresolved_count_ <= kMaxWarnings)
            ctx_.warn("gtk3: unresolved color at " + file + ":" + std::to_string(line) + ": " + what + ": " + text);
    }

    void add(const Item& it, const css::Declaration& decl, const std::vector<std::shared_ptr<const css::Selector>>& sels,
             std::size_t order, const std::string& prop, const std::string& text, CssIndex::Decl::Kind kind,
             std::optional<Rgba> value, std::vector<std::optional<Rgba>> stops = {}, css::ExprPtr expr = nullptr) {
        for (const auto& sel : sels) {
            Gtk3Decl g;
            g.selector = sel->text;
            g.property = prop;
            g.text = text;
            g.value = value;
            g.stops = stops;
            g.none = kind == CssIndex::Decl::Kind::ImageNone;
            g.current = kind == CssIndex::Decl::Kind::Current;
            g.file = it.file;
            g.line = decl.line;
            g.priority = it.priority;
            d_.rules.push_back(std::move(g));
            CssIndex::Decl x;
            x.rule = d_.rules.size() - 1;
            x.sel = sel;
            x.priority = it.priority;
            x.order = order;
            x.kind = kind;
            x.value = value;
            x.expr = expr;
            idx_.by_property[prop].push_back(std::move(x));
        }
    }

    // A border / outline style or width: used by the matcher only (not a color).
    void add_keyword(const Item& it, const std::vector<std::shared_ptr<const css::Selector>>& sels,
                     std::size_t order, const std::string& prop, const std::string& keyword) {
        for (const auto& sel : sels) {
            CssIndex::Decl x;
            x.rule = static_cast<std::size_t>(-1);
            x.sel = sel;
            x.priority = it.priority;
            x.order = order;
            x.kind = CssIndex::Decl::Kind::Keyword;
            x.keyword = lower(trim(keyword));
            idx_.by_property[prop].push_back(std::move(x));
        }
    }

    struct Evaluated {
        CssIndex::Decl::Kind kind;
        std::optional<Rgba> value;
        css::ExprPtr expr;  // Current only
    };

    // A color expression → (kind, value).
    Evaluated eval_color(const std::string& text, const Item& it, const css::Declaration& decl) {
        const css::ExprPtr e = css::parse_color(text);
        const css::Value v = css::evaluate(e, lookup());
        if (v.current) return {CssIndex::Decl::Kind::Current, std::nullopt, e};
        if (v.ok) return {CssIndex::Decl::Kind::Color, to_rgba(v.color), nullptr};
        unresolved(it.file, decl.line, decl.property, text);
        return {CssIndex::Decl::Kind::Unresolved, std::nullopt, nullptr};
    }

    void add_color(const Item& it, const css::Declaration& decl,
                   const std::vector<std::shared_ptr<const css::Selector>>& sels, std::size_t order,
                   const std::string& prop, const std::string& text, const Evaluated& e) {
        add(it, decl, sels, order, prop, text, e.kind, e.value, {}, e.expr);
    }

    static bool is_border_style(const std::string& tok) {
        static const std::set<std::string> k = {"none",   "hidden", "solid", "dashed", "dotted",
                                                "double", "groove", "ridge", "inset",  "outset"};
        return k.count(lower(tok)) != 0;
    }

    // CSS 1–4 value lists: which value applies to side 0…3 (top, right, bottom, left).
    static std::size_t side_value(std::size_t n, std::size_t side) {
        static const std::size_t m[4][4] = {{0, 0, 0, 0}, {0, 1, 0, 1}, {0, 1, 2, 1}, {0, 1, 2, 3}};
        return m[std::min<std::size_t>(n, 4) - 1][side];
    }

    // First top-level token that is a color expression.
    std::optional<std::string> color_token(const std::string& value) {
        for (const std::string& tok : css::split_top(value, ' '))
            if (css::parse_color(tok)) return tok;
        return std::nullopt;
    }

    void record(const Item& it, const css::Declaration& decl,
                const std::vector<std::shared_ptr<const css::Selector>>& sels, std::size_t order) {
        const std::string& p = decl.property;
        const std::string& v = decl.value;
        if (is_keyword(v)) return;  // inherit / initial / unset: treated as "not set"
        static const char* const kSides[] = {"top", "right", "bottom", "left"};
        if (kPlainColorProps.count(p)) {
            add_color(it, decl, sels, order, p, v, eval_color(v, it, decl));
            return;
        }
        // Borders are kept as per-side longhands (border-top-color, …), outlines as
        // outline-*; styles and widths too, so the matcher knows what is drawn.
        if (p == "border-color" || p == "border-style" || p == "border-width") {  // 1–4 values
            const auto toks = css::split_top(v, ' ');
            if (toks.empty()) return;
            const std::string what = p.substr(7);  // color / style / width
            std::vector<Evaluated> colors;
            if (what == "color")
                for (std::size_t k = 0; k < toks.size() && k < 4; ++k) colors.push_back(eval_color(toks[k], it, decl));
            for (std::size_t side = 0; side < 4; ++side) {
                const std::size_t k = side_value(toks.size(), side);
                const std::string prop = std::string("border-") + kSides[side] + "-" + what;
                if (what == "color") add_color(it, decl, sels, order, prop, v, colors[k]);
                else add_keyword(it, sels, order, prop, toks[k]);
            }
            return;
        }
        for (const char* side : kSides) {
            const std::string b = std::string("border-") + side;
            if (p == b + "-style" || p == b + "-width") {
                add_keyword(it, sels, order, p, v);
                return;
            }
        }
        if (p == "outline-style" || p == "outline-width") {
            add_keyword(it, sels, order, p, v);
            return;
        }
        if (p == "border-image" || p == "border-image-source") {
            // A border image is painted instead of the border colors. Only whether
            // there is one matters: "none" or "image".
            const std::string first = css::split_top(v, ' ').empty() ? "" : lower(css::split_top(v, ' ')[0]);
            add_keyword(it, sels, order, "border-image-source", first == "none" ? "none" : "image");
            return;
        }
        if (p == "border" || p == "border-top" || p == "border-right" || p == "border-bottom" ||
            p == "border-left" || p == "outline") {
            // Width, style and color in any order; the omitted ones are reset to their
            // initial values (0, none, currentColor), as GTK's shorthand parser does.
            std::string width = "0", style = "none", color = "currentColor";
            for (const std::string& tok : css::split_top(v, ' ')) {
                if (is_border_style(tok)) style = tok;
                else if (css::parse_color(tok)) color = tok;
                else width = tok;
            }
            std::vector<std::string> prefixes;
            if (p == "border") {
                for (const char* side : kSides) prefixes.push_back(std::string("border-") + side);
            } else {
                prefixes.push_back(p);
            }
            const Evaluated c = eval_color(color, it, decl);
            for (const std::string& pre : prefixes) {
                add_color(it, decl, sels, order, pre + "-color", v, c);
                add_keyword(it, sels, order, pre + "-style", style);
                add_keyword(it, sels, order, pre + "-width", width);
            }
            return;
        }
        if (p == "background-image") {
            image(it, decl, sels, order, v);
            return;
        }
        if (p == "background") {  // shorthand: image from the first layer, color from the last
            const auto layers = css::split_top(v, ',');
            std::string img = "none";
            for (const std::string& tok : css::split_top(layers.front(), ' ')) {
                const std::string l = lower(tok);
                if (l.find("gradient(") != std::string::npos || l.rfind("url(", 0) == 0 ||
                    l.rfind("-gtk-", 0) == 0 || l.rfind("image(", 0) == 0) {
                    img = tok;
                    break;
                }
            }
            image(it, decl, sels, order, img);
            const auto tok = color_token(layers.back());
            if (tok) {
                add_color(it, decl, sels, order, "background-color", v, eval_color(*tok, it, decl));
            } else {  // the shorthand resets background-color to transparent
                add(it, decl, sels, order, "background-color", v, CssIndex::Decl::Kind::Color, Rgba(0, 0, 0, 0));
            }
            return;
        }
        if (p == "box-shadow" || p == "text-shadow" || p == "-gtk-icon-shadow") {
            const auto layers = css::split_top(v, ',');
            for (std::size_t i = 0; i < layers.size(); ++i) {
                const auto tok = color_token(layers[i]);
                if (!tok) continue;
                add_color(it, decl, sels, order, p + "[" + std::to_string(i) + "]", layers[i],
                          eval_color(*tok, it, decl));
            }
        }
    }

    void image(const Item& it, const css::Declaration& decl,
               const std::vector<std::shared_ptr<const css::Selector>>& sels, std::size_t order, const std::string& v) {
        css::Gradient g;
        switch (css::parse_image(v, g)) {
        case css::ImageKind::None:
            add(it, decl, sels, order, "background-image", v, CssIndex::Decl::Kind::ImageNone, std::nullopt);
            return;
        case css::ImageKind::Other:
            add(it, decl, sels, order, "background-image", v, CssIndex::Decl::Kind::ImageOther, std::nullopt);
            return;
        case css::ImageKind::Gradient: {
            std::vector<std::optional<Rgba>> stops;
            const auto mid = css::gradient_midpoint(g, lookup(), &stops);
            if (!mid) unresolved(it.file, decl.line, "background-image", v);
            add(it, decl, sels, order, "background-image", v,
                mid ? CssIndex::Decl::Kind::Gradient : CssIndex::Decl::Kind::Unresolved,
                mid ? std::optional<Rgba>(to_rgba(*mid)) : std::nullopt, stops);
            return;
        }
        }
    }

    Context& ctx_;
    Gtk3ThemeData& d_;
    CssIndex& idx_;
    std::vector<css::ExprPtr> define_expr_;
    std::map<std::string, std::optional<Rgbd>> memo_;
    std::set<std::string> visiting_;
    int unresolved_count_ = 0;
};

}  // namespace

int overlay_user_css(Gtk3ThemeData& d);  // below (F4)

std::optional<Gtk3ThemeData> read_gtk3(Context& ctx) {
    Gtk3ThemeData d;
    std::string name, variant;
    if (auto gt = ctx.env("GTK_THEME")) {
        const auto colon = gt->find(':');
        name = gt->substr(0, colon);
        if (colon != std::string::npos) variant = gt->substr(colon + 1);
        ctx.note("gtk3: theme from GTK_THEME=" + *gt);
    } else {
        // settings.ini: system dirs (least important first), then the user file.
        std::vector<std::string> files;
        const auto cdirs = ctx.config_dirs();
        for (auto it = cdirs.rbegin(); it != cdirs.rend(); ++it) files.push_back(path_join(*it, "gtk-3.0/settings.ini"));
        files.push_back(path_join(ctx.config_home(), "gtk-3.0/settings.ini"));
        bool dark = false;
        for (const std::string& f : files) {
            std::string text;
            if (!file_exists(f) || !ctx.read_file(f, text)) continue;
            const IniFile ini = parse_ini(text);
            if (auto v = ini.raw("Settings", "gtk-theme-name")) name = keyfile_string(*v);
            if (auto v = ini.raw("Settings", "gtk-application-prefer-dark-theme")) dark = keyfile_bool(*v, dark);
        }
        if (dark) variant = "dark";
    }
    // No configured theme: GTK would show Adwaita, but for the palette that only
    // counts in forced GTK modes (the loader's fallback), not as "found" (§4.2).
    const bool configured = !name.empty();
    if (!configured) {
        name = "Adwaita";
        ctx.note("gtk3: no theme configured (GTK_THEME / settings.ini)");
    }
    d.theme_name = name;
    d.variant = variant;

    // gtk_css_provider_load_named: built-in resource first, then the theme
    // directories; on failure retry without the variant, then fall back to Adwaita.
    std::string entry;
    for (;;) {
        if (is_gtk3_builtin_theme(name) && builtin_variant_ok(name, variant)) {
            d.builtin = true;
            d.builtin_table = table_name(name, variant);
            break;
        }
        std::string dir;
        if (auto css = find_theme_css(ctx, name, variant, dir)) {
            entry = *css;
            d.theme_dir = dir;
            break;
        }
        if (!variant.empty()) {
            ctx.note("gtk3: no '" + variant + "' variant of " + name + ", using " + name);
            variant.clear();
            continue;
        }
        ctx.note("gtk3: theme " + name + " has no gtk.css, GTK falls back to Adwaita");
        name = "Adwaita";
    }
    d.theme_name = name;
    d.variant = variant;

    Reader reader(ctx, d);
    if (!entry.empty()) reader.read(entry, 0, 0);
    const std::string user_css = path_join(ctx.config_home(), "gtk-3.0/gtk.css");
    if (file_exists(user_css)) reader.read(user_css, 1, 0);

    auto idx = std::make_shared<CssIndex>();
    Builder(ctx, d, *idx).build(reader.items);
    d.index = idx;
    // A built-in theme: its defines and widget colors come from the fixed table (§9.4),
    // with the user's gtk.css applied on top (F4, approximate).
    if (d.builtin)
        if (const BuiltinTable* t = builtin_table(d.builtin_table)) {
            fill_gtk3_builtin(*t, d);
            if (const int n = d.user_css_changes = overlay_user_css(d))
                ctx.note("gtk3: the user's gtk.css changes " + std::to_string(n) + " values of the built-in theme " +
                         d.builtin_table + " (applied approximately: only the fixed table's results are known)");
        }
    if (!configured) {
        d.found = false;
    } else if (d.builtin) {
        d.found = builtin_table(d.builtin_table) != nullptr;
        if (!d.found)
            ctx.warn("gtk3: the fixed table for GTK's built-in theme " + d.builtin_table +
                     " has not been generated yet (tools/oracle/gen_builtin.sh, V4)");
    } else {
        d.found = !d.css_files.empty();
    }
    return d;
}

}  // namespace detail

// ---------------------------------------------------------------------------
// Gtk3ThemeData queries

using detail::CssIndex;
using detail::Rgbd;
using detail::to_rgbd;
using detail::to_rgba;
namespace css = detail::css;

std::optional<Rgba> Gtk3ThemeData::color(std::string_view name) const {
    if (index) {  // CSS defines (by priority); built-in table defines are not indexed
        auto w = index->define_winner.find(std::string(name));
        if (w != index->define_winner.end()) return defines[w->second].value;
    }
    std::optional<Rgba> v;
    for (const auto& d : defines)
        if (d.name == name) v = d.value;
    return v;
}

std::optional<Rgba> Gtk3ThemeData::rule_color(std::string_view selector, std::string_view property) const {
    const std::string sel = detail::collapse_ws(selector);
    const Gtk3Decl* best = nullptr;
    for (const auto& r : rules)
        if (r.selector == sel && r.property == property && (!best || r.priority >= best->priority)) best = &r;
    return best ? best->value : std::nullopt;
}

namespace {

using Decl = CssIndex::Decl;

bool better(const Decl& a, const Decl& b) {  // is a more important than b?
    if (a.priority != b.priority) return a.priority > b.priority;
    const auto& sa = *a.sel;
    const auto& sb = *b.sel;
    if (sa.spec_ids != sb.spec_ids) return sa.spec_ids > sb.spec_ids;
    if (sa.spec_classes != sb.spec_classes) return sa.spec_classes > sb.spec_classes;
    if (sa.spec_elements != sb.spec_elements) return sa.spec_elements > sb.spec_elements;
    return a.order > b.order;
}

class Matcher {
public:
    // min_priority: only declarations of at least that priority take part (F4 uses the
    // user's gtk.css alone).
    Matcher(const Gtk3ThemeData& d, const std::vector<css::Node>& path, int min_priority = 0)
        : d_(d), path_(path), min_priority_(min_priority) {}

    // The winning declaration for `prop` on node i (unresolved values never win).
    const Decl* cascade(const std::string& prop, std::size_t i) const {
        auto it = d_.index->by_property.find(prop);
        if (it == d_.index->by_property.end()) return nullptr;
        const Decl* best = nullptr;
        for (const Decl& x : it->second) {
            if (x.kind == Decl::Kind::Unresolved || x.priority < min_priority_) continue;
            if (best && !better(x, *best)) continue;
            if (css::matches(*x.sel, path_, i)) best = &x;
        }
        return best;
    }

    // `color` is inherited; its initial value (no rule up to the root) is white.
    Gtk3ThemeData::Computed color(std::size_t i) const { return color_at(i, i); }

    Gtk3ThemeData::Computed background(std::size_t i) const {
        const Decl* img = cascade("background-image", i);
        const Decl* col = cascade("background-color", i);
        // The node's own layers: background-color, with the image painted over it.
        Gtk3ThemeData::Computed own;
        if (col && col->kind == Decl::Kind::Color) {
            own = {col->value, from(*col, i, i)};
        } else if (col && col->kind == Decl::Kind::Current) {
            own = with_current(*col, color(i), from(*col, i, i));
        }
        if (own.value && own.value->a == 0) own = {};
        if (img && img->kind == Decl::Kind::Gradient) {
            const Gtk3ThemeData::Computed image{img->value, from(*img, i, i)};
            if (own.value && image.value && image.value->a < 255)
                own = {flatten(*image.value, *own.value), image.from + " over " + own.from};
            else
                own = image;
        }
        if (own.value && own.value->a == 255) return own;
        // Only an image of unknown color is painted here: the color is unknown, and
        // the parent's background does not show through. Leave it unresolved.
        if (img && img->kind == Decl::Kind::ImageOther) return {};
        if (i == 0) return own.value && own.value->a > 0 ? own : Gtk3ThemeData::Computed{};
        const Gtk3ThemeData::Computed parent = background(i - 1);
        if (!own.value || own.value->a == 0) return parent;
        if (!parent.value) return own;
        return {flatten(*own.value, *parent.value), own.from + " over " + parent.from};
    }

    // Other color properties: not inherited; the initial value is currentColor
    // (border-*-color, outline-color, caret-color, …), none for shadows.
    Gtk3ThemeData::Computed plain(const std::string& prop, std::size_t i) const {
        const Decl* x = cascade(prop, i);
        if (!x) {
            if (prop.find('[') != std::string::npos) return {};
            auto c = color(i);
            if (c.value) c.from = "initial value currentColor = " + c.from;
            return c;
        }
        if (x->kind == Decl::Kind::Current) return with_current(*x, color(i), from(*x, i, i));
        return {x->value, from(*x, i, i)};
    }

    // A style or width keyword, or `initial` when no rule sets it.
    std::string keyword(const std::string& prop, std::size_t i, const char* initial) const {
        const Decl* x = cascade(prop, i);
        return x && x->kind == Decl::Kind::Keyword ? x->keyword : initial;
    }

    // Evaluates a declaration that uses currentColor.
    Gtk3ThemeData::Computed with_current(const Decl& x, const Gtk3ThemeData::Computed& current,
                                         const std::string& where) const {
        if (!current.value) return {};
        const Rgbd cur = to_rgbd(*current.value);
        const css::Value v = css::evaluate(x.expr, define_lookup(), &cur);
        if (!v.ok) return {};
        return {to_rgba(v.color), where + " (currentColor = " + to_hex(*current.value) + ")", current.initial};
    }

    std::string from(const Decl& x, std::size_t node, std::size_t target) const {
        const Gtk3Decl& r = d_.rules[x.rule];
        std::string s = r.selector + " { " + r.property + " } @ " + r.file + ":" + std::to_string(r.line);
        if (node != target) s += " (inherited from " + path_[node].element + ")";
        return s;
    }

private:
    Gtk3ThemeData::Computed color_at(std::size_t n, std::size_t target) const {
        const Decl* x = cascade("color", n);
        if (x && x->kind == Decl::Kind::Color) return {x->value, from(*x, n, target)};
        // Not set here (or currentColor, which on `color` means the parent's color).
        Gtk3ThemeData::Computed parent =
            n ? color_at(n - 1, target) : Gtk3ThemeData::Computed{Rgba(255, 255, 255), "initial value (white)", true};
        if (x && x->kind == Decl::Kind::Current) return with_current(*x, parent, from(*x, n, target));
        return parent;
    }

    css::DefineLookup define_lookup() const {
        return [this](const std::string& name) -> std::optional<Rgbd> {
            auto it = d_.index->define_values.find(name);
            if (it == d_.index->define_values.end()) return std::nullopt;
            return it->second;
        };
    }

    const Gtk3ThemeData& d_;
    const std::vector<css::Node>& path_;
    int min_priority_ = 0;
};

// A border / outline width > 0 (lengths, thin / medium / thick, calc(): drawn).
bool positive_width(const std::string& w) {
    const char* b = w.c_str();
    char* e = nullptr;
    const double v = std::strtod(b, &e);
    if (e != b) return v > 0;
    return true;
}

using Computed = Gtk3ThemeData::Computed;

// F4: the user's gtk.css over a built-in theme (§7.3). The theme's rules are not
// known, only GTK's results in the fixed table. The table also holds, for every node
// of every palette widget path, the evidence GTK gave (gtk3_oracle):
//   own-color             the color a theme rule sets on that node (unset: inherited)
//   own-background-color  what the node alone paints (unset: transparent)
// With it the overlay follows GTK's cascade: the user's rules have the higher priority,
// so a user rule on a node wins there; otherwise the theme's own value on that node
// does; otherwise the value comes from the outer node (`color` is inherited, a
// transparent background shows the outer node's). Where the table has no evidence, its
// value is kept. Approximate where the user sets only a background-color under a
// theme image, or the theme's own value depends on currentColor.
using TableLookup = std::function<std::optional<Computed>(const std::string& desc, const std::string& prop)>;

class Overlay {
public:
    Overlay(const Gtk3ThemeData& d, const std::vector<css::Node>& path, std::vector<std::string> parts,
            TableLookup table)
        : m_(d, path, kUserPriority), parts_(std::move(parts)), table_(std::move(table)) {}

    Computed get(const std::string& prop) const {
        const std::size_t t = parts_.size() - 1;
        if (prop == "color") {
            if (auto u = user_color(t)) return mark(*u);
            return table_or_unset(t, prop);
        }
        if (prop == "background-color") {
            if (auto u = user_background(t)) return mark(*u);
            return table_or_unset(t, prop);
        }
        if (prop == "border-color" || prop == "outline-color") return border(t, prop == "border-color");
        if (prop == "own-color") {  // the evidence keys themselves (with the user's rules)
            if (m_.cascade("color", t))
                if (auto u = user_color(t)) return mark(*u);
            return table_or_unset(t, prop);
        }
        if (prop == "own-background-color") {
            if (!user_sets_background(t)) return table_or_unset(t, prop);
            bool known = true;
            const auto own = own_layer(t, known);
            if (!known) return table_or_unset(t, prop);
            return own ? mark(*own) : mark({std::nullopt, "transparent (user gtk.css)"});
        }
        const Decl* x = m_.cascade(prop, t);
        return x ? mark(value_of(x, t)) : table_or_unset(t, prop);
    }

private:
    static constexpr int kUserPriority = 1;  // read_gtk3 reads the user's gtk.css with priority 1

    std::string prefix(std::size_t k) const {
        std::string out;
        for (std::size_t i = 0; i <= k; ++i) out += (i ? " > " : "") + parts_[i];
        return out;
    }
    std::optional<Computed> table(std::size_t k, const std::string& prop) const { return table_(prefix(k), prop); }
    Computed table_or_unset(std::size_t k, const std::string& prop) const {
        auto v = table(k, prop);
        return v ? *v : Computed{std::nullopt, "not in the built-in theme's fixed table"};
    }
    static Computed mark(Computed c) {
        static const std::string tag = "user gtk.css over the built-in theme (approximate): ";
        if (c.from.rfind(tag, 0) != 0) c.from = tag + c.from;
        c.initial = false;
        return c;
    }

    // The color at node n when a user rule decides it; nullopt when the table's stands.
    std::optional<Computed> user_color(std::size_t n) const {
        for (std::size_t j = n + 1; j-- > 0;) {
            if (const Decl* x = m_.cascade("color", j)) {
                if (x->kind == Decl::Kind::Color) return Computed{x->value, m_.from(*x, j, n)};
                if (x->kind != Decl::Kind::Current) return std::nullopt;
                // currentColor on `color`: the parent's color (GTK's initial white at the root)
                const Computed parent = j ? color_value(j - 1) : Computed{Rgba(255, 255, 255), "initial value"};
                return m_.with_current(*x, parent, m_.from(*x, j, n));
            }
            const auto own = table(j, "own-color");
            if (!own || own->value) return std::nullopt;  // no evidence, or the theme sets it here
        }
        return std::nullopt;
    }
    Computed color_value(std::size_t n) const {
        if (auto u = user_color(n)) return *u;
        if (auto t = table(n, "color")) return *t;
        // Not in the table: the theme's own color on this node, else the parent's.
        if (auto own = table(n, "own-color")) {
            if (own->value) return *own;
            if (n) return color_value(n - 1);
        }
        return {};
    }
    Computed value_of(const Decl* x, std::size_t n) const {
        if (x->kind == Decl::Kind::Current) return m_.with_current(*x, color_value(n), m_.from(*x, n, n));
        return {x->value, m_.from(*x, n, n)};
    }

    bool user_sets_background(std::size_t j) const {
        return m_.cascade("background-color", j) || m_.cascade("background-image", j);
    }
    // The painted background at node n when a user rule changes it; nullopt otherwise.
    std::optional<Computed> user_background(std::size_t n) const {
        for (std::size_t j = 0; j <= n; ++j)
            if (user_sets_background(j)) return painted(n);
        return std::nullopt;
    }
    // Node n's own layer: the user's, else the theme's (own-background-color).
    std::optional<Computed> own_layer(std::size_t n, bool& known) const {
        known = true;
        if (user_sets_background(n)) {
            const Decl* img = m_.cascade("background-image", n);
            const Decl* col = m_.cascade("background-color", n);
            if (img && img->kind == Decl::Kind::ImageOther) {
                known = false;  // an image of unknown color
                return std::nullopt;
            }
            Computed own;
            if (col && (col->kind == Decl::Kind::Color || col->kind == Decl::Kind::Current)) own = value_of(col, n);
            if (own.value && own.value->a == 0) own = {};
            if (img && img->kind == Decl::Kind::Gradient) {
                const Computed image{img->value, m_.from(*img, n, n)};
                own = own.value && image.value && image.value->a < 255
                          ? Computed{flatten(*image.value, *own.value), image.from + " over " + own.from}
                          : image;
            }
            if (!own.value || own.value->a == 0) return std::nullopt;
            return own;
        }
        const auto t = table(n, "own-background-color");
        if (!t) {
            known = false;
            return std::nullopt;
        }
        if (!t->value || t->value->a == 0) return std::nullopt;
        return Computed{t->value, "the theme's own background of " + prefix(n)};
    }
    Computed painted(std::size_t n) const {
        bool known = true;
        const auto own = own_layer(n, known);
        if (!known) return table_or_unset(n, "background-color");
        if (own && own->value->a == 255) return *own;
        const Computed under = n ? painted(n - 1) : Computed{};
        if (!own) return under;
        if (!under.value) return *own;
        return {flatten(*own->value, *under.value), own->from + " over " + under.from};
    }

    Computed border(std::size_t n, bool is_border) const {
        const std::string pre = is_border ? "border-top" : "outline";
        const std::string prop = is_border ? "border-color" : "outline-color";
        const Computed tbl = table_or_unset(n, prop);
        const Decl* st = m_.cascade(pre + "-style", n);
        const Decl* wd = m_.cascade(pre + "-width", n);
        const Decl* im = is_border ? m_.cascade("border-image-source", n) : nullptr;
        const Decl* co = m_.cascade(pre + "-color", n);
        if (!st && !wd && !im && !co) return tbl;
        // What the user doesn't set comes from the theme: drawn if the table has a color.
        const std::string style = st ? st->keyword : tbl.value ? "solid" : "none";
        const std::string width = wd ? wd->keyword : tbl.value ? "1" : "0";
        const std::string image = im ? im->keyword : "none";
        if (style == "none" || style == "hidden" || !positive_width(width) || image != "none")
            return mark({std::nullopt, "not drawn (" + pre + "-style: " + style + ", " + pre + "-width: " + width +
                                           (image != "none" ? ", border-image" : "") + ")"});
        if (co) return mark(value_of(co, n));
        if (tbl.value) return tbl;
        Computed c = color_value(n);  // the initial value, currentColor
        if (c.value) c.from = "initial value currentColor = " + c.from;
        return mark(c);
    }

    const Matcher m_;
    std::vector<std::string> parts_;
    TableLookup table_;
};

std::vector<std::string> descriptor_parts(std::string_view desc) {
    std::vector<std::string> parts;
    for (const std::string& p : css::split_top(desc, '>')) parts.push_back(detail::trim(p));
    return parts;
}

TableLookup lookup_in(const std::vector<std::pair<std::string, Computed>>& computed) {
    return [&computed](const std::string& desc, const std::string& prop) -> std::optional<Computed> {
        const std::string key = desc + "|" + prop;
        for (const auto& kv : computed)
            if (kv.first == key) return kv.second;
        return std::nullopt;
    };
}

}  // namespace

namespace detail {

int overlay_user_css(Gtk3ThemeData& d) {
    if (!d.index) return 0;
    bool any = false;
    for (const auto& kv : d.index->by_property)
        for (const Decl& x : kv.second)
            if (x.priority >= 1) any = true;
    if (!any) return 0;
    int changed = 0;
    const std::vector<std::pair<std::string, Computed>> table = d.computed;  // the fixed table
    for (auto& kv : d.computed) {
        const auto bar = kv.first.find('|');
        const std::string desc = kv.first.substr(0, bar), prop = kv.first.substr(bar + 1);
        const auto path = css::parse_descriptor(desc);
        if (!path) continue;
        const Computed v = Overlay(d, *path, descriptor_parts(desc), lookup_in(table)).get(prop);
        if (v.value != kv.second.value || v.from != kv.second.from) {
            kv.second = v;
            ++changed;
        }
    }
    return changed;
}

}  // namespace detail

Gtk3ThemeData::Computed Gtk3ThemeData::widget_color(std::string_view descriptor, std::string_view property) const {
    if (!index) return {};
    const auto path = css::parse_descriptor(descriptor);
    if (!path) return {std::nullopt, "malformed descriptor"};
    if (builtin)  // only the fixed table's widgets are known; the user's gtk.css on top (F4)
        return Overlay(*this, *path, descriptor_parts(descriptor), lookup_in(computed)).get(std::string(property));
    const Matcher m(*this, *path);
    const std::size_t target = path->size() - 1;
    if (property == "color") return m.color(target);
    if (property == "background-color") return m.background(target);
    if (property == "border-color" || property == "outline-color") {
        // Only a border / outline that is drawn has a color (style not none / hidden,
        // width > 0 — GTK computes the width as 0 for those styles —, and for borders
        // no border-image, which GTK paints instead of the colors). Top side for borders.
        const std::string pre = property == "border-color" ? "border-top" : "outline";
        const std::string style = m.keyword(pre + "-style", target, "none");
        const std::string width = m.keyword(pre + "-width", target, "0");
        if (style == "none" || style == "hidden" || !positive_width(width))
            return {std::nullopt, "not drawn (" + pre + "-style: " + style + ", " + pre + "-width: " + width + ")"};
        if (property == "border-color" && m.keyword("border-image-source", target, "none") != "none")
            return {std::nullopt, "not drawn (a border-image is painted instead)"};
        return m.plain(pre + "-color", target);
    }
    return m.plain(std::string(property), target);
}

}  // namespace desktop_theme
