// SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
// YeeYeeOS Shell 0.7.0: desktop (background layer), top bar, and
// dock with the Start launcher and Power panel on the labwc compositor.
import QtQuick
import QtQuick.Window

// Root window: the desktop background (bottom layer, below application
// windows). It also owns the shared shell state and the top bar and dock
// windows; the C++ entry point gives each window its layer-shell role.
Window {
    id: desktopWindow
    objectName: "desktopWindow"
    property string layerRole: "desktop"
    visible: false
    width: 1280
    height: 800
    color: "#0B0C0E"
    title: "YeeYeeOS Desktop"

    // Shared desktop state. The C++ side finds this object by objectName and
    // calls toggleStart() when labwc sends SIGUSR1 (F10 keybind).
    QtObject {
        id: shell
        objectName: "shellState"

        property date now: new Date()
        property bool menuOpen: false
        property bool powerOpen: false
        property int selectedApp: 0
        property string platformLabel: shellPlatform
        property var apps: [
            { id: "settings", name: "Settings", detail: "System, hardware, network, audio", glyph: "S" },
            { id: "files", name: "Files", detail: "Browse folders and preview files", glyph: "F" }
        ]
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

        function setPanels(menu, power) {
            menuOpen = menu;
            powerOpen = power;
            systemActions.setPanelOpen(menu || power);
        }
        function toggleStart() {
            setPanels(!menuOpen, false);
        }
        function togglePower() {
            setPanels(false, !powerOpen);
        }
        function closePanels() {
            setPanels(false, false);
        }
        function launch(id) {
            closePanels();
            systemActions.launchApp(id);
        }
        function moveSelection(step) {
            selectedApp = (selectedApp + step + apps.length) % apps.length;
        }
        function activateSelection() {
            launch(apps[selectedApp].id);
        }

        // The three layer-shell windows; the C++ entry point applies their
        // layer-shell roles and shows them.
        property var layerWindows: [desktopWindow, topBarWindow, dockWindow]
    }

    Item {
        id: desktop
        anchors.fill: parent

        // Brand tokens (docs/BRANDING.md)
        property color cGraphite: "#171A1F"
        property color cRaised: "#232830"
        property color cMetal: "#AEB6C2"
        property color cMetalDim: "#6E7783"
        property color cRed: "#D62B2B"
        property color cWhite: "#F2F4F7"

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
            width: Math.min(desktop.width * 0.62, 820)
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

        Column {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.leftMargin: 48
            anchors.rightMargin: 48
            anchors.topMargin: 52
            anchors.bottomMargin: 102
            spacing: 16

            Item {
                width: 1
                height: parent.height * 0.26
            }

            Row {
                spacing: 10
                Rectangle {
                    width: 24
                    height: 3
                    radius: 1.5
                    color: desktop.cRed
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    text: "YEEYEEOS DESKTOP  ·  0.7.0 DEVELOPER PREVIEW"
                    color: desktop.cMetal
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                    font.weight: Font.DemiBold
                    font.letterSpacing: 1.7
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            Text {
                text: shell.greeting + ". Welcome to\nYeeYeeOS."
                color: desktop.cWhite
                font.family: "DejaVu Sans"
                font.pixelSize: Math.min(56, Math.max(36, desktop.width * 0.043))
                font.weight: Font.Bold
                lineHeight: 0.98
            }

            Text {
                width: Math.min(620, desktop.width * 0.5)
                wrapMode: Text.WordWrap
                text: "A Wayland desktop with window management, a hardware detection service, Settings, and Files — built on the Linux foundation."
                color: desktop.cMetal
                font.family: "DejaVu Sans"
                font.pixelSize: 15
                lineHeight: 1.35
            }

            Row {
                spacing: 8
                YeeChip { label: "Wayland · labwc"; dotColor: "#4CC38A" }
                YeeChip { label: "Qt 6 / QML"; dotColor: desktop.cRed }
                YeeChip { label: "Live ISO · RAM only"; dotColor: desktop.cMetalDim }
            }

            Text {
                text: "Start or F10 opens the launcher  ·  Super+Return: Settings  ·  Super+E: Files  ·  Super+L: lock  ·  Alt+F4: close window"
                color: desktop.cMetalDim
                font.family: "DejaVu Sans"
                font.pixelSize: 12
            }
        }
    }

// ---------------------------------------------------------------------------
// Top bar (top layer, reserves 52 px).
// ---------------------------------------------------------------------------
Window {
    id: topBarWindow
    objectName: "topBarWindow"
    property string layerRole: "topbar"
    visible: false
    width: 1280
    height: 52
    color: "transparent"
    title: "YeeYeeOS Top Bar"

    Timer {
        interval: 1000
        running: true
        repeat: true
        onTriggered: shell.now = new Date()
    }

    Rectangle {
        id: topBar
        anchors.fill: parent
        color: "#F20F1115"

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
                color: "#D62B2B"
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
                color: "#F2F4F7"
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
                text: "Developer Preview 0.7.0"
                color: "#6E7783"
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
                label: "Wayland · labwc"
                dotColor: "#4CC38A"
                textColor: "#AEB6C2"
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                text: shell.timeText
                color: "#F2F4F7"
                font.family: "DejaVu Sans"
                font.pixelSize: 15
                font.weight: Font.DemiBold
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                text: shell.dateShort
                color: "#6E7783"
                font.family: "DejaVu Sans"
                font.pixelSize: 12
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Dock + Start launcher + Power panel (bottom-anchored layer surface, 680 px
// wide; it is 102 px high when closed and grows upward while a panel is open).
// ---------------------------------------------------------------------------
Window {
    id: dockWindow
    objectName: "dockWindow"
    property string layerRole: "dock"
    visible: false
    width: 680
    height: (shell.menuOpen || shell.powerOpen) ? 440 : 102
    color: "transparent"
    title: "YeeYeeOS Dock"

    Item {
        id: dockRoot
        anchors.fill: parent
        focus: true

        Keys.onPressed: function(event) {
            if (event.key === Qt.Key_Escape) {
                shell.closePanels();
                event.accepted = true;
            } else if (shell.menuOpen) {
                if (event.key === Qt.Key_Down) {
                    shell.moveSelection(1);
                    event.accepted = true;
                } else if (event.key === Qt.Key_Up) {
                    shell.moveSelection(-1);
                    event.accepted = true;
                } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    shell.activateSelection();
                    event.accepted = true;
                } else if (event.key === Qt.Key_F10) {
                    shell.toggleStart();
                    event.accepted = true;
                }
            } else if (shell.powerOpen && event.key === Qt.Key_F10) {
                shell.toggleStart();
                event.accepted = true;
            }
        }

        Connections {
            target: shell
            function onMenuOpenChanged() {
                if (shell.menuOpen) dockRoot.forceActiveFocus();
            }
            function onPowerOpenChanged() {
                if (shell.powerOpen) dockRoot.forceActiveFocus();
            }
        }

        // Floating dock.
        Rectangle {
            id: dock
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 22
            width: dockRow.implicitWidth + 30
            height: 58
            radius: 16
            color: "#F21B2027"
            border.width: 1
            border.color: "#343B46"

            Row {
                id: dockRow
                anchors.centerIn: parent
                spacing: 10

                YeeButton {
                    label: "Start"
                    glyph: "Y"
                    primary: true
                    anchors.verticalCenter: parent.verticalCenter
                    onClicked: shell.toggleStart()
                }
                Rectangle {
                    width: 1
                    height: 24
                    color: "#343B46"
                    anchors.verticalCenter: parent.verticalCenter
                }
                Repeater {
                    model: shell.apps
                    YeeButton {
                        label: modelData.name
                        glyph: modelData.glyph
                        anchors.verticalCenter: parent.verticalCenter
                        onClicked: shell.launch(modelData.id)
                    }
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
                    onClicked: shell.togglePower()
                }
            }
        }

        // Start launcher panel.
        Rectangle {
            id: startPanel
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: dock.top
            anchors.bottomMargin: 14
            width: 640
            height: 320
            radius: 14
            color: "#F5171A1F"
            border.width: 1
            border.color: "#3A424E"
            opacity: shell.menuOpen ? 1 : 0
            visible: opacity > 0.01

            onVisibleChanged: {
                if (visible && shell.menuOpen) dockRoot.forceActiveFocus();
            }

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
                            color: "#D62B2B"
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Text {
                            text: "Start"
                            color: "#F2F4F7"
                            font.family: "DejaVu Sans"
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                    Text {
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        text: "↑ ↓ select  ·  Enter open  ·  Esc close"
                        color: "#6E7783"
                        font.family: "DejaVu Sans"
                        font.pixelSize: 11
                    }
                }

                Text {
                    text: "YeeYeeOS applications  ·  0.7.0 Developer Preview"
                    color: "#AEB6C2"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                }

                Repeater {
                    model: shell.apps
                    Rectangle {
                        width: startPanel.width - 44
                        height: 72
                        radius: 10
                        color: shell.selectedApp === index ? "#2A313B" : "#1E232B"
                        border.width: 1
                        border.color: shell.selectedApp === index ? "#D62B2B" : "#343B46"

                        MouseArea {
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                shell.selectedApp = index;
                                shell.launch(modelData.id);
                            }
                        }

                        Row {
                            anchors.left: parent.left
                            anchors.leftMargin: 14
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 14

                            Rectangle {
                                width: 38
                                height: 38
                                radius: 9
                                color: shell.selectedApp === index ? "#D62B2B" : "#232830"
                                border.width: 1
                                border.color: shell.selectedApp === index ? "#F05A5A" : "#343B46"
                                anchors.verticalCenter: parent.verticalCenter
                                Text {
                                    anchors.centerIn: parent
                                    text: modelData.glyph
                                    color: "#FFFFFF"
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 16
                                    font.weight: Font.Bold
                                }
                            }
                            Column {
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 3
                                Text {
                                    text: modelData.name
                                    color: "#F2F4F7"
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 14
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    text: modelData.detail
                                    color: "#AEB6C2"
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 11
                                }
                            }
                        }

                        Text {
                            anchors.right: parent.right
                            anchors.rightMargin: 16
                            anchors.verticalCenter: parent.verticalCenter
                            text: shell.selectedApp === index ? "Open  ↵" : "Open"
                            color: shell.selectedApp === index ? "#F2F4F7" : "#6E7783"
                            font.family: "DejaVu Sans"
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }
                    }
                }

                Text {
                    text: "labwc manages application windows: drag title bars, resize edges, Alt+Tab, Alt+F4."
                    color: "#6E7783"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
            }
        }

        // Power panel.
        Rectangle {
            id: powerPanel
            anchors.right: parent.right
            anchors.bottom: dock.top
            anchors.bottomMargin: 14
            width: 310
            height: 170
            radius: 14
            color: "#F5171A1F"
            border.width: 1
            border.color: "#3A424E"
            opacity: shell.powerOpen ? 1 : 0
            visible: opacity > 0.01

            MouseArea { anchors.fill: parent }

            Column {
                anchors.fill: parent
                anchors.margins: 20
                spacing: 10

                Text {
                    text: "Power"
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                }
                Text {
                    text: "Live ISO: changes in RAM are lost on restart."
                    color: "#AEB6C2"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
                Row {
                    spacing: 10
                    YeeButton {
                        label: "Lock"
                        onClicked: {
                            shell.closePanels();
                            systemActions.lockScreen();
                        }
                    }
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
                    color: "#6E7783"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
            }
        }
    }
}
}
