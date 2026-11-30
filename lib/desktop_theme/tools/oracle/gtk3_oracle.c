/* SPDX-License-Identifier: MIT
 *
 * gtk3_oracle — developer tool (THEMING_PLAN.md §14.1): ask the real GTK 3 what it
 * shows for the queries read from stdin, one per line:
 *
 *   @name                    a named color (gtk_style_context_lookup_color)
 *   descriptor|property      a widget descriptor (§7.4.1) and one of
 *                            color, background-color, border-color, outline-color,
 *                            border-{top,right,bottom,left}-color, caret-color,
 *                            -gtk-secondary-caret-color, or
 *                            own-color             the color a rule sets on this node
 *                                                  itself; unset when it is inherited
 *                            own-background-color  what this node alone paints; unset
 *                                                  when it is transparent
 *   (the own-* values are the evidence the library needs to apply a user gtk.css over
 *   a built-in theme, F4: THEMING_PLAN.md §7.3)
 *
 * Every node gets the :dir(ltr) state, as on real widgets (unless :dir(rtl) is
 * given). border-color (top side) and outline-color are reported only when drawn
 * (style not none / hidden, width > 0 and, for borders, no border-image), as the
 * library does; otherwise "unset".
 *
 * Output: "gtk3.@name = #rrggbbaa" / "gtk3.widget[descriptor].property = #rrggbbaa"
 * (or "= unset"), the key format of theme_dump. The first line is a comment with the
 * theme GTK actually loaded.
 *
 * Text colors come from the style context; the descriptor's nodes form a chain of
 * contexts (gtk_style_context_set_parent), so inherited `color` works like in GTK.
 * background-color is the color GTK *paints*: every node of the path is rendered
 * with gtk_render_background() onto a transparent surface, outermost first, and the
 * center pixel is read. That covers gradients, images and transparency.
 *
 * Needs a display (run it under Xvfb). The theme comes from the environment as for
 * any GTK application (GTK_THEME, $XDG_CONFIG_HOME/gtk-3.0/settings.ini, …). */

#include <gtk/gtk.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_NODES 16
#define MAX_CLASSES 8

typedef struct {
    char element[64];
    char classes[MAX_CLASSES][64];
    int n_classes;
    GtkStateFlags state;
} Node;

static GtkStateFlags state_flag(const char *s) {
    if (!strcmp(s, "hover")) return GTK_STATE_FLAG_PRELIGHT;
    if (!strcmp(s, "active")) return GTK_STATE_FLAG_ACTIVE;
    if (!strcmp(s, "checked")) return GTK_STATE_FLAG_CHECKED;
    if (!strcmp(s, "selected")) return GTK_STATE_FLAG_SELECTED;
    if (!strcmp(s, "focus")) return GTK_STATE_FLAG_FOCUSED;
    if (!strcmp(s, "disabled")) return GTK_STATE_FLAG_INSENSITIVE;
    if (!strcmp(s, "backdrop")) return GTK_STATE_FLAG_BACKDROP;
    if (!strcmp(s, "link")) return GTK_STATE_FLAG_LINK;
    if (!strcmp(s, "visited")) return GTK_STATE_FLAG_VISITED;
    if (!strcmp(s, "indeterminate")) return GTK_STATE_FLAG_INCONSISTENT;
    if (!strcmp(s, "dir(ltr)")) return GTK_STATE_FLAG_DIR_LTR;
    if (!strcmp(s, "dir(rtl)")) return GTK_STATE_FLAG_DIR_RTL;
    return 0;
}

