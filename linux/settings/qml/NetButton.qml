// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Small action button used by the Xyldara Control network and audio panes.
import QtQuick

Rectangle {
    id: btn
    property string label: ""
    property bool primary: false
    property bool enabled: true
    signal clicked()

    implicitWidth: btnLabel.implicitWidth + 26
    implicitHeight: 30
    radius: 8
    opacity: enabled ? 1.0 : 0.45
    color: primary ? (mouse.containsMouse && enabled ? "#E23636" : "#D62B2B")
                   : (mouse.containsMouse && enabled ? "#2E3540" : "#232830")
    border.width: 1
    border.color: primary ? "#F05A5A" : (mouse.containsMouse && enabled ? "#3E4754" : "#343B46")

    Text {
        id: btnLabel
        anchors.centerIn: parent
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
