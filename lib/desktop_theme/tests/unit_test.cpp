// SPDX-License-Identifier: MIT
//
// Unit tests for the core library's internal pieces (THEMING_PLAN.md §14, item 4):
// QSettings decoding, QColor strings, GTK color expressions and shade, gradient
// midpoints, the selector parser / matcher, and the color helpers.
//
// Expected QColor values were checked with real Qt 5.15.19 and 6.11.2.

#include "../src/css.h"
#include "../src/internal.h"

#include <cstdio>
#include <string>

using namespace desktop_theme;
using namespace desktop_theme::detail;

namespace {

int g_checks = 0, g_failures = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

std::string hex(const std::optional<Rgba>& c) { return c ? to_hex(*c) : "none"; }

void eq(const std::optional<Rgba>& got, const char* want, const std::string& what) {
    check(hex(got) == want, what + ": expected " + want + ", got " + hex(got));
}

std::optional<Rgba> css_color(const std::string& text) {
    const css::Value v = css::evaluate(css::parse_color(text), [](const std::string& n) -> std::optional<Rgbd> {
        if (n == "bg") return to_rgbd(Rgba(0x20, 0x20, 0x20));
        return std::nullopt;
    });
    return v.ok ? std::optional<Rgba>(to_rgba(v.color)) : std::nullopt;
}

std::optional<Rgba> mid(const std::string& image) {
    css::Gradient g;
    if (css::parse_image(image, g) != css::ImageKind::Gradient) return std::nullopt;
    auto m = css::gradient_midpoint(g, [](const std::string&) { return std::nullopt; }, nullptr);
    return m ? std::optional<Rgba>(to_rgba(*m)) : std::nullopt;
}

bool match(const std::string& selector, const std::string& descriptor) {
    const auto path = css::parse_descriptor(descriptor);
    if (!path) return false;
    return css::matches(css::parse_selector(selector), *path, path->size() - 1);
}

std::string spec(const std::string& selector) {
    const css::Selector s = css::parse_selector(selector);
    return std::to_string(s.spec_ids) + "," + std::to_string(s.spec_classes) + "," + std::to_string(s.spec_elements);
}

void test_qsettings() {
    auto l = qsettings_list("#d1d1d2, #31363b,#ffffff");
    check(l && l->size() == 3 && (*l)[1] == "#31363b" && (*l)[2] == "#ffffff", "qsettings list split/trim");
    l = qsettings_list("\"a, b\", c");
    check(l && l->size() == 2 && (*l)[0] == "a, b" && (*l)[1] == "c", "qsettings quoted comma");
    auto s = qsettings_string("\"~/x/My Scheme.conf\"");
    check(s && *s == "~/x/My Scheme.conf", "qsettings quoted string with space");
    s = qsettings_string("a\\tb\\x41\\\\");
    check(s && *s == "a\tbA\\", "qsettings escapes");
    check(!qsettings_list("@Invalid()"), "qsettings @Invalid()");
    check(!qsettings_list("@ByteArray(\\x1)"), "qsettings @ByteArray");
    s = qsettings_string("@@literal");
    check(s && *s == "@literal", "qsettings @@ escape");
    check(qsettings_bool("true", false) && qsettings_bool("yes", false) && !qsettings_bool("0", true) &&
              !qsettings_bool("False", true) && !qsettings_bool("", true),
          "qsettings bool (QVariant::toBool semantics)");
    check(keyfile_bool("1", false) && !keyfile_bool("false", true) && keyfile_bool("maybe", true), "keyfile bool");
    check(keyfile_string("a\\sb") == "a b", "keyfile escape");
    const IniFile ini = parse_ini("; c\n[G]\nk = v1\nk=v2\nlong=a\\\nb\n[H]\nx=1\n");
    check(ini.raw("G", "k") == std::optional<std::string>("v2"), "ini later duplicate wins");
    check(ini.raw("G", "long") == std::optional<std::string>("ab"), "ini line continuation");
    check(!ini.raw("G", "x") && ini.raw("H", "x"), "ini groups");
}

void test_qcolor() {
    eq(parse_qcolor("#123"), "#112233ff", "qcolor #RGB");
    eq(parse_qcolor("#80ff0000"), "#ff000080", "qcolor #AARRGGBB");
    eq(parse_qcolor("#fff000fff"), "#ff00ffff", "qcolor #RRRGGGBBB");
    eq(parse_qcolor("#0ff00ff00f00"), "#10100fff", "qcolor #RRRRGGGGBBBB (rounding)");
    eq(parse_qcolor("#ffff0000ffff"), "#ff00ffff", "qcolor #RRRRGGGGBBBB");
    eq(parse_qcolor("Light Blue"), "#add8e6ff", "qcolor name with space");
    eq(parse_qcolor("LIGHTBLUE"), "#add8e6ff", "qcolor name upper case");
    eq(parse_qcolor("transparent"), "#00000000", "qcolor transparent");
    eq(parse_qcolor("#12"), "none", "qcolor invalid length 2");
    eq(parse_qcolor("#1234"), "none", "qcolor invalid length 4");
    eq(parse_qcolor("nonsense"), "none", "qcolor invalid name");
    // SVG vs X11/Pango tables.
    eq(svg_named_color("green"), "#008000ff", "svg green");
    eq(x11_named_color("Dark Slate Gray"), "#2f4f4fff", "x11 name with spaces");
}

void test_css_colors() {
    eq(css_color("#fff"), "#ffffffff", "css #rgb");
    eq(css_color("#ffffffff"), "none", "css #rrggbbaa (not a gdk_rgba_parse form)");
    eq(css_color("rgb(10, 20, 30)"), "#0a141eff", "css rgb()");
    eq(css_color("rgba(100%, 0%, 50%, 0.25)"), "#ff008040", "css rgba() percentages");
    eq(css_color("mix(#000000, #ffffff, 0.25)"), "#404040ff", "css mix");
    eq(css_color("alpha(red, 0.5)"), "#ff000080", "css alpha");
    eq(css_color("shade(#3366cc, 1.2)"), "#5081e2ff", "css shade");
    eq(css_color("lighter(#404040)"), "#535353ff", "css lighter = shade 1.3");
    eq(css_color("darker(#404040)"), "#2d2d2dff", "css darker = shade 0.7");
    eq(css_color("shade(@bg, 0.9)"), "#1d1d1dff", "css @ref inside function");
    eq(css_color("@undefined"), "none", "css unresolved ref");
    eq(css_color("1px solid red"), "none", "css not a single color");
    eq(css_color("transparent"), "#00000000", "css transparent");
    const css::Value cur = css::evaluate(css::parse_color("currentColor"), [](const std::string&) { return std::nullopt; });
    check(cur.current && !cur.ok, "css currentColor");
}

void test_gradients() {
    eq(mid("linear-gradient(to bottom, #000000, #ffffff)"), "#808080ff", "gradient 2 stops");
    eq(mid("linear-gradient(#000000, #ff0000, #ffffff)"), "#ff0000ff", "gradient 3 even stops");
    eq(mid("linear-gradient(#000000 0%, #ffffff 25%, #ff0000 100%)"), "#ffaaaaff", "gradient explicit positions");
    eq(mid("linear-gradient(#000000 60%, #ffffff)"), "#000000ff", "gradient midpoint before first stop");
    eq(mid("radial-gradient(circle at center, #000000, #ffffff)"), "#808080ff", "radial gradient shape skipped");
    eq(mid("-gtk-gradient(linear, left top, left bottom, to(#ffffff), from(#000000))"), "#808080ff",
       "-gtk-gradient from/to in any order");
    eq(mid("-gtk-gradient(linear, 0 0, 0 1, color-stop(0, #000000), color-stop(1.0, #ffffff))"), "#808080ff",
       "-gtk-gradient color-stop");
    eq(mid("url(\"a.png\"), linear-gradient(#606060, #404040)"), "#505050ff", "first gradient layer");
    css::Gradient g;
    check(css::parse_image("url(\"a.png\")", g) == css::ImageKind::Other, "image of unknown color");
    check(css::parse_image("none", g) == css::ImageKind::None, "background-image none");
    eq(mid("linear-gradient(#000, @nope)"), "none", "gradient with unresolved stop");
    eq(mid("image(#f6f5f4)"), "#f6f5f4ff", "image(<color>) is a solid color");
    eq(mid("image(rgba(0, 0, 0, 0.5))"), "#00000080", "image(<color>) keeps alpha");
    eq(mid("image(url(\"a.png\"))"), "none", "image(url) is an image of unknown color");
}

void test_selectors() {
    check(spec("menu > menuitem:hover") == "0,1,2", "specificity element/state");
    check(spec(".menu .menuitem:hover") == "0,3,0", "specificity classes");
    check(spec("menu > menuitem:not(:disabled)") == "0,1,2", "specificity :not counts its argument");
    check(spec("*") == "0,0,0", "specificity *");
    check(!css::parse_selector("#name").supported, "#id unsupported");
    check(!css::parse_selector("a + b").supported, "+ unsupported");
    check(!css::parse_selector("a ~ b").supported, "~ unsupported");
    check(!css::parse_selector("menuitem:first-child").supported, ":first-child unsupported");
    check(!css::parse_selector("label::selection").supported, "pseudo-element unsupported");
    check(!css::parse_selector("row:nth-child(odd)").supported, ":nth-child unsupported");
    check(!css::parse_selector("entry[x]").supported, "attribute unsupported");
    check(css::parse_selector("button:prelight").parts[0].states[0] == "hover", "pre-3.20 :prelight = :hover");

    const std::string d = "window.popup > menu > menuitem:hover";
    check(match("menuitem", d), "unmentioned states do not matter");
    check(match("menu menuitem:hover", d), "descendant");
    check(match("window menuitem", d), "descendant over two levels");
    check(match("menu > menuitem", d), "child");
    check(!match("window > menuitem", d), "child must be the direct parent");
    check(!match("menuitem:disabled", d), "missing state");
    check(match("menuitem:not(:disabled)", d), ":not() true");
    check(!match("menuitem:not(:hover)", d), ":not() false");
    check(!match(".menu .menuitem:hover", d), "GTK 3.0-3.18 classes are not on GTK 3.24 nodes (F1)");
    check(!match("GtkMenu GtkMenuItem", d), "GTK 3.0-3.18 type names never match (F1)");
    check(match("menuitem:prelight", d), "deprecated state names still match");
    check(match("menuitem:dir(ltr)", d), ":dir(ltr) is on every node");
    check(!match("menuitem:dir(rtl)", d), ":dir(rtl) is on no node");
    check(!match("menuitem:first-child", d), "unsupported selector never matches");
    check(!match("menu", d), "rightmost part must match the target");
    check(match("*:hover", d), "universal selector with state");
    check(!css::parse_descriptor("menu >"), "malformed descriptor");
}

void test_color_helpers() {
    eq(flatten(Rgba(0, 0, 0, 0x80), Rgba(255, 255, 255)), "#7f7f7fff", "flatten 50 %");
    eq(blend(Rgba(0, 0, 0, 255), Rgba(255, 255, 255, 0), 0.5), "#80808080", "blend incl. alpha");
    check(contrast_ratio(Rgba(0, 0, 0), Rgba(255, 255, 255)) > 20.9, "contrast black/white = 21");
    eq(to_rgba(gtk_shade(to_rgbd(Rgba(0x22, 0x55, 0xaa)), 0.8)), "#26477dff", "gtk shade 0.8");
}

}  // namespace

