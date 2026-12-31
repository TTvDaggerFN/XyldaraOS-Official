// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Defender 0.1.0 window: scan a folder with the signed signature
// database, quarantine or restore detected files, and run the signed
// integrity check. The backend (C++ invokables) returns compact JSON strings.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1000
    height: 560
    visible: true
    title: "Xyldara Defender"
    color: "#101317"

    property var detections: []
    property var quarantineEntries: []
    property string scanPath: ""
    property int ruleCount: 0
    property int integrityFiles: 0
    property string statusMessage: "Loading..."
    property bool statusOk: true

    function applyResult(r) {
        if (r.detections !== undefined) detections = r.detections || []
        if (r.quarantine !== undefined) quarantineEntries = r.quarantine || []
        if (r.scanPath !== undefined) scanPath = r.scanPath || ""
        if (r.rules !== undefined) ruleCount = r.rules || 0
        if (r.integrityFiles !== undefined) integrityFiles = r.integrityFiles || 0
        statusOk = r.statusOk !== undefined ? r.statusOk === true : r.ok === true
        statusMessage = r.message || ""
    }
    function doScan() { applyResult(JSON.parse(defender.scan())) }
    function doIntegrity() { applyResult(JSON.parse(defender.checkIntegrity())) }
    function doQuarantine(path, rule) { applyResult(JSON.parse(defender.quarantineFile(path, rule))) }
    function doRestore(id) { applyResult(JSON.parse(defender.restoreEntry(id))) }
    function baseName(p) {
        var parts = p.split("/")
        return parts[parts.length - 1]
    }

    Component.onCompleted: applyResult(JSON.parse(defender.refresh()))

    Rectangle {
        anchors.fill: parent
        color: "#101317"
    }

    // Header (58 px)
    Rectangle {
        x: 0
        y: 0
        width: parent.width
        height: 58
        color: "#171A1F"

        XyldaraEmblem {
            x: 24
            anchors.verticalCenter: parent.verticalCenter
            size: 28
        }
        Text {
            x: 62
            anchors.verticalCenter: parent.verticalCenter
            text: "Xyldara Defender"
            color: "#F2F4F7"
            font.family: "DejaVu Sans"
            font.pixelSize: 18
            font.weight: Font.DemiBold
        }
        Rectangle {
            x: 244
            anchors.verticalCenter: parent.verticalCenter
            width: versionText.implicitWidth + 20
            height: 24
            radius: 12
            color: "#232830"
            border.width: 1
            border.color: "#343B46"
            Text {
                id: versionText
                anchors.centerIn: parent
                text: "0.1.0 Developer Preview"
                color: "#AEB6C2"
                font.family: "DejaVu Sans"
                font.pixelSize: 11
            }
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            text: "Signed local signatures · offline"
            color: "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: "#232830"
        }
    }

    // Action bar (y 58..106)
    Rectangle {
        x: 0
        y: 58
        width: parent.width
        height: 48
        color: "#14171C"

        Text {
            x: 24
            anchors.verticalCenter: parent.verticalCenter
            text: win.detections.length + " detections · " + win.quarantineEntries.length + " quarantined"
            color: "#F2F4F7"
            font.family: "DejaVu Sans"
            font.pixelSize: 12
            font.weight: Font.DemiBold
        }
        DefenderButton {
            x: 732
            y: 8
            width: 128
            label: "Integrity check"
            onClicked: win.doIntegrity()
        }
        DefenderButton {
            x: 876
            y: 8
            width: 104
            label: "Scan"
            primary: true
            onClicked: win.doScan()
        }
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: "#232830"
        }
    }

    // Detections panel (x 16..616, y 118..498)
    Rectangle {
        x: 16
        y: 118
        width: 600
        height: 380
        radius: 10
        color: "#14171C"
        border.width: 1
        border.color: "#232830"

        Text {
            x: 16
            y: 14
            text: "Detections"
            color: "#F2F4F7"
            font.family: "DejaVu Sans"
            font.pixelSize: 13
            font.weight: Font.DemiBold
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 16
            y: 15
            text: "Scan folder: " + win.scanPath
            color: "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 10
            elide: Text.ElideMiddle
            width: 380
            horizontalAlignment: Text.AlignRight
        }
        Text {
            visible: win.detections.length === 0
            x: 16
            y: 200
            width: parent.width - 32
            text: "No detections. Click Scan to check the scan folder."
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 12
            horizontalAlignment: Text.AlignHCenter
        }
        Repeater {
            model: win.detections
            delegate: Rectangle {
                x: 12
                y: 40 + index * 64
                width: 576
                height: 56
                radius: 8
                color: "#1B1F25"
                border.width: 1
                border.color: "#2A3038"

                Text {
                    x: 14
                    y: 8
                    width: 420
                    elide: Text.ElideRight
                    text: modelData.name + "  ·  " + modelData.rule
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                }
                Text {
                    x: 14
                    y: 31
                    width: 430
                    elide: Text.ElideMiddle
                    text: modelData.path
                    color: "#AEB6C2"
                    font.family: "DejaVu Sans Mono"
                    font.pixelSize: 10
                }
                DefenderButton {
                    x: 452
                    y: 12
                    width: 112
                    label: "Quarantine"
                    primary: true
                    onClicked: win.doQuarantine(modelData.path, modelData.rule)
                }
            }
        }
    }

    // Quarantine panel (x 632..984, y 118..498)
    Rectangle {
        x: 632
        y: 118
        width: 352
        height: 380
        radius: 10
        color: "#14171C"
        border.width: 1
        border.color: "#232830"

        Text {
            x: 16
            y: 14
            text: "Quarantine"
            color: "#F2F4F7"
            font.family: "DejaVu Sans"
            font.pixelSize: 13
            font.weight: Font.DemiBold
        }
        Text {
            visible: win.quarantineEntries.length === 0
            x: 16
            y: 200
            width: parent.width - 32
            text: "Quarantine is empty."
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 12
            horizontalAlignment: Text.AlignHCenter
        }
        Repeater {
            model: win.quarantineEntries
            delegate: Rectangle {
                x: 12
                y: 40 + index * 64
                width: 328
                height: 56
                radius: 8
                color: "#1B1F25"
                border.width: 1
                border.color: "#2A3038"

                Text {
                    x: 12
                    y: 8
                    width: 198
                    elide: Text.ElideRight
                    text: win.baseName(modelData.original)
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                }
                Text {
                    x: 12
                    y: 31
                    width: 198
                    elide: Text.ElideRight
                    text: modelData.sha256.substring(0, 20)
                    color: "#AEB6C2"
                    font.family: "DejaVu Sans Mono"
                    font.pixelSize: 10
                }
                DefenderButton {
                    x: 222
                    y: 12
                    width: 96
                    label: "Restore"
                    onClicked: win.doRestore(modelData.id)
                }
            }
        }
    }

    // Footer (y 516..560)
    Rectangle {
        x: 0
        y: 516
        width: parent.width
        height: 44
        color: "#171A1F"

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            height: 1
            color: "#232830"
        }
        Text {
            x: 24
            anchors.verticalCenter: parent.verticalCenter
            width: 700
            elide: Text.ElideRight
            text: win.statusMessage
            color: win.statusOk ? "#4CC38A" : "#F05A5A"
            font.family: "DejaVu Sans"
            font.pixelSize: 12
            font.weight: Font.DemiBold
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            text: "Local only · " + win.ruleCount + " rules · " + win.integrityFiles + " baseline files"
            color: "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 10
        }
    }
}
