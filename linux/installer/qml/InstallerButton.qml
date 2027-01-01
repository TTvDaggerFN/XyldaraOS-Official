// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Action button used by the Xyldara Installer window (Install XYLDARA OS).
// Fixed size so the mouse target stays stable.
import QtQuick

Rectangle {
    id: btn
    property string label: ""
    property bool primary: false
    property bool enabled: true
    signal clicked()

    implicitWidth: 180
    implicitHeight: 34
    radius: 8
    opacity: enabled ? 1.0 : 0.45
    color: primary ? (mouse.containsMouse && enabled ? "#E23636" : "#D62B2B")
                   : (mouse.containsMouse && enabled ? "#2E3540" : "#232830")
    border.width: 1
    border.color: primary ? "#F05A5A" : (mouse.containsMouse && enabled ? "#3E4754" : "#343B46")

    Text {
        anchors.centerIn: parent
        width: parent.width - 12
        elide: Text.ElideRight
        horizontalAlignment: Text.AlignHCenter
        text: btn.label
        color: "#F2F4F7"
        font.family: "DejaVu Sans"
        font.pixelSize: 12
        font.weight: Font.DemiBold
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        enabled: btn.enabled
        cursorShape: Qt.PointingHandCursor
        onClicked: btn.clicked()
    }
}