static GType widget_type(const char *element) {
    if (!strcmp(element, "window") || !strcmp(element, "tooltip")) return GTK_TYPE_WINDOW;
    if (!strcmp(element, "menubar")) return GTK_TYPE_MENU_BAR;
    if (!strcmp(element, "menu")) return GTK_TYPE_MENU;
    if (!strcmp(element, "menuitem")) return GTK_TYPE_MENU_ITEM;
    if (!strcmp(element, "textview")) return GTK_TYPE_TEXT_VIEW;
    if (!strcmp(element, "button")) return GTK_TYPE_BUTTON;
    if (!strcmp(element, "scrollbar")) return GTK_TYPE_SCROLLBAR;
    if (!strcmp(element, "label")) return GTK_TYPE_LABEL;
    if (!strcmp(element, "entry")) return GTK_TYPE_ENTRY;
    if (!strcmp(element, "box")) return GTK_TYPE_BOX;
    if (!strcmp(element, "scrolledwindow")) return GTK_TYPE_SCROLLED_WINDOW;
    return G_TYPE_NONE; /* sub-nodes: text, selection, contents, trough, slider, link */
}

/* "a.b:c" → node; returns 0 on error. */
static int parse_node(const char *s, Node *n) {
    memset(n, 0, sizeof *n);
    while (*s == ' ') ++s;
    size_t k = 0;
    while (*s && *s != '.' && *s != ':' && *s != ' ' && k + 1 < sizeof n->element) n->element[k++] = *s++;
    if (!k) return 0;
    while (*s && *s != ' ') {
        const char kind = *s++;
        char word[64];
        size_t w = 0;
        while (*s && *s != '.' && *s != ':' && *s != ' ' && w + 1 < sizeof word) word[w++] = *s++;
        word[w] = 0;
        if (kind == '.' && n->n_classes < MAX_CLASSES) strcpy(n->classes[n->n_classes++], word);
        else if (kind == ':') {
            const GtkStateFlags f = state_flag(word);
            if (!f) return 0;
            n->state |= f;
        } else return 0;
    }
    if (!(n->state & (GTK_STATE_FLAG_DIR_LTR | GTK_STATE_FLAG_DIR_RTL))) n->state |= GTK_STATE_FLAG_DIR_LTR;
    return 1;
}

static int parse_descriptor(const char *d, Node *nodes) {
    int n = 0;
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", d);
    for (char *part = strtok(buf, ">"); part; part = strtok(NULL, ">")) {
        if (n == MAX_NODES || !parse_node(part, &nodes[n])) return 0;
        ++n;
    }
    return n;
}

/* One style context per node, each with the path prefix and its parent context. */
static int build_contexts(const Node *nodes, int n, GtkStyleContext **ctx) {
    GtkWidgetPath *path = gtk_widget_path_new();
    for (int i = 0; i < n; ++i) {
        const int pos = gtk_widget_path_append_type(path, widget_type(nodes[i].element));
        gtk_widget_path_iter_set_object_name(path, pos, nodes[i].element);
        for (int c = 0; c < nodes[i].n_classes; ++c) gtk_widget_path_iter_add_class(path, pos, nodes[i].classes[c]);
        gtk_widget_path_iter_set_state(path, pos, nodes[i].state);
        ctx[i] = gtk_style_context_new();
        GtkWidgetPath *prefix = gtk_widget_path_copy(path);
        gtk_style_context_set_path(ctx[i], prefix);
        gtk_widget_path_unref(prefix);
        gtk_style_context_set_state(ctx[i], nodes[i].state);
        if (i) gtk_style_context_set_parent(ctx[i], ctx[i - 1]);
    }
    gtk_widget_path_unref(path);
    return n;
}

static void print_rgba(const char *key, const GdkRGBA *c) {
    if (!c) {
        printf("%s = unset\n", key);
        return;
    }
    int v[4] = {(int)(c->red * 255.0 + 0.5), (int)(c->green * 255.0 + 0.5), (int)(c->blue * 255.0 + 0.5),
                (int)(c->alpha * 255.0 + 0.5)};
    for (int i = 0; i < 4; ++i) v[i] = v[i] < 0 ? 0 : v[i] > 255 ? 255 : v[i];
    printf("%s = #%02x%02x%02x%02x\n", key, v[0], v[1], v[2], v[3]);
}

