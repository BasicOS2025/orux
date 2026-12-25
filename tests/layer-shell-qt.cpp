/* SPDX-License-Identifier: GPL-2.0-only */
/* Real guest probe, needs Qt6 and LayerShellQt development headers for
 * compilation and the staged signed Debian layer-shell-qt plugin at runtime.
 * Run under native Wayland with QT_QPA_PLATFORM=wayland. Verify the actual
 * compositor log contains Wayland SHM frame ready (layer), plus exit 0. */
#include <LayerShellQt/Shell>
#include <LayerShellQt/Window>
#include <QGuiApplication>
#include <QWindow>
#include <QBackingStore>
#include <QPainter>
#include <QTimer>
#include <cstdio>
int main(int argc,char **argv){
    LayerShellQt::Shell::useLayerShell();
    QGuiApplication app(argc,argv);
    QWindow w;
    w.setTitle("BasicOS layer-shell integration test");
    w.setSurfaceType(QSurface::RasterSurface);
    w.resize(1024,36);
    LayerShellQt::Window *layer=LayerShellQt::Window::get(&w);
    if(!layer)return 2;
    layer->setScope("basicos-layer-test");
    layer->setLayer(LayerShellQt::Window::LayerTop);
    layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop)|LayerShellQt::Window::AnchorLeft|LayerShellQt::Window::AnchorRight);
    layer->setExclusiveZone(36);
    layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    QBackingStore backing(&w);
    w.show();
    bool painted=false;
    QTimer render;
    QObject::connect(&render,&QTimer::timeout,&app,[&]{
        if(!w.isExposed()||painted)return;
        backing.resize(w.size());
        const QRegion region(QRect(QPoint(0,0),w.size()));
        backing.beginPaint(region);
        QPainter p(backing.paintDevice());p.fillRect(QRect(QPoint(0,0),w.size()),QColor(12,20,34));
        p.setPen(Qt::white);p.drawText(QRect(QPoint(0,0),w.size()),Qt::AlignCenter,"BasicOS real LayerShellQt probe");
        p.end();backing.endPaint();backing.flush(region);
        painted=true;
        std::puts("LAYERSHELL_QT_RENDER_OK");std::fflush(stdout);
        QTimer::singleShot(1500,&app,&QCoreApplication::quit);
    });
    render.start(100);
    QTimer::singleShot(30000,&app,&QCoreApplication::quit);
    app.exec();
    return painted?0:3;
}
