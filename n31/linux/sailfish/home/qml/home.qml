// nano-home: Home and the app grid (iPod nano 7G, 240 x 432).
// SPDX-License-Identifier: MIT
import QtQuick 2.6
import QtQuick.Window 2.1
import org.nemomobile.lipstick 0.1

Item {
    id: home
    width: 240
    height: 432

    readonly property color accent: "#5fd3c8"
    readonly property color dim: "#a0b8c0"

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: "#1d4a5a" }
            GradientStop { position: 0.55; color: "#0e2530" }
            GradientStop { position: 1.0; color: "#05090c" }
        }
    }

    property date now: new Date()
    Timer { interval: 10000; running: true; repeat: true; triggeredOnStart: true; onTriggered: home.now = new Date() }

    // status bar
    Item {
        id: status
        z: 2
        width: parent.width
        height: 18
        Text { x: 8; anchors.verticalCenter: parent.verticalCenter; color: "white"; font.pixelSize: 11
               text: Qt.formatTime(home.now, "hh:mm") }
        Text { anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
               color: home.dim; font.pixelSize: 10; text: "Nemo on iPod nano" }
    }

    LauncherModel {
        id: launcher
        directories: ["/usr/share/applications"]
        onItemCountChanged: console.log("nano-home: " + itemCount + " apps")
        Component.onCompleted: console.log("nano-home: " + itemCount + " apps")
    }

    function iconColor(name) {
        var c = ["#e0705c", "#5fa8e0", "#7cc46e", "#d9b44a", "#b07ad8", "#4fc4b8", "#e07aa8"]
        var h = 0
        for (var i = 0; i < name.length; i++) h = (h * 31 + name.charCodeAt(i)) % 997
        return c[h % c.length]
    }

    Connections {
        target: nanoKeys
        function onHomePressed() { pages.positionViewAtBeginning(); pages.currentIndex = 0 }
    }

    // two pages, Home on top, the app grid below: swipe up for apps
    ListView {
        id: pages
        anchors { fill: parent; topMargin: status.height }
        orientation: ListView.Vertical
        snapMode: ListView.SnapOneItem
        highlightRangeMode: ListView.StrictlyEnforceRange
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        model: 2
        onCurrentIndexChanged: console.log("nano-home: page " + (currentIndex === 0 ? "home" : "apps"))
        delegate: Loader {
            width: pages.width
            height: pages.height
            sourceComponent: index === 0 ? homePage : appsPage
        }
    }

    Component {
        id: homePage
        Item {
            Column {
                anchors { top: parent.top; topMargin: 26; horizontalCenter: parent.horizontalCenter }
                spacing: 2
                Text { anchors.horizontalCenter: parent.horizontalCenter; color: "white"; font.pixelSize: 54
                       font.weight: Font.Light; text: Qt.formatTime(home.now, "hh:mm") }
                Text { anchors.horizontalCenter: parent.horizontalCenter; color: home.accent; font.pixelSize: 13
                       text: Qt.formatDate(home.now, "dddd d MMMM") }
            }
            Text {
                id: openTitle
                x: 12; y: 136
                color: home.dim; font.pixelSize: 11
                text: openApps.count ? "Open apps" : "No open apps"
            }
            GridView {
                id: openApps
                anchors { top: openTitle.bottom; topMargin: 6; left: parent.left; right: parent.right; leftMargin: 8; rightMargin: 8 }
                height: 2 * cellHeight
                cellWidth: width / 2
                cellHeight: 104
                interactive: false
                model: WindowModel { id: windows }
                delegate: Item {
                    width: openApps.cellWidth
                    height: openApps.cellHeight
                    Rectangle {
                        anchors { fill: parent; margins: 4 }
                        radius: 6
                        color: "#30ffffff"
                        border.color: "#50ffffff"
                        Text {
                            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 6 }
                            color: "white"; font.pixelSize: 11; elide: Text.ElideRight
                            text: model.title ? model.title : "App"
                        }
                        Rectangle {
                            anchors { top: parent.top; horizontalCenter: parent.horizontalCenter; topMargin: 14 }
                            width: 40; height: 40; radius: 20
                            color: home.iconColor(model.title ? model.title : "?")
                            Text { anchors.centerIn: parent; color: "white"; font.pixelSize: 20; font.bold: true
                                   text: (model.title ? model.title : "?").charAt(0).toUpperCase() }
                        }
                        MouseArea {
                            anchors.fill: parent
                            onClicked: { console.log("nano-home: to front " + model.title); Lipstick.compositor.windowToFront(model.window) }
                        }
                    }
                }
            }
            Text {
                anchors { bottom: parent.bottom; bottomMargin: 10; horizontalCenter: parent.horizontalCenter }
                color: home.dim; font.pixelSize: 10
                horizontalAlignment: Text.AlignHCenter
                text: "Swipe up for apps\nHome: back here   Power: close app"
            }
        }
    }

    Component {
        id: appsPage
        Item {
            Text { x: 12; y: 8; color: home.dim; font.pixelSize: 11; text: "Apps" }
            GridView {
                id: grid
                // only scrolls when the apps do not fit, so the swipe down to Home works
                interactive: contentHeight > height
                anchors { fill: parent; topMargin: 28; leftMargin: 6; rightMargin: 6 }
                cellWidth: width / 3
                cellHeight: 86
                clip: true
                model: launcher
                delegate: Item {
                    width: grid.cellWidth
                    height: grid.cellHeight
                    Rectangle {
                        id: icon
                        anchors { top: parent.top; topMargin: 6; horizontalCenter: parent.horizontalCenter }
                        width: 48; height: 48; radius: 24
                        color: home.iconColor(model.object.title)
                        opacity: model.object.isLaunching ? 0.5 : 1
                        Image { anchors.centerIn: parent; width: 32; height: 32; sourceSize: Qt.size(32, 32)
                                source: model.object.iconId.indexOf("/") === 0 ? "file://" + model.object.iconId : ""
                                visible: status === Image.Ready }
                        Text { anchors.centerIn: parent; color: "white"; font.pixelSize: 22; font.bold: true
                               visible: model.object.iconId.indexOf("/") !== 0
                               text: model.object.title.charAt(0).toUpperCase() }
                    }
                    Text {
                        anchors { top: icon.bottom; topMargin: 4; horizontalCenter: parent.horizontalCenter }
                        width: parent.width - 4
                        horizontalAlignment: Text.AlignHCenter
                        color: "white"; font.pixelSize: 10; elide: Text.ElideRight
                        text: model.object.title
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            console.log("nano-home: launch " + model.object.title)
                            model.object.launchApplication()
                        }
                    }
                }
            }
        }
    }
}
