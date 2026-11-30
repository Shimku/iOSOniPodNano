// nano-qmlrun TITLE FILE.qml [SCALE]: runs one QML app as a Wayland client
// of lipstick, fitted to the screen, with TITLE as its window title (what
// the home screen shows under "Open apps"). SCALE (e.g. 0.75) draws an app
// made for a bigger screen smaller: it gets 240/SCALE x 432/SCALE.
// SPDX-License-Identifier: MIT
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickView>
#include <QUrl>
#include <cstdio>
#include <cstdlib>

int main(int argc, char **argv)
{
    // the About app reads /proc with XMLHttpRequest (read-only)
    qputenv("QML_XHR_ALLOW_FILE_READ", "1");
    QGuiApplication app(argc, argv);
    if (argc < 3) {
        fprintf(stderr, "usage: nano-qmlrun TITLE FILE.qml [SCALE]\n");
        return 2;
    }
    app.setApplicationName(QString::fromUtf8(argv[1]));
    QQuickView view;
    QObject::connect(view.engine(), &QQmlEngine::quit, &app, &QGuiApplication::quit);
    view.setTitle(QString::fromUtf8(argv[1]));
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    const QUrl file = QUrl::fromLocalFile(QString::fromLocal8Bit(argv[2]));
    const double scale = argc > 3 ? atof(argv[3]) : 0;
    if (scale > 0.2 && scale < 1.0) {
        // a wrapper item: the app at its own size, drawn scaled down
        QQmlComponent wrap(view.engine());
        wrap.setData(QStringLiteral(
            "import QtQuick 2.0\n"
            "Item { Loader { source: \"%1\"; focus: true; transformOrigin: Item.TopLeft; scale: %2;"
            " width: parent.width / %2; height: parent.height / %2 } }\n")
            .arg(file.toString()).arg(scale).toUtf8(), QUrl::fromLocalFile(QStringLiteral("/tmp/nano-qmlrun-wrap.qml")));
        QObject *root = wrap.create();
        if (!root) {
            fprintf(stderr, "nano-qmlrun: %s\n", qPrintable(wrap.errorString()));
            return 1;
        }
        view.setContent(wrap.url(), &wrap, root);
    } else {
        view.setSource(file);
    }
    if (view.status() == QQuickView::Error)
        return 1;
    view.resize(240, 432);
    view.show();
    fprintf(stderr, "nano-qmlrun: %s up\n", argv[1]);
    return app.exec();
}
