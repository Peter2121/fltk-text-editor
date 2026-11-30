/* SPDX-License-Identifier: MIT
 *
 * gtk2_oracle — developer tool (THEMING_PLAN.md §14.1): ask the real GTK 2 for the
 * resolved styles of the widgets the palette uses (§8.4 targets). Real widgets are
 * created in a realistic hierarchy; their GtkStyle colors are printed as
 *
 *   gtk2.class[TARGET].kind[STATE] = #rrggbbff      (4 kinds × 5 states)
 *   gtk2.class[TARGET].GtkWidget::link-color = …    (color style properties)
 *
 * Lines "@name" on stdin additionally print "gtk2.@name = …" (gtk_style_lookup_color
 * on the window's style). Needs a display (Xvfb). The theme comes from the
 * environment as for any GTK 2 application (GTK2_RC_FILES, ~/.gtkrc-2.0, …). */

#include <gtk/gtk.h>

#include <stdio.h>
#include <string.h>

static const char *const kinds[] = {"fg", "bg", "base", "text"};
static const char *const states[] = {"NORMAL", "ACTIVE", "PRELIGHT", "SELECTED", "INSENSITIVE"};

static void print_color(const char *key, const GdkColor *c) {
    if (!c) {
        printf("%s = unset\n", key);
        return;
    }
    printf("%s = #%02x%02x%02xff\n", key, (int)(c->red / 65535.0 * 255.0 + 0.5),
           (int)(c->green / 65535.0 * 255.0 + 0.5), (int)(c->blue / 65535.0 * 255.0 + 0.5));
}

static void show(const char *target, GtkWidget *w) {
    gtk_widget_ensure_style(w);
    GtkStyle *s = gtk_widget_get_style(w);
    char key[256];
    for (int k = 0; k < 4; ++k)
        for (int st = 0; st < 5; ++st) {
            const GdkColor *arr = k == 0 ? s->fg : k == 1 ? s->bg : k == 2 ? s->base : s->text;
            snprintf(key, sizeof key, "gtk2.class[%s].%s[%s]", target, kinds[k], states[st]);
            print_color(key, &arr[st]);
        }
    const char *props[] = {"link-color", "visited-link-color", "cursor-color", "secondary-cursor-color", NULL};
    for (int i = 0; props[i]; ++i) {
        GdkColor *c = NULL;
        gtk_widget_style_get(w, props[i], &c, NULL);
        snprintf(key, sizeof key, "gtk2.class[%s].GtkWidget::%s", target, props[i]);
        if (c) {
            print_color(key, c);
            gdk_color_free(c);
        }
    }
    if (GTK_IS_TREE_VIEW(w)) {
        const char *tprops[] = {"odd-row-color", "even-row-color", NULL};
        for (int i = 0; tprops[i]; ++i) {
            GdkColor *c = NULL;
            gtk_widget_style_get(w, tprops[i], &c, NULL);
            snprintf(key, sizeof key, "gtk2.class[%s].GtkTreeView::%s", target, tprops[i]);
            if (c) {
                print_color(key, c);
                gdk_color_free(c);
            }
        }
    }
}

int main(int argc, char **argv) {
    if (!gtk_init_check(&argc, &argv)) {
        fprintf(stderr, "gtk2_oracle: cannot open a display\n");
        return 2;
    }
    gchar *theme = NULL;
    g_object_get(gtk_settings_get_default(), "gtk-theme-name", &theme, NULL);
    printf("# gtk %d.%d.%d theme=%s\n", gtk_major_version, gtk_minor_version, gtk_micro_version, theme ? theme : "");
    g_free(theme);

    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    GtkWidget *vbox = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(win), vbox);
    GtkWidget *bar = gtk_menu_bar_new(), *bar_item = gtk_menu_item_new_with_label("File");
    gtk_menu_shell_append(GTK_MENU_SHELL(bar), bar_item);
    gtk_box_pack_start(GTK_BOX(vbox), bar, FALSE, FALSE, 0);
    GtkWidget *menu = gtk_menu_new(), *item = gtk_menu_item_new_with_label("Open");
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(bar_item), menu);
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL), *tv = gtk_text_view_new();
    gtk_container_add(GTK_CONTAINER(sw), tv);
    gtk_box_pack_start(GTK_BOX(vbox), sw, TRUE, TRUE, 0);
    GtkWidget *sw2 = gtk_scrolled_window_new(NULL, NULL), *tree = gtk_tree_view_new();
    gtk_container_add(GTK_CONTAINER(sw2), tree);
    gtk_box_pack_start(GTK_BOX(vbox), sw2, TRUE, TRUE, 0);
    GtkWidget *entry = gtk_entry_new(), *button = gtk_button_new_with_label("OK");
    gtk_box_pack_start(GTK_BOX(vbox), entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), button, FALSE, FALSE, 0);
    /* GTK 2.24 tooltip window: "gtk-tooltip" > GtkAlignment > GtkHBox > GtkLabel */
    GtkWidget *tip = gtk_window_new(GTK_WINDOW_POPUP);
    gtk_widget_set_name(tip, "gtk-tooltip");
    GtkWidget *al = gtk_alignment_new(0.5, 0.5, 1, 1), *hb = gtk_hbox_new(FALSE, 0), *tl = gtk_label_new("tip");
    gtk_container_add(GTK_CONTAINER(tip), al);
    gtk_container_add(GTK_CONTAINER(al), hb);
    gtk_box_pack_start(GTK_BOX(hb), tl, FALSE, FALSE, 0);

    show("GtkWindow", win);
    show("GtkTextView", tv);
    show("GtkTreeView", tree);
    show("GtkEntry", entry);
    show("GtkButton", button);
    show("GtkMenu", menu);
    show("GtkMenuItem", item);
    show("GtkMenuBar", bar);
    show("GtkMenuBar.GtkMenuItem", bar_item);
    show("GtkScrollbar", gtk_scrolled_window_get_vscrollbar(GTK_SCROLLED_WINDOW(sw)));
    show("gtk-tooltip", tip);
    show("gtk-tooltip.GtkLabel", tl);

    char line[512];
    GtkStyle *ws = gtk_widget_get_style(win);
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] != '@') continue;
        GdkColor c;
        char key[600];
        snprintf(key, sizeof key, "gtk2.%s", line);
        print_color(key, gtk_style_lookup_color(ws, line + 1, &c) ? &c : NULL);
    }
    return 0;
}
