// SPDX-License-Identifier: MIT
// Minimal CSS support for GTK3 themes (THEMING_PLAN.md §7.4, §7.4.1).
// Not a CSS engine: statements, GTK color expressions, gradients and a small
// selector matcher.

#ifndef DESKTOP_THEME_CSS_H
#define DESKTOP_THEME_CSS_H

#include "internal.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace desktop_theme {
namespace detail {
namespace css {

// ---------------------------------------------------------------------------
// Stylesheet statements

struct Declaration {
    std::string property;  // lower case
    std::string value;
    int line = 0;
};

struct Statement {
    enum class Kind { Import, DefineColor, Rule } kind = Kind::Rule;
    std::string text;   // Import: URL; DefineColor: name; Rule: selector list
    std::string value;  // DefineColor: value expression
    std::vector<Declaration> decls;  // Rule only
    int line = 0;
};

// Comments are removed; unknown at-rules and their blocks are skipped.
std::vector<Statement> parse_stylesheet(std::string_view text);

// Split at commas (or spaces when sep == ' ') that are outside (), [] and strings.
std::vector<std::string> split_top(std::string_view s, char sep);

// ---------------------------------------------------------------------------
// Color expressions (GTK3 CSS: #hex, names, rgb(), rgba(), @name, shade(),
// lighter(), darker(), mix(), alpha(), transparent, currentColor)

struct Expr;
using ExprPtr = std::shared_ptr<const Expr>;

// nullptr if the text is not a color expression.
ExprPtr parse_color(std::string_view text);

struct Value {
    bool ok = false;       // resolved to a color
    bool current = false;  // depends on currentColor (resolved later by the matcher)
    Rgbd color;
};

// Looks up a named color (@name); returns nullopt if undefined.
using DefineLookup = std::function<std::optional<Rgbd>(const std::string& name)>;
// Without `current`, an expression using currentColor (also inside shade(),
// alpha(), mix(), …) gives Value::current; with it, currentColor is that color.
Value evaluate(const ExprPtr& e, const DefineLookup& lookup, const Rgbd* current = nullptr);

// Names referenced by an expression (for diagnostics).
void collect_refs(const ExprPtr& e, std::vector<std::string>& out);

// ---------------------------------------------------------------------------
// Images / gradients

struct Gradient {
    struct Stop {
        std::optional<double> pos;  // 0…1, nullopt = not given
        ExprPtr color;
    };
    std::vector<Stop> stops;
};

enum class ImageKind { None, Gradient, Other };
// Parses a background-image value. With several layers (comma list), the first
// gradient layer gives the color; images (url(), …) of unknown color are skipped.
// Other = only images of unknown color; None = "none".
ImageKind parse_image(std::string_view text, Gradient& out);

// Color at 50 % along the gradient (D13). Unresolved stops make it fail.
std::optional<Rgbd> gradient_midpoint(const Gradient& g, const DefineLookup& lookup,
                                      std::vector<std::optional<Rgba>>* stops_out);

// ---------------------------------------------------------------------------
// Selectors

struct Compound {
    std::string element;  // "" or "*" = any
    std::vector<std::string> classes;
    std::vector<std::string> states;  // canonical names; :dir(ltr) → "dir-ltr"
    std::vector<Compound> nots;  // :not(<one simple selector>)
};

struct Selector {
    std::string text;
    std::vector<Compound> parts;    // left to right
    std::vector<char> combinators;  // between parts: ' ' (descendant) or '>' (child)
    bool supported = true;
    int spec_ids = 0, spec_classes = 0, spec_elements = 0;
};

Selector parse_selector(std::string_view text);

// A node of a widget descriptor (§7.4.1).
struct Node {
    std::string element;
    std::vector<std::string> classes;
    std::vector<std::string> states;
};

// Parses "window.popup > menu > menuitem:hover" into nodes (outside in) and adds,
// unless a node has :dir(rtl), the :dir(ltr) state that GTK sets on every widget.
// nullopt if the descriptor is malformed.
std::optional<std::vector<Node>> parse_descriptor(std::string_view text);

// Does `sel` match path[target] (with path[0..target-1] as its ancestors)?
bool matches(const Selector& sel, const std::vector<Node>& path, std::size_t target);

}  // namespace css
}  // namespace detail
}  // namespace desktop_theme

#endif
