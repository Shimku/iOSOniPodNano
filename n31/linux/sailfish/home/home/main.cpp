// nano-home: a small home screen for lipstick on the iPod nano 7G
// (240 x 432, touch, five buttons, software rendering).
// The structure follows glacier-home's main.cpp (Nemo Mobile, MIT,
// Copyright (c) 2012 Timur Kristóf, 2018-2022 Chupligin Sergey).
// SPDX-License-Identifier: MIT
#include <QFont>
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngine>
#include <QScreen>
#include <homeapplication.h>
#include <homewindow.h>
#include <QKeyEvent>
#include <stdlib.h>

// The iPod's buttons for the home screen. Key events reach the
// compositor's window before the focused app: Home (go home) and Power
// (close the app on top) never go to apps, Play/Pause does (as Menu).
class NanoKeys : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
signals:
    void homePressed();
    void powerPressed();
    void playPressed();
    void volumePressed(int step);
protected:
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() != QEvent::KeyPress && e->type() != QEvent::KeyRelease)
            return QObject::eventFilter(o, e);
        auto *k = static_cast<QKeyEvent *>(e);
        const bool press = e->type() == QEvent::KeyPress && !k->isAutoRepeat();
        switch (k->key()) {
        case Qt::Key_Home:
            if (press) emit homePressed();
            return true;
        case Qt::Key_PowerOff:
        case Qt::Key_PowerDown:
        case Qt::Key_Sleep:
            if (press) emit powerPressed();
            return true;
        case Qt::Key_MediaPlay:
        case Qt::Key_MediaTogglePlayPause:
            if (press) emit playPressed();
            return false;
        case Qt::Key_VolumeUp:
        case Qt::Key_VolumeDown:
            if (press) emit volumePressed(k->key() == Qt::Key_VolumeUp ? 1 : -1);
            return true;
        default:
            return QObject::eventFilter(o, e);
        }
    }
};

int main(int argc, char **argv)
{
    HomeApplication app(argc, argv, QString());
    const QString qml = qEnvironmentVariable("NANO_HOME_QML", "/usr/share/nano-home/qml");
    QGuiApplication::setFont(QFont("DejaVu Sans", 9));
    app.engine()->rootContext()->setContextProperty("nativeOrientation", Qt::PortraitOrientation);
    auto *keys = new NanoKeys(&app);
    app.installEventFilter(keys);
    app.engine()->rootContext()->setContextProperty("nanoKeys", keys);
    app.setCompositorPath(qml + "/compositor.qml");
    app.setQmlPath(qml + "/home.qml");
    // for the apps lipstick starts: Wayland, software Qt Quick, no decorations
    setenv("QT_QPA_PLATFORM", "wayland", 1);
    setenv("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1", 1);
    setenv("QT_QUICK_BACKEND", "software", 1);
    app.mainWindowInstance()->showFullScreen();
    return app.exec();
}

#include "main.moc"
