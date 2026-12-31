// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Store 0.1.0 window: signed repository catalog with row actions for
// install, update, and remove. The backend (C++ invokables `store.refresh()`
// and `store.act(id, action)`) returns compact JSON strings.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1000
    height: 560
    visible: true
    title: "Xyldara Store"
    color: "#101317"

    property var packages: []
    property string summary: "Loading signed repositories..."
    property string lastRefresh: "--:--:--"
    property string statusMessage: ""
    property bool statusOk: true
    property string hintText: "Packages are verified with XYR before install. Installs stay in memory for this live session."

    function reload(clearStatus) {
        var r = JSON.parse(store.refresh())
        packages = r.packages || []
        summary = r.summary || ""
        lastRefresh = r.updated || "--:--:--"
        if (r.ok !== true) {
            statusMessage = r.message || "Catalog error"
            statusOk = false
        } else if (clearStatus === true) {
            statusMessage = ""
            statusOk = true
        }
    }

    function refreshNow() {
        reload(true)
        if (statusOk) {
            statusMessage = "Catalog refreshed from signed repositories."
            statusOk = true
        }
    }

    function act(id, action) {
        var r = JSON.parse(store.act(id, action))
        statusOk = r.ok === true
        statusMessage = r.message || ""
        reload(false)
    }

    Component.onCompleted: reload(true)

    Rectangle {
        anchors.fill: parent
        color: "#101317"
    }

    // Header (58 px)
    Rectangle {
        id: header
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
            text: "Xyldara Store"
            color: "#F2F4F7"
            font.family: "DejaVu Sans"
            font.pixelSize: 18
            font.weight: Font.DemiBold
        }
        Rectangle {
            x: 212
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
            anchors.right: refreshButton.left
            anchors.rightMargin: 14
            anchors.verticalCenter: parent.verticalCenter
            text: win.lastRefresh.length > 0 ? "Updated " + win.lastRefresh : ""
            color: "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }
        Rectangle {
            id: refreshButton
            x: 876
            y: 13
            width: 104
            height: 32
            radius: 8
            color: refreshMouse.containsMouse ? "#2E3540" : "#232830"
            border.width: 1
            border.color: refreshMouse.containsMouse ? "#3E4754" : "#343B46"
            Text {
                anchors.centerIn: parent
                text: "Refresh"
                color: "#F2F4F7"
                font.family: "DejaVu Sans"
                font.pixelSize: 12
                font.weight: Font.DemiBold
            }
            MouseArea {
                id: refreshMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: win.refreshNow()
            }
        }
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: "#232830"
        }
    }

    // Summary bar (y 58..96)
    Rectangle {
        x: 0
        y: 58
        width: parent.width
        height: 38
        color: "#13171C"
        Text {
            x: 24
            anchors.verticalCenter: parent.verticalCenter
            text: win.summary
            color: "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 12
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            text: "Index signature: Ed25519 · Trusted keys: /etc/xyldara/store/trusted"
            color: "#6E7783"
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

    // Package list: rows x=24 w=952, top=108, height 96, spacing 10.
    Item {
        id: listArea
        x: 24
        y: 108
        width: 952
        height: 330
        clip: true

        Repeater {
            model: win.packages
            delegate: Rectangle {
                id: row
                property var pkg: modelData
                property bool installed: pkg.status === "installed"
                property bool hasUpdate: pkg.status === "update"
                x: 0
                y: index * 106
                width: 952
                height: 96
                radius: 10
                color: "#171A1F"
                border.width: 1
                border.color: "#232830"

                Rectangle {
                    x: 16
                    y: 20
                    width: 56
                    height: 56
                    radius: 12
                    color: "#232830"
                    border.width: 1
                    border.color: "#343B46"
                    XyldaraEmblem {
                        anchors.centerIn: parent
                        size: 26
                    }
                }

                Text {
                    x: 88
                    y: 14
                    width: 560
                    text: row.pkg.name
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Text {
                    x: 88
                    y: 38
                    width: 600
                    text: row.pkg.description && row.pkg.description.length > 0
                          ? row.pkg.description
                          : row.pkg.id + " · version " + row.pkg.version
                    color: "#AEB6C2"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }
                Row {
                    x: 88
                    y: 64
                    spacing: 6
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: row.pkg.id
                        color: "#6E7783"
                        font.family: "DejaVu Sans"
                        font.pixelSize: 11
                    }
                    Rectangle {
                        width: permText.implicitWidth + 14
                        height: 20
                        radius: 6
                        color: "#1F242B"
                        border.width: 1
                        border.color: "#343B46"
                        Text {
                            id: permText
                            anchors.centerIn: parent
                            text: "v" + row.pkg.version
                            color: "#AEB6C2"
                            font.family: "DejaVu Sans"
                            font.pixelSize: 10
                        }
                    }
                    Repeater {
                        model: row.pkg.permissions || []
                        delegate: Rectangle {
                            width: permLabel.implicitWidth + 14
                            height: 20
                            radius: 6
                            color: "#1F242B"
                            border.width: 1
                            border.color: "#343B46"
                            Text {
                                id: permLabel
                                anchors.centerIn: parent
                                text: modelData
                                color: "#AEB6C2"
                                font.family: "DejaVu Sans"
                                font.pixelSize: 10
                            }
                        }
                    }
                }

                // State badge above the row button, right aligned with it.
                Rectangle {
                    x: 848
                    y: 8
                    width: 112
                    height: 20
                    radius: 6
                    color: row.installed ? "#15261F" : (row.hasUpdate ? "#2B1717" : "#1F242B")
                    border.width: 1
                    border.color: row.installed ? "#2B5A45" : (row.hasUpdate ? "#5A2A2A" : "#343B46")
                    Text {
                        anchors.centerIn: parent
                        text: row.installed ? "Installed " + row.pkg.installedVersion
                                            : (row.hasUpdate ? "Update " + row.pkg.version : "Available")
                        color: row.installed ? "#4CC38A" : (row.hasUpdate ? "#F05A5A" : "#AEB6C2")
                        font.family: "DejaVu Sans"
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                    }
                }

                // Row button: 112x36 at right margin 16, center content
                // (904, 156 + index*106) -> screen (1044, 264 + index*106).
                StoreButton {
                    x: 824
                    y: 30
                    label: row.installed ? "Remove" : (row.hasUpdate ? "Update" : "Install")
                    primary: !row.installed
                    onClicked: win.act(row.pkg.id, row.installed ? "remove" : "install")
                }
            }
        }

        Text {
            visible: win.packages.length === 0
            anchors.centerIn: parent
            text: win.statusMessage.length > 0 ? win.statusMessage : "No packages in the signed repositories."
            color: "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 13
        }
    }

    // Status line
    Text {
        x: 24
        y: 444
        width: 952
        text: win.statusMessage.length > 0 ? win.statusMessage
                                           : (win.statusOk ? win.hintText : "Store error")
        color: win.statusMessage.length > 0 ? (win.statusOk ? "#4CC38A" : "#F05A5A")
                                            : "#6E7783"
        font.family: "DejaVu Sans"
        font.pixelSize: 12
        elide: Text.ElideRight
    }

    // Footer
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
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
            text: "Install, update, and remove need root · Sources: /etc/xyldara/store/sources.conf"
            color: "#6E7783"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            text: "XYLDARA OS 0.7.0"
            color: "#6E7783"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }
    }
}
