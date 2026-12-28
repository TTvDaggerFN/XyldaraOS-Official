// SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
// YeeYeeOS Shell 0.6.0: first desktop shell screen (Wayland + Qt 6/QML).
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1280
    height: 800
    visible: true
    visibility: Window.FullScreen
    color: "#0B0C0E"
    title: "YeeYeeOS Shell"

    Item {
        id: root
        anchors.fill: parent
        focus: true

        // Brand tokens (docs/BRANDING.md)
        property color cBlack: "#0B0C0E"
        property color cGraphite: "#171A1F"
        property color cRaised: "#232830"
        property color cMetal: "#AEB6C2"
        property color cMetalDim: "#6E7783"
        property color cRed: "#D62B2B"
        property color cWhite: "#F2F4F7"

        property date now: new Date()
        property bool menuOpen: false
        property bool powerOpen: false
        property string platformLabel: shellPlatform
        property string timeText: Qt.formatTime(now, "HH:mm")
        property string dateLong: Qt.formatDate(now, "dddd, d MMMM yyyy")
        property string dateShort: Qt.formatDate(now, "ddd d MMM")
        property string greeting: {
            var h = now.getHours();
            if (h < 5) return "Good night";
            if (h < 12) return "Good morning";
            if (h < 18) return "Good afternoon";
            return "Good evening";
        }

        Component.onCompleted: root.forceActiveFocus()

        Keys.onPressed: function(event) {
            if (event.key === Qt.Key_Escape) {
                root.menuOpen = false;
                root.powerOpen = false;
                event.accepted = true;
            } else if (event.key === Qt.Key_Meta || event.key === Qt.Key_Menu || event.key === Qt.Key_F10) {
                root.powerOpen = false;
                root.menuOpen = !root.menuOpen;
                event.accepted = true;
            }
        }

        Timer {
            interval: 1000
            running: true
            repeat: true
            onTriggered: root.now = new Date()
        }

        // Backdrop.
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0.0; color: "#12151B" }
                GradientStop { position: 0.55; color: "#0D0F13" }
                GradientStop { position: 1.0; color: "#0B0C0E" }
            }
        }

        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.top: parent.top
            anchors.topMargin: -130
            width: Math.min(root.width * 0.62, 820)
            height: 300
            gradient: Gradient {
                GradientStop { position: 0.0; color: "#33D62B2B" }
                GradientStop { position: 1.0; color: "#00D62B2B" }
            }
        }

        // Fine technical grid texture.
        Item {
            id: grid
            anchors.fill: parent
            opacity: 0.035
            Repeater {
                model: 32
                Rectangle {
                    x: index * (grid.width / 32)
                    width: 1
                    height: grid.height
                    color: "#FFFFFF"
                }
            }
            Repeater {
                model: 20
                Rectangle {
                    y: index * (grid.height / 20)
                    width: grid.width
                    height: 1
                    color: "#FFFFFF"
                }
            }
        }

        // Click on empty desktop closes open panels.
        MouseArea {
            anchors.fill: parent
            onClicked: {
                root.menuOpen = false;
                root.powerOpen = false;
            }
        }

        // Top bar.
        Rectangle {
            id: topBar
            z: 5
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 52
            color: "#E60F1115"

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: "#262C35"
            }

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 24
                anchors.verticalCenter: parent.verticalCenter
                spacing: 12

                Rectangle {
                    width: 24
                    height: 24
                    radius: 6
                    color: root.cRed
                    anchors.verticalCenter: parent.verticalCenter
                    Text {
                        anchors.centerIn: parent
                        text: "Y"
                        color: "#FFFFFF"
                        font.family: "DejaVu Sans"
                        font.pixelSize: 14
                        font.weight: Font.Bold
                    }
                }
                Text {
                    text: "YeeYeeOS"
                    color: root.cWhite
                    font.family: "DejaVu Sans"
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.4
                    anchors.verticalCenter: parent.verticalCenter
                }
                Rectangle {
                    width: 1
                    height: 16
                    color: "#343B46"
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: "Developer Preview 0.6.0"
                    color: root.cMetalDim
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            Row {
                anchors.right: parent.right
                anchors.rightMargin: 24
                anchors.verticalCenter: parent.verticalCenter
                spacing: 14

                YeeChip {
                    label: "Wayland session"
                    dotColor: "#4CC38A"
                    textColor: root.cMetal
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: root.timeText
                    color: root.cWhite
                    font.family: "DejaVu Sans"
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: root.dateShort
                    color: root.cMetalDim
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
        }

        // Hero area between top bar and dock.
        Item {
            id: hero
            z: 2
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: topBar.bottom
            anchors.bottom: parent.bottom
            anchors.leftMargin: 48
            anchors.rightMargin: 48
            anchors.bottomMargin: 106

            Column {
                id: heroCopy
                anchors.left: parent.left
                anchors.right: infoCard.visible ? infoCard.left : parent.right
                anchors.rightMargin: infoCard.visible ? 36 : 0
                anchors.verticalCenter: parent.verticalCenter
                spacing: 16

                Row {
                    spacing: 10
                    Rectangle {
                        width: 24
                        height: 3
                        radius: 1.5
                        color: root.cRed
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Text {
                        text: "YEEYEEOS DESKTOP  ·  0.6.0 DEVELOPER PREVIEW"
                        color: root.cMetal
                        font.family: "DejaVu Sans"
                        font.pixelSize: 11
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.7
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }

                Text {
                    text: root.greeting + ". Welcome to\nYeeYeeOS."
                    color: root.cWhite
                    font.family: "DejaVu Sans"
                    font.pixelSize: Math.min(56, Math.max(36, root.width * 0.043))
                    font.weight: Font.Bold
                    lineHeight: 0.98
                }

                Text {
                    width: Math.min(600, root.width * 0.48)
                    wrapMode: Text.WordWrap
                    text: "The first YeeYeeOS shell screen. A Wayland session and a Qt 6 / QML interface, built on the Linux foundation."
                    color: root.cMetal
                    font.family: "DejaVu Sans"
                    font.pixelSize: 15
                    lineHeight: 1.35
                }

                Row {
                    spacing: 8
                    YeeChip { label: "Wayland"; dotColor: "#4CC38A" }
                    YeeChip { label: "Qt 6 / QML"; dotColor: root.cRed }
                    YeeChip { label: "Live ISO · RAM only"; dotColor: root.cMetalDim }
                }

                Text {
                    text: "Open Start or press F10 for the system overview. Esc closes panels."
                    color: root.cMetalDim
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                }
            }

            // Live system card (hidden on narrow displays).
            Rectangle {
                id: infoCard
                visible: root.width >= 980
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: 304
                height: 264
                radius: 14
                color: "#D9171A1F"
                border.width: 1
                border.color: "#2E3540"

                MouseArea { anchors.fill: parent }

                Column {
                    anchors.fill: parent
                    anchors.margins: 24
                    spacing: 8

                    Text {
                        text: "SYSTEM"
                        color: root.cMetalDim
                        font.family: "DejaVu Sans"
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.6
                    }
                    Text {
                        text: root.timeText
                        color: root.cWhite
                        font.family: "DejaVu Sans"
                        font.pixelSize: 42
                        font.weight: Font.Bold
                    }
                    Text {
                        text: root.dateLong
                        color: root.cMetal
                        font.family: "DejaVu Sans"
                        font.pixelSize: 12
                    }
                    Rectangle {
                        width: parent.width
                        height: 1
                        color: "#2C333D"
                    }
                    Item {
                        width: parent.width
                        height: 20
                        Text {
                            text: "Host"
                            color: root.cMetalDim
                            font.family: "DejaVu Sans"
                            font.pixelSize: 12
                        }
                        Text {
                            anchors.right: parent.right
                            text: "yee-live"
                            color: root.cWhite
                            font.family: "DejaVu Sans"
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }
                    }
                    Item {
                        width: parent.width
                        height: 20
                        Text {
                            text: "Display"
                            color: root.cMetalDim
                            font.family: "DejaVu Sans"
                            font.pixelSize: 12
                        }
                        Text {
                            anchors.right: parent.right
                            text: root.width + " × " + root.height
                            color: root.cWhite
                            font.family: "DejaVu Sans"
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }
                    }
                    Item {
                        width: parent.width
                        height: 20
                        Text {
                            text: "Platform"
                            color: root.cMetalDim
                            font.family: "DejaVu Sans"
                            font.pixelSize: 12
                        }
                        Text {
                            anchors.right: parent.right
                            text: root.platformLabel
                            color: root.cWhite
                            font.family: "DejaVu Sans"
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }
                    }
                    Item {
                        width: parent.width
                        height: 20
                        Text {
                            text: "Renderer"
                            color: root.cMetalDim
                            font.family: "DejaVu Sans"
                            font.pixelSize: 12
                        }
                        Text {
                            anchors.right: parent.right
                            text: "Qt Quick software"
                            color: root.cWhite
                            font.family: "DejaVu Sans"
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }
                    }
                }
            }
        }

        // Dock.
        Rectangle {
            id: dock
            z: 6
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 22
            width: dockRow.implicitWidth + 30
            height: 58
            radius: 16
            color: "#E81B2027"
            border.width: 1
            border.color: "#343B46"

            Row {
                id: dockRow
                anchors.centerIn: parent
                spacing: 12

                YeeButton {
                    label: "Start"
                    glyph: "Y"
                    primary: true
                    anchors.verticalCenter: parent.verticalCenter
                    onClicked: {
                        root.powerOpen = false;
                        root.menuOpen = !root.menuOpen;
                    }
                }
                Rectangle {
                    width: 1
                    height: 24
                    color: "#343B46"
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: "YeeYeeOS Desktop  ·  0.6.0 Developer Preview"
                    color: root.cMetalDim
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                    anchors.verticalCenter: parent.verticalCenter
                }
                Rectangle {
                    width: 1
                    height: 24
                    color: "#343B46"
                    anchors.verticalCenter: parent.verticalCenter
                }
                YeeButton {
                    label: "Power"
                    anchors.verticalCenter: parent.verticalCenter
                    onClicked: {
                        root.menuOpen = false;
                        root.powerOpen = !root.powerOpen;
                    }
                }
            }
        }

        // Start panel: system overview.
        Rectangle {
            id: startPanel
            z: 4
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: dock.top
            anchors.bottomMargin: 14
            width: Math.min(640, root.width - 80)
            height: 306
            radius: 14
            color: "#F2171A1F"
            border.width: 1
            border.color: "#3A424E"
            opacity: root.menuOpen ? 1 : 0
            visible: opacity > 0.01
            transform: Translate {
                y: root.menuOpen ? 0 : 14
                Behavior on y { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
            }
            Behavior on opacity { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }

            MouseArea { anchors.fill: parent }

            Column {
                anchors.fill: parent
                anchors.margins: 22
                spacing: 10

                Item {
                    width: parent.width
                    height: 24
                    Row {
                        spacing: 8
                        anchors.verticalCenter: parent.verticalCenter
                        Rectangle {
                            width: 8
                            height: 8
                            radius: 4
                            color: root.cRed
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Text {
                            text: "System overview"
                            color: root.cWhite
                            font.family: "DejaVu Sans"
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                    Text {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        text: "Esc to close"
                        color: root.cMetalDim
                        font.family: "DejaVu Sans"
                        font.pixelSize: 11
                    }
                }

                Text {
                    text: "First desktop foundation screen  ·  0.6.0 Developer Preview"
                    color: root.cMetal
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                }

                Grid {
                    columns: 2
                    spacing: 10
                    width: parent.width
                    Repeater {
                        model: [
                            { title: "Wayland compositor", detail: "cage (wlroots) on DRM · active session" },
                            { title: "Qt 6 / QML shell", detail: "yee-shell · Qt Quick software rendering" },
                            { title: "Linux foundation", detail: "Arch packages · Linux 7.3 · UEFI systemd-boot" },
                            { title: "Not in 0.6.0 yet", detail: "Apps, installer, Settings, Store, YYR" }
                        ]
                        Rectangle {
                            width: (startPanel.width - 44 - 10) / 2
                            height: 68
                            radius: 10
                            color: "#232830"
                            border.width: 1
                            border.color: "#343B46"
                            MouseArea { anchors.fill: parent }
                            Column {
                                anchors.fill: parent
                                anchors.margins: 12
                                spacing: 4
                                Text {
                                    text: modelData.title
                                    color: root.cWhite
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 13
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    text: modelData.detail
                                    color: root.cMetal
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 11
                                }
                            }
                        }
                    }
                }

                Text {
                    text: "Start or F10 closes this panel. Use Power to restart or power off the live system."
                    color: root.cMetalDim
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
            }
        }

        // Power panel.
        Rectangle {
            id: powerPanel
            z: 4
            anchors.right: parent.right
            anchors.rightMargin: 48
            anchors.bottom: dock.top
            anchors.bottomMargin: 14
            width: 264
            height: 170
            radius: 14
            color: "#F2171A1F"
            border.width: 1
            border.color: "#3A424E"
            opacity: root.powerOpen ? 1 : 0
            visible: opacity > 0.01
            transform: Translate {
                y: root.powerOpen ? 0 : 14
                Behavior on y { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
            }
            Behavior on opacity { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }

            MouseArea { anchors.fill: parent }

            Column {
                anchors.fill: parent
                anchors.margins: 20
                spacing: 10

                Text {
                    text: "Power"
                    color: root.cWhite
                    font.family: "DejaVu Sans"
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                }
                Text {
                    text: "Live ISO: changes in RAM are lost on restart."
                    color: root.cMetal
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
                Row {
                    spacing: 10
                    YeeButton {
                        label: "Restart"
                        onClicked: systemActions.reboot()
                    }
                    YeeButton {
                        label: "Power off"
                        primary: true
                        onClicked: systemActions.powerOff()
                    }
                }
                Text {
                    text: "Esc to close"
                    color: root.cMetalDim
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
            }
        }
    }
}
