// SPDX-License-Identifier: MIT
// Developer oracle: print every color name Qt knows (QColor::colorNames()) as
// "name #rrggbbaa", one per line. Build against Qt5Gui or Qt6Gui.
#include <QColor>
#include <QStringList>
#include <cstdio>
int main() {
    for (const QString &n : QColor::colorNames()) {
        const QColor c(n);
        std::printf("%s #%02x%02x%02x%02x\n", qPrintable(n.toLower()), c.red(), c.green(), c.blue(), c.alpha());
    }
    return 0;
}
