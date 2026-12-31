// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
import QtQuick

Rectangle {
    id: chip
    property string label: ""
    property color dotColor: "#D62B2B"
    property color textColor: "#AEB6C2"

    implicitWidth: chipRow.implicitWidth + 22
    implicitHeight: 26
    radius: 13
    color: "#1B2027"
    border.width: 1
    border.color: "#2C333D"

    Row {
        id: chipRow
        anchors.centerIn: parent
        spacing: 7
        Rectangle {
            width: 6
            height: 6
            radius: 3
            color: chip.dotColor
            anchors.verticalCenter: parent.verticalCenter
        }
        Text {
            text: chip.label
            color: chip.textColor
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
            font.letterSpacing: 0.4
            anchors.verticalCenter: parent.verticalCenter
        }
    }
}