// §9.4: each fixed table's palette must be what the current mapping code makes from
// the table's raw data. If this fails, the mapping changed: regenerate the tables
// (tools/oracle/gen_builtin.sh) on purpose.
void test_builtin_tables() {
    const auto tables = builtin_tables();
    check(tables.size() == 5, "five GTK fixed tables (Adwaita, Adwaita:dark, HighContrast, "
                              "HighContrastInverse, gtk2-default)");
    for (const BuiltinTable* t : tables) {
        std::vector<std::string> warnings;
        const Palette p = palette_from_raw(*t, warnings);
        int diffs = 0;
        for (int g = 0; g < kGroupCount; ++g)
            for (int r = 0; r < kRoleCount; ++r) {
                const auto v = p.get(static_cast<Group>(g), static_cast<Role>(r));
                const auto& e = t->palette[g][r];
                const bool same = v ? e.set && builtin_rgba(e.rgba) == *v : !e.set;
                if (!same && ++diffs <= 5)
                    std::printf("  %s %s %s: table %s, mapping %s\n", t->name, group_name(static_cast<Group>(g)),
                                role_name(static_cast<Role>(r)), e.set ? to_hex(builtin_rgba(e.rgba)).c_str() : "unset",
                                v ? to_hex(*v).c_str() : "unset");
            }
        check(diffs == 0, std::string("fixed table ") + t->name + " matches the mapping of its raw data");
    }
    check(is_gtk3_builtin_theme("HighContrastInverse") && !is_gtk3_builtin_theme("Default"),
          "GTK 3.24's built-in theme names");
}

int main() {
    test_qsettings();
    test_qcolor();
    test_css_colors();
    test_gradients();
    test_selectors();
    test_color_helpers();
    test_builtin_tables();
    std::printf("%d/%d unit checks passed\n", g_checks - g_failures, g_checks);
    return g_failures ? 1 : 0;
}
