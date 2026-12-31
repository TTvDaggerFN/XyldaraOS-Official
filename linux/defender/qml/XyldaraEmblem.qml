// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// XYLDARA OS angular geometric X emblem: two angled brushed-titanium bars
// crossed with a crimson diamond core. Matches branding/xyldara-emblem.svg.
import QtQuick

Item {
    id: emblem
    property real size: 24
    property color metalColor: "#F2F4F7"
    property color metalDimColor: "#8E98A6"
    property color accentColor: "#D62B2B"
    property bool showCore: true
    implicitWidth: size
    implicitHeight: size

    Rectangle {
        width: emblem.size * 0.22
        height: emblem.size * 0.98
        radius: 1
        antialiasing: true
        anchors.centerIn: parent
        rotation: 38
        gradient: Gradient {
            GradientStop { position: 0.0; color: emblem.metalColor }
            GradientStop { position: 0.5; color: emblem.metalDimColor }
            GradientStop { position: 1.0; color: emblem.metalDimColor }
        }
    }
    Rectangle {
        width: emblem.size * 0.22
        height: emblem.size * 0.98
        radius: 1
        antialiasing: true
        anchors.centerIn: parent
        rotation: -38
        gradient: Gradient {
            GradientStop { position: 0.0; color: emblem.metalDimColor }
            GradientStop { position: 0.45; color: emblem.metalColor }
            GradientStop { position: 1.0; color: emblem.metalDimColor }
        }
    }
    Rectangle {
        visible: emblem.showCore
        width: emblem.size * 0.20
        height: emblem.size * 0.20
        antialiasing: true
        anchors.centerIn: parent
        rotation: 45
        color: emblem.accentColor
    }
}
