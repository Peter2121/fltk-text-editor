/* SPDX-License-Identifier: MIT
 * Developer oracle: read candidate color names (one per line) from stdin and
 * print "normalized-name #rrggbb" for each name pango_color_parse() accepts.
 * GTK2 (gdk_color_parse) and GTK3 (gdk_rgba_parse) resolve names this way. */
#include <pango/pango.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    char line[256];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\r\n")] = 0;
        char norm[256]; size_t k = 0;
        for (const char *p = line; *p && k + 1 < sizeof norm; ++p)
            if (*p != ' ') norm[k++] = (char)tolower((unsigned char)*p);
        norm[k] = 0;
        if (!k || norm[0] == '#') continue;
        PangoColor c;
        if (!pango_color_parse(&c, line)) continue;
        /* Pango stores 8-bit table values as v * 257. */
        printf("%s #%02x%02x%02x\n", norm, c.red / 257, c.green / 257, c.blue / 257);
    }
    return 0;
}
