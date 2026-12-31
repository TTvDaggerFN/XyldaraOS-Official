// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// XYR Sample 0.1.0: sample .xyldara application for the Xyldara Runtime (XYR).
// Shows the identity, permissions, and signature state passed by xyldara-xyr.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 600
    height: 380
    visible: true
    title: "XYR Sample"
    color: "#0B0C0E"

    property color cPanel: "#171A1F"
    property color cRaised: "#232830"
    property color cMetal: "#AEB6C2"
    property color cMetalDim: "#6E7783"
    property color cSilver: "#C9D0DA"
    property color cRed: "#D62B2B"
    property color cWhite: "#F2F4F7"

    Rectangle {
        x: 0; y: 0; width: win.width; height: 3
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0.0; color: "#EE5A5A" }
            GradientStop { position: 0.4; color: "#D62B2B" }
            GradientStop { position: 0.72; color: "#C9D0DA" }
            GradientStop { position: 1.0; color: "#232830" }
        }
    }

    // Angular geometric X emblem tile.
    Rectangle {
        x: 28; y: 28; width: 48; height: 48; radius: 10
        color: win.cPanel
        border.color: "#3A424E"; border.width: 1
        Rectangle {
            width: 10; height: 42; radius: 1; antialiasing: true
            anchors.centerIn: parent; rotation: 38
            gradient: Gradient {
                GradientStop { position: 0.0; color: "#F2F4F7" }
                GradientStop { position: 0.45; color: "#C3CAD4" }
                GradientStop { position: 0.55; color: "#8E98A6" }
                GradientStop { position: 1.0; color: "#6E7783" }
            }
        }
        Rectangle {
            width: 10; height: 42; radius: 1; antialiasing: true
            anchors.centerIn: parent; rotation: -38
            gradient: Gradient {
                GradientStop { position: 0.0; color: "#F2F4F7" }
                GradientStop { position: 0.45; color: "#C3CAD4" }
                GradientStop { position: 0.55; color: "#8E98A6" }
                GradientStop { position: 1.0; color: "#6E7783" }
            }
        }
        Rectangle {
            width: 9; height: 9; antialiasing: true
            anchors.centerIn: parent; rotation: 45
            color: win.cRed
        }
    }

    Text {
        x: 92; y: 25; text: "XYR SAMPLE APP"
        color: win.cWhite; font.family: "DejaVu Sans"; font.pixelSize: 21; font.bold: true
        font.letterSpacing: 2
    }
    Text {
        x: 92; y: 58; text: "Xyldara Runtime 0.1 · " + (xyrAppVersion || "0.1.0")
        color: win.cMetal; font.family: "DejaVu Sans"; font.pixelSize: 12
    }
    Text {
        x: 92; y: 76; text: "BEYOND THE EXPECTED."
        color: win.cMetalDim; font.family: "DejaVu Sans"; font.pixelSize: 10; font.letterSpacing: 1.5
    }

    Rectangle {
        x: 28; y: 112; width: win.width - 56; height: 196; radius: 14
        color: win.cPanel
        border.color: "#2C333D"; border.width: 1
        Rectangle { x: 0; y: 0; width: parent.width; height: 1; color: win.cRed; opacity: 0.9 }

        Text {
            x: 20; y: 16; text: "RUNNING INSIDE THE XYR SANDBOX"
            color: win.cSilver; font.family: "DejaVu Sans"; font.pixelSize: 10; font.letterSpacing: 1.4
        }

        Row {
            x: 20; y: 44; spacing: 16
            Text {
                width: 112; text: "APPLICATION"
                color: win.cMetalDim; font.family: "DejaVu Sans"; font.pixelSize: 10; font.letterSpacing: 1
            }
            Text {
                text: xyrAppId || "unknown"
                color: win.cWhite; font.family: "DejaVu Sans"; font.pixelSize: 12
            }
        }
        Row {
            x: 20; y: 70; spacing: 16
            Text {
                width: 112; text: "NAME"
                color: win.cMetalDim; font.family: "DejaVu Sans"; font.pixelSize: 10; font.letterSpacing: 1
            }
            Text {
                text: xyrAppName || "XYR Sample"
                color: win.cWhite; font.family: "DejaVu Sans"; font.pixelSize: 12
            }
        }
        Row {
            x: 20; y: 96; spacing: 16
            Text {
                width: 112; text: "PERMISSIONS"
                color: win.cMetalDim; font.family: "DejaVu Sans"; font.pixelSize: 10; font.letterSpacing: 1
            }
            Text {
                text: (xyrPermissions && xyrPermissions.length) ? xyrPermissions : "none"
                color: win.cWhite; font.family: "DejaVu Sans"; font.pixelSize: 12
            }
        }
        Row {
            x: 20; y: 122; spacing: 16
            Text {
                width: 112; text: "SANDBOX"
                color: win.cMetalDim; font.family: "DejaVu Sans"; font.pixelSize: 10; font.letterSpacing: 1
            }
            Text {
                text: "bubblewrap · read-only /usr · Wayland socket only"
                color: win.cMetal; font.family: "DejaVu Sans"; font.pixelSize: 12
            }
        }
        Row {
            x: 20; y: 148; spacing: 16
            Text {
                width: 112; text: "SIGNATURE"
                color: win.cMetalDim; font.family: "DejaVu Sans"; font.pixelSize: 10; font.letterSpacing: 1
            }
            Text {
                text: (xyrSigned || "unsigned") + " · platform " + (xyrPlatform || "wayland")
                color: win.cWhite; font.family: "DejaVu Sans"; font.pixelSize: 12
            }
        }
    }

    Rectangle {
        x: 28; y: 326; width: 7; height: 7; radius: 1; rotation: 45; antialiasing: true
        color: win.cRed
    }
    Text {
        x: 46; y: 322; text: "XYLDARA OS · XYLDARA RUNTIME (XYR) · SIGNED .XYLDARA SAMPLE"
        color: win.cMetalDim; font.family: "DejaVu Sans"; font.pixelSize: 9; font.letterSpacing: 1.2
    }
}
