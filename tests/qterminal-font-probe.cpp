/* SPDX-License-Identifier: GPL-2.0-only */
/* Real Qt6 Wayland font database and QSettings check, not a QTerminal UI. */
#include <QApplication>
#include <QFont>
#include <QFontInfo>
#include <QFontMetrics>
#include <QSettings>
#include <QByteArray>
#include <cstdio>
#include <cstdlib>
#include <cstring>
int main(int argc,char **argv){
    bool expect=argc>1&&!std::strcmp(argv[1],"fixed");
    setenv("HOME","/tmp",1);
    setenv("XDG_CONFIG_HOME","/tmp/.config",1);
    setenv("XDG_CONFIG_DIRS","/etc/xdg",1);
    setenv("XDG_RUNTIME_DIR","/tmp/orux-runtime",1);
    setenv("WAYLAND_DISPLAY","/tmp/orux-wayland-0",1);
    setenv("QT_QPA_PLATFORM","wayland",1);
    setenv("QT_PLUGIN_PATH","/usr/lib/x86_64-linux-gnu/qt6/plugins",1);
    setenv("QT_QPA_PLATFORM_PLUGIN_PATH","/usr/lib/x86_64-linux-gnu/qt6/plugins/platforms",1);
    setenv("QT_QPA_FONTDIR","/usr/share/fonts",1);
    setenv("FONTCONFIG_FILE","/etc/fonts/fonts.conf",1);
    setenv("FONTCONFIG_PATH","/etc/fonts",1);
    QApplication::setApplicationName(QStringLiteral("qterminal"));
    QApplication::setOrganizationDomain(QStringLiteral("qterminal.org"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QApplication app(argc,argv);
    QSettings settings;
    QFont font(settings.value(QStringLiteral("fontFamily"),QStringLiteral("Monospace")).toString(),
               settings.value(QStringLiteral("fontSize"),12).toInt());
    font=qvariant_cast<QFont>(settings.value(QStringLiteral("font"),font));
    QFontInfo info(font);
    QFontMetrics metrics(font);
    int narrow=metrics.horizontalAdvance(QStringLiteral("iiiiiiiiii"));
    int wide=metrics.horizontalAdvance(QStringLiteral("WWWWWWWWWW"));
    int digits=metrics.horizontalAdvance(QStringLiteral("0123456789"));
    std::printf("BASICOS_QT_FONT requested=%s resolved=%s fixed=%d widths=%d,%d,%d\n",
        qPrintable(font.family()),qPrintable(info.family()),info.fixedPitch(),narrow,wide,digits);
    if(expect&&(!info.fixedPitch()||narrow!=wide||wide!=digits||narrow==0||info.family()!=font.family()))return 1;
    std::puts("BASICOS_QT_FONT_MEASURED");return 0;
}
