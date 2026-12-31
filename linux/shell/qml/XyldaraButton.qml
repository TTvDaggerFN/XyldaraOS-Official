// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
import QtQuick

Rectangle {
    id: btn
    property string label: ""
    property string glyph: ""
    property bool primary: false
    property bool hovered: hover.containsMouse
    signal clicked()

    implicitWidth: row.implicitWidth + 34
    implicitHeight: 38
    radius: 9
    color: primary ? (hovered ? "#E23636" : "#D62B2B")
                   : (hovered ? "#2E3540" : "#232830")
    border.width: 1
    border.color: primary ? "#F05A5A" : (hovered ? "#3E4754" : "#343B46")
    scale: hovered ? 1.03 : 1.0

    Behavior on scale { NumberAnimation { duration: 120; easing.type: Easing.OutCubic } }
    Behavior on color { ColorAnimation { duration: 120 } }

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 8
        Text {
            visible: btn.glyph !== ""
            text: btn.glyph
            color: btn.primary ? "#FFFFFF" : "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 14
            font.weight: Font.Bold
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            text: btn.label
            color: "#F2F4F7"
            font.family: "DejaVu Sans"
            font.pixelSize: 13
            font.weight: Font.DemiBold
            font.letterSpacing: 0.3
            anchors.verticalCenter: parent.verticalCenter
        }
    }

    MouseArea {
        id: hover
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: btn.clicked()
    }
}