/* Paint every node's background, outermost first; read the center pixel. */
static int painted_background(GtkStyleContext **ctx, int n, GdkRGBA *out) {
    const int size = 64;
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t *cr = cairo_create(s);
    for (int i = 0; i < n; ++i) gtk_render_background(ctx[i], cr, 0, 0, size, size);
    cairo_destroy(cr);
    cairo_surface_flush(s);
    const unsigned char *data = cairo_image_surface_get_data(s);
    const int stride = cairo_image_surface_get_stride(s);
    /* The exact center lies between pixels 31 and 32: average the four central
     * pixels (premultiplied ARGB32), so a gradient is read at exactly 50 %. */
    double sum[4] = {0, 0, 0, 0};
    for (int y = size / 2 - 1; y <= size / 2; ++y)
        for (int x = size / 2 - 1; x <= size / 2; ++x) {
            const guint32 px = *(const guint32 *)(data + y * stride + x * 4);
            sum[0] += (px >> 24) & 0xff;
            sum[1] += (px >> 16) & 0xff;
            sum[2] += (px >> 8) & 0xff;
            sum[3] += px & 0xff;
        }
    cairo_surface_destroy(s);
    const double a = sum[0] / 4.0 / 255.0;
    if (a <= 0.0) return 0;
    out->alpha = a;
    out->red = sum[1] / 4.0 / 255.0 / a;
    out->green = sum[2] / 4.0 / 255.0 / a;
    out->blue = sum[3] / 4.0 / 255.0 / a;
    return 1;
}

/* own-color probe: an extra provider above every other priority gives the parent
 * node (and only it, through a class no theme uses) a color no theme uses; the target
 * shows that color exactly when no rule sets `color` on the target itself. */
#define PROBE_CLASS "dt-oracle-probe"
static const GdkRGBA kProbe = {1 / 255.0, 2 / 255.0, 3 / 255.0, 1};

static void install_probe(void) {
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, "." PROBE_CLASS " { color: #010203; }", -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p),
                                              GTK_STYLE_PROVIDER_PRIORITY_USER + 100);
    g_object_unref(p);
}

static int same_rgba(const GdkRGBA *a, const GdkRGBA *b) {
    return (int)(a->red * 255 + .5) == (int)(b->red * 255 + .5) &&
           (int)(a->green * 255 + .5) == (int)(b->green * 255 + .5) &&
           (int)(a->blue * 255 + .5) == (int)(b->blue * 255 + .5) &&
           (int)(a->alpha * 255 + .5) == (int)(b->alpha * 255 + .5);
}

