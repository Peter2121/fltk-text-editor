// SPDX-License-Identifier: MIT
//
// qt_palette_oracle — developer tool (THEMING_PLAN.md §14.1): print the palette a
// real Qt application shows (QApplication::palette(), all groups × all roles) in
// the key format of theme_dump: "qt5.active.Window = #rrggbbaa" (Qt5 build) or
// "qt6.…" (Qt6 build). Build it against Qt5Widgets or Qt6Widgets; run it with
// QT_QPA_PLATFORM=offscreen (no display needed) and QT_QPA_PLATFORMTHEME as wanted.

#include <QApplication>
#include <QPalette>
#include <QStyle>
#include <QTimer>
#include <cstdio>

static const char* const kRoles[] = {"WindowText", "Button", "Light", "Midlight", "Dark", "Mid", "Text",
                                     "BrightText", "ButtonText", "Base", "Window", "Shadow", "Highlight",
                                     "HighlightedText", "Link", "LinkVisited", "AlternateBase", "NoRole",
                                     "ToolTipBase", "ToolTipText", "PlaceholderText", "Accent"};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTimer::singleShot(0, [&] {  // qt5ct / qt6ct apply their settings from the event loop
        const char* prefix = QT_VERSION_MAJOR == 5 ? "qt5" : "qt6";
        std::printf("# Qt %s style=%s\n", qVersion(), qPrintable(app.style()->objectName()));
        const QPalette p = app.palette();
        const struct {
            QPalette::ColorGroup g;
            const char* name;
        } groups[] = {{QPalette::Active, "active"}, {QPalette::Inactive, "inactive"}, {QPalette::Disabled, "disabled"}};
        for (const auto& g : groups)
            for (int r = 0; r < QPalette::NColorRoles; ++r) {
                const QColor c = p.color(g.g, QPalette::ColorRole(r));
                std::printf("%s.%s.%s = #%02x%02x%02x%02x\n", prefix, g.name, kRoles[r], c.red(), c.green(), c.blue(),
                            c.alpha());
            }
        app.quit();
    });
    return app.exec();
}
