// About this iPod: what runs, memory, uptime (read from /proc, read-only).
// SPDX-License-Identifier: MIT
import QtQuick 2.6

Rectangle {
    id: root
    width: 240; height: 432
    color: "#0b1a24"
    property string mem: ""
    property string up: ""
    property string kernel: ""
    property int refreshes: 0

    function read(path, cb) {
        var x = new XMLHttpRequest()
        x.onreadystatechange = function() { if (x.readyState === XMLHttpRequest.DONE) cb(x.responseText) }
        x.open("GET", "file://" + path)
        x.send()
    }
    function refresh() {
        read("/proc/meminfo", function(t) {
            var v = {}
            t.split("\n").forEach(function(l) { var m = l.match(/^(\w+):\s+(\d+)/); if (m) v[m[1]] = parseInt(m[2]) })
            root.mem = "RAM for programs: " + (v.MemTotal / 1024).toFixed(1) + " MB\n"
                     + "Free now: " + (v.MemAvailable / 1024).toFixed(1) + " MB\n"
                     + "Compressed swap used: " + ((v.SwapTotal - v.SwapFree) / 1024).toFixed(1)
                     + " of " + (v.SwapTotal / 1024).toFixed(0) + " MB"
        })
        read("/proc/uptime", function(t) {
            var s = Math.floor(parseFloat(t))
            root.up = "Up " + Math.floor(s / 60) + " min " + (s % 60) + " s"
        })
        root.refreshes++
        console.log("about: refresh " + root.refreshes)
    }
    Component.onCompleted: {
        read("/proc/version", function(t) { root.kernel = t.split(" ").slice(0, 3).join(" ") })
        refresh()
    }
    Timer { interval: 3000; running: true; repeat: true; onTriggered: root.refresh() }

    Column {
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 14 }
        spacing: 10
        Text { text: "About this iPod"; color: "#5fd3c8"; font.pixelSize: 20 }
        Text { width: parent.width; wrapMode: Text.WordWrap; color: "white"; font.pixelSize: 11
               text: "iPod nano 7th generation\nSailfish OS's open parts (Nemo): the lipstick compositor, Qt 5.15 with software drawing, on Linux 6.18" }
        Text { width: parent.width; wrapMode: Text.WordWrap; color: "#a0b8c0"; font.pixelSize: 10; text: root.kernel }
        Rectangle { width: parent.width; height: 1; color: "#30ffffff" }
        Text { width: parent.width; wrapMode: Text.WordWrap; color: "white"; font.pixelSize: 11; text: root.mem }
        Text { color: "white"; font.pixelSize: 11; text: root.up }
        Rectangle { width: parent.width; height: 1; color: "#30ffffff" }
        Text { width: parent.width; wrapMode: Text.WordWrap; color: "#a0b8c0"; font.pixelSize: 10
               text: "Runs from a read-only image file on the iPod. Every change stays in RAM and is gone at the next start. Nothing is written to the iPod.\n\nNot included: Jolla's closed Silica UI, Sailfish home and Jolla apps.\n\nHome: home screen. Power: close this app. Hold Home 2 s: back to the iPod." }
    }
    MouseArea { anchors.fill: parent; onClicked: root.refresh() }
}