static void query_widget(const char *descriptor, const char *property) {
    char key[1200];
    snprintf(key, sizeof key, "gtk3.widget[%s].%s", descriptor, property);
    Node nodes[MAX_NODES];
    const int n = parse_descriptor(descriptor, nodes);
    if (!n) {
        printf("%s = unset\n", key);
        return;
    }
    GtkStyleContext *ctx[MAX_NODES];
    build_contexts(nodes, n, ctx);
    GtkStyleContext *t = ctx[n - 1];
    const GtkStateFlags st = nodes[n - 1].state;
    if (!strcmp(property, "own-color")) {
        GdkRGBA c;
        gtk_style_context_get_color(t, st, &c);
        int own = 1;
        if (n > 1 && nodes[n - 2].n_classes < MAX_CLASSES) {
            Node probe[MAX_NODES];
            memcpy(probe, nodes, sizeof(Node) * (size_t)n);
            strcpy(probe[n - 2].classes[probe[n - 2].n_classes++], PROBE_CLASS);
            GtkStyleContext *pctx[MAX_NODES];
            build_contexts(probe, n, pctx);
            GdkRGBA pc;
            gtk_style_context_get_color(pctx[n - 1], st, &pc);
            own = !same_rgba(&pc, &kProbe);
            for (int i = n - 1; i >= 0; --i) g_object_unref(pctx[i]);
        }
        print_rgba(key, own ? &c : NULL);
    } else if (!strcmp(property, "own-background-color")) {
        GdkRGBA c;
        print_rgba(key, painted_background(ctx + (n - 1), 1, &c) ? &c : NULL);
    } else if (!strcmp(property, "color")) {
        GdkRGBA c;
        gtk_style_context_get_color(t, st, &c);
        print_rgba(key, &c);
    } else if (!strcmp(property, "background-color")) {
        GdkRGBA c;
        print_rgba(key, painted_background(ctx, n, &c) ? &c : NULL);
    } else if (!strcmp(property, "border-color") || !strcmp(property, "outline-color")) {
        const int border = !strcmp(property, "border-color");
        GdkRGBA *c = NULL;
        GtkBorderStyle style = GTK_BORDER_STYLE_NONE;
        int width = 0;
        gtk_style_context_get(t, st, border ? "border-top-color" : "outline-color", &c,
                              border ? "border-top-style" : "outline-style", &style,
                              border ? "border-top-width" : "outline-width", &width, NULL);
        int drawn = style != GTK_BORDER_STYLE_NONE && style != GTK_BORDER_STYLE_HIDDEN && width > 0;
        if (border && drawn) { /* a border-image is painted instead of the border colors */
            cairo_pattern_t *image = NULL;
            gtk_style_context_get(t, st, "border-image-source", &image, NULL);
            if (image) {
                drawn = 0;
                cairo_pattern_destroy(image);
            }
        }
        print_rgba(key, drawn ? c : NULL);
        if (c) gdk_rgba_free(c);
    } else if (!strcmp(property, "border-top-color") || !strcmp(property, "border-right-color") ||
               !strcmp(property, "border-bottom-color") || !strcmp(property, "border-left-color") ||
               !strcmp(property, "caret-color") || !strcmp(property, "-gtk-secondary-caret-color")) {
        GdkRGBA *c = NULL; /* computed value, drawn or not */
        gtk_style_context_get(t, st, property, &c, NULL);
        print_rgba(key, c);
        if (c) gdk_rgba_free(c);
    } else {
        printf("%s = unset\n", key);
    }
    if (getenv("ORACLE_EXPLAIN")) {  /* GTK's own account: which rule set what */
        for (int i = 0; i < n; ++i) {
            char *s = gtk_style_context_to_string(ctx[i], GTK_STYLE_CONTEXT_PRINT_SHOW_STYLE);
            fprintf(stderr, "---- node %d (%s)\n%s\n", i, nodes[i].element, s);
            g_free(s);
        }
    }
    for (int i = n - 1; i >= 0; --i) g_object_unref(ctx[i]);
}

int main(int argc, char **argv) {
    if (!gtk_init_check(&argc, &argv)) {
        fprintf(stderr, "gtk3_oracle: cannot open a display\n");
        return 2;
    }
    GtkSettings *settings = gtk_settings_get_default();
    gchar *theme = NULL;
    gboolean dark = FALSE;
    g_object_get(settings, "gtk-theme-name", &theme, "gtk-application-prefer-dark-theme", &dark, NULL);
    /* GTK_THEME overrides the settings (it is not reflected in gtk-theme-name). */
    const char *env_theme = getenv("GTK_THEME");
    if (env_theme && *env_theme)
        printf("# gtk %d.%d.%d GTK_THEME=%s\n", gtk_get_major_version(), gtk_get_minor_version(),
               gtk_get_micro_version(), env_theme);
    else
        printf("# gtk %d.%d.%d theme=%s prefer-dark=%d\n", gtk_get_major_version(), gtk_get_minor_version(),
               gtk_get_micro_version(), theme ? theme : "", dark);
    g_free(theme);

    install_probe();
    GtkStyleContext *root = gtk_style_context_new();
    GtkWidgetPath *wp = gtk_widget_path_new();
    gtk_widget_path_append_type(wp, GTK_TYPE_WINDOW);
    gtk_style_context_set_path(root, wp);
    gtk_widget_path_unref(wp);

    char line[2048];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        if (line[0] == '@') {
            GdkRGBA c;
            char key[300];
            snprintf(key, sizeof key, "gtk3.%s", line);
            print_rgba(key, gtk_style_context_lookup_color(root, line + 1, &c) ? &c : NULL);
            continue;
        }
        char *bar = strrchr(line, '|');
        if (!bar) continue;
        *bar = 0;
        query_widget(line, bar + 1);
    }
    g_object_unref(root);
    return 0;
}
