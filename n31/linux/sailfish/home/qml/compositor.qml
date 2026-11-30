// nano-home compositor scene for lipstick (iPod nano 7G, 240 x 432).
// Window layering and the window-added logic follow glacier-home's
// GlacierCompositor.qml (Nemo Mobile, MIT: Copyright (C) 2013 Jolla Ltd.,
// 2013 John Brooks, 2017 Aleksi Suomalainen, 2020 Eetu Kahelin,
// 2021-2022 Chupligin Sergey). SPDX-License-Identifier: MIT
import QtQuick 2.6
import QtQuick.Window 2.1
import org.nemomobile.lipstick 0.1

Item {
    id: root
    anchors.fill: parent

    Item {
        id: homeLayer
        z: comp.homeActive ? 4 : 1
        anchors.fill: parent
    }
    Item {
        id: appLayer
        z: 2
        width: parent.width
        height: parent.height
        visible: !comp.homeActive
    }
    Item {
        id: overlayLayer
        z: 5
        anchors.fill: parent
    }

    // Sailfish-style edge gestures while an app is on top: from the top
    // edge down closes it, from a side edge back to home.
    MouseArea {
        id: topEdge
        z: 6
        enabled: comp.appActive
        anchors { left: parent.left; right: parent.right; top: parent.top }
        height: 14
        property real y0
        onPressed: y0 = mouse.y
        onPositionChanged: appLayer.y = Math.max(0, mouse.y - y0)
        onReleased: {
            if (appLayer.y > root.height / 4 && comp.topmostWindow && comp.topmostWindow.window) {
                console.log("nano-home: close gesture on " + comp.topmostWindow.window.title)
                Lipstick.compositor.closeClientForWindowId(comp.topmostWindow.window.windowId)
            }
            appLayer.y = 0
        }
    }
    Repeater {
        model: 2
        MouseArea {
            z: 6
            enabled: comp.appActive
            width: 12
            anchors { top: parent.top; bottom: parent.bottom; topMargin: 14 }
            x: index === 0 ? 0 : root.width - width
            property real x0
            onPressed: x0 = mouse.x
            onPositionChanged: appLayer.x = index === 0 ? Math.max(0, mouse.x - x0) : Math.min(0, mouse.x - x0)
            onReleased: {
                if (Math.abs(appLayer.x) > root.width / 4) {
                    console.log("nano-home: side swipe, home")
                    comp.goHome()
                }
                appLayer.x = 0
            }
        }
    }

    // volume keys: there is no sound in this version, say so
    Rectangle {
        id: osd
        z: 7
        visible: false
        color: "#d0102030"
        radius: 6
        width: 200; height: 40
        anchors { horizontalCenter: parent.horizontalCenter; top: parent.top; topMargin: 40 }
        Text { anchors.centerIn: parent; color: "white"; font.pixelSize: 12; text: "No sound in this version" }
        Timer { id: osdTimer; interval: 3000; onTriggered: osd.visible = false }
    }

    Connections {
        target: nanoKeys
        function onHomePressed() { console.log("nano-home: Home key"); comp.goHome() }
        function onPowerPressed() {
            console.log("nano-home: Power key")
            if (comp.appActive && comp.topmostWindow && comp.topmostWindow.window)
                Lipstick.compositor.closeClientForWindowId(comp.topmostWindow.window.windowId)
        }
        function onVolumePressed(step) { console.log("nano-home: volume key " + step); osd.visible = true; osdTimer.restart() }
    }

    // On Sailfish, mce turns the compositor's drawing on when the display is
    // on. There is no mce here and the iPod's screen stays on: turn it on now.
    Component.onCompleted: {
        Lipstick.compositor.setUpdatesEnabled(true)
        console.log("nano-home: compositor drawing on")
    }

    Component {
        id: windowWrapper
        Item {
            property Item window
            width: root.width
            height: root.height
            Component.onCompleted: window.parent = this
        }
    }

    Compositor {
        id: comp
        property Item homeWindow
        property Item topmostWindow
        homeActive: topmostWindow == comp.homeWindow
        property bool appActive: !homeActive
        property Item topmostApplicationWindow

        function goHome() { setCurrentWindow(homeWindow) }

        function windowToFront(winId) {
            var o = comp.windowForId(winId)
            var w = o ? o.userData : null
            setCurrentWindow(w ? w : homeWindow)
        }

        function setCurrentWindow(w) {
            if (w == null)
                w = homeWindow
            topmostWindow = w
            if (topmostWindow == homeWindow || topmostWindow == null) {
                comp.clearKeyboardFocus()
            } else {
                if (topmostApplicationWindow)
                    topmostApplicationWindow.visible = false
                topmostApplicationWindow = topmostWindow
                topmostApplicationWindow.visible = true
                if (w.window)
                    w.window.takeFocus()
            }
        }

        onWindowAdded: {
            console.log("nano-home: window added \"" + window.title + "\" category " + window.category)
            var isHome = window.isInProcess && comp.homeWindow == null && window.title === "Home"
            if (window.category == "cover" || window.title == "_CoverWindow") {
                window.visible = false
                return
            }
            var parent = isHome ? homeLayer
                       : (window.category == "overlay" || window.category == "notification") ? overlayLayer
                       : appLayer
            if (!isHome && parent == appLayer)
                window.resize(Qt.size(root.width, root.height))
            var w = windowWrapper.createObject(parent, { window: window })
            window.userData = w
            if (isHome) {
                comp.homeWindow = w
                setCurrentWindow(w)
            } else if (parent == appLayer) {
                setCurrentWindow(w)
            }
        }

        onWindowRaised: {
            console.log("nano-home: window raised \"" + window.title + "\"")
            windowToFront(window.windowId)
        }

        onWindowRemoved: {
            console.log("nano-home: window removed \"" + window.title + "\"")
            var w = window.userData
            if (comp.topmostWindow == w)
                setCurrentWindow(comp.homeWindow)
            if (comp.topmostApplicationWindow == w)
                comp.topmostApplicationWindow = null
            if (w)
                w.destroy()
        }

        screenOrientation: Qt.PortraitOrientation
    }
}
