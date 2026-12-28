// SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
// YeeYee Settings 0.7.0: reads the yee-hwd hardware report and runtime facts.
// All values shown here come from the live system. There are no mock controls.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1000
    height: 560
    minimumWidth: 820
    minimumHeight: 460
    visible: true
    title: "YeeYee Settings"
    color: "#101317"

    property color cGraphite: "#171A1F"
    property color cRaised: "#232830"
    property color cMetal: "#AEB6C2"
    property color cMetalDim: "#6E7783"
    property color cRed: "#D62B2B"
    property color cWhite: "#F2F4F7"

    property string pane: "system"
    property var hw: ({})
    property var rt: ({})
    property string lastRefresh: ""

    readonly property var panes: [
        { id: "system", label: "System", glyph: "S", sub: "Operating system, kernel, and session identity" },
        { id: "hardware", label: "Hardware", glyph: "H", sub: "CPU, memory, graphics, storage, and firmware" },
        { id: "network", label: "Network", glyph: "N", sub: "Interfaces and network hardware detected on this machine" },
        { id: "audio", label: "Audio", glyph: "A", sub: "PipeWire stack and sound hardware" },
        { id: "display", label: "Display", glyph: "D", sub: "Output mode and rendering stack" }
    ]

    function refresh() {
        try {
            hw = JSON.parse(backend.hardwareJson());
        } catch (e) {
            hw = ({});
        }
        try {
            rt = JSON.parse(backend.runtimeJson());
        } catch (e) {
            rt = ({});
        }
        lastRefresh = Qt.formatTime(new Date(), "HH:mm:ss");
    }

    property string paneSubtitle: {
        for (var i = 0; i < panes.length; ++i)
            if (panes[i].id === pane)
                return panes[i].sub;
        return "";
    }

    property var paneRows: {
        var d = hw || {};
        var r = rt || {};
        var rows = [];
        function add(key, value) {
            var text = (value === undefined || value === null) ? "" : String(value).trim();
            rows.push({ key: key, value: text.length ? text : "—" });
        }
        function pciLines(list) {
            if (!list || !list.length)
                return "";
            return list.map(function (p) {
                return p.name + (p.driver ? "  ·  driver: " + p.driver : "  ·  no kernel driver");
            }).join("\n");
        }

        var sys = d.system || {};
        var cpu = d.cpu || {};
        var mem = d.memory || {};
        var gpus = d.gpus || [];
        var net = d.network || {};
        var aud = d.audio || {};
        var fw = d.firmware || {};
        var disp = r.display || {};

        if (pane === "system") {
            add("Operating system", sys.os);
            add("Version", sys.version_id);
            add("Kernel", sys.kernel);
            add("Hostname", sys.hostname);
            add("Architecture", sys.arch);
            add("Machine", [sys.vendor, sys.product].filter(function (x) { return x; }).join(" "));
            add("Product version", sys.product_version);
            add("Desktop", "Wayland via labwc  ·  YeeYeeOS Qt 6 / QML shell");
            add("License", "YeeYeeOS components are proprietary  ·  Linux kernel GPLv2  ·  Arch packages keep their own licenses");
        } else if (pane === "hardware") {
            add("CPU", (cpu.model || "Unknown CPU") + (cpu.cores ? "  ·  " + cpu.cores + " logical cores" : ""));
            add("CPU vendor", cpu.vendor);
            add("Memory", mem.total_mib
                ? (mem.total_mib / 1024).toFixed(2) + " GiB  (" + Math.round(mem.total_mib) + " MiB)"
                : "");
            add("Graphics", gpus.length
                ? gpus.map(function (g) {
                      return g.name + (g.driver ? "  ·  driver: " + g.driver : "  ·  no kernel driver");
                  }).join("\n")
                : "None detected");
            var disks = d.storage || [];
            add("Storage", disks.length
                ? disks.map(function (s) {
                      return s.name + "  ·  " + (s.type === "rom" ? "optical" : "disk")
                          + "  ·  " + (s.size_bytes ? (s.size_bytes / 1073741824).toFixed(2) + " GiB" : "?")
                          + (s.model ? "  ·  " + s.model : "");
                  }).join("\n")
                : "None detected");
            add("Firmware", "Linux firmware: " + (fw.linux_firmware ? "installed" : "missing")
                + "  ·  CPU microcode: " + ((fw.ucode && fw.ucode.length) ? fw.ucode.join(", ") : "none"));
        } else if (pane === "network") {
            var ifaces = net.interfaces || [];
            add("Interfaces", ifaces.length
                ? ifaces.map(function (i) {
                      return i.name + "  ·  " + (i.wireless ? "Wi-Fi" : "Ethernet")
                          + "  ·  " + (i.state || "unknown")
                          + (i.driver ? "  ·  " + i.driver : "")
                          + ((i.ipv4 && i.ipv4.length) ? "  ·  " + i.ipv4.join(", ") : "")
                          + "  ·  MAC " + (i.mac || "—");
                  }).join("\n")
                : "No network interface detected");
            add("Network hardware", pciLines(net.pci) || "None detected");
            add("Wired networking", "DHCP is automatic through systemd-networkd.");
            add("Wi-Fi", "iwd is enabled. Join from a console with: iwctl station wlan0 connect \"SSID\"");
            add("Services", "iwd  ·  systemd-networkd  ·  systemd-resolved");
        } else if (pane === "audio") {
            var cards = aud.cards || [];
            add("PipeWire", r.pipewire ? "Running" : "Not running");
            add("WirePlumber", r.wireplumber ? "Running" : "Not running");
            add("PipeWire Pulse", r.pipewire_pulse ? "Running" : "Not running");
            add("Sound cards", cards.length
                ? cards.map(function (c) {
                      return "#" + c.index + "  " + c.id + "  ·  " + c.name + "  ·  " + c.driver;
                  }).join("\n")
                : "No sound card detected");
            add("Audio hardware", pciLines(aud.pci) || "None detected");
            add("Volume keys", "XF86 volume and mute keys control the default sink through WirePlumber (wpctl).");
        } else if (pane === "display") {
            add("Resolution", (disp.width || 0) + " × " + (disp.height || 0));
            add("Wayland platform", disp.platform);
            add("Qt Quick backend", disp.quick_backend);
            add("Graphics", gpus.length
                ? gpus.map(function (g) {
                      return g.name + (g.driver ? "  ·  driver: " + g.driver : "");
                  }).join("\n")
                : "Unknown");
            add("Rendering", "Software rendering in the live image (wlroots pixman renderer + Qt Quick software backend). Mesa GL/Vulkan drivers are installed for later acceleration work.");
        }
        return rows;
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: "#11151A" }
            GradientStop { position: 1.0; color: "#0B0D10" }
        }
    }

    // Header.
    Rectangle {
        id: header
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 58
        color: "#0F1216"

        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: "#262C35"
        }

        Row {
            anchors.left: parent.left
            anchors.leftMargin: 20
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10

            Rectangle {
                width: 26
                height: 26
                radius: 7
                color: win.cRed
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
                text: "YeeYee Settings"
                color: win.cWhite
                font.family: "DejaVu Sans"
                font.pixelSize: 16
                font.weight: Font.DemiBold
                anchors.verticalCenter: parent.verticalCenter
            }
            Rectangle {
                width: versionText.implicitWidth + 18
                height: 22
                radius: 11
                color: "#1B2027"
                border.width: 1
                border.color: "#2C333D"
                anchors.verticalCenter: parent.verticalCenter
                Text {
                    id: versionText
                    anchors.centerIn: parent
                    text: "0.7.0 Developer Preview"
                    color: win.cMetal
                    font.family: "DejaVu Sans"
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                }
            }
        }

        Row {
            anchors.right: parent.right
            anchors.rightMargin: 20
            anchors.verticalCenter: parent.verticalCenter
            spacing: 12

            Text {
                text: win.lastRefresh.length ? "Updated " + win.lastRefresh : ""
                color: win.cMetalDim
                font.family: "DejaVu Sans"
                font.pixelSize: 11
                anchors.verticalCenter: parent.verticalCenter
            }
            Rectangle {
                width: refreshRow.implicitWidth + 26
                height: 32
                radius: 8
                color: refreshMouse.containsMouse ? "#2E3540" : "#232830"
                border.width: 1
                border.color: "#343B46"
                Row {
                    id: refreshRow
                    anchors.centerIn: parent
                    spacing: 6
                    Text {
                        text: "↻"
                        color: win.cMetal
                        font.family: "DejaVu Sans"
                        font.pixelSize: 13
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Text {
                        text: "Refresh"
                        color: win.cWhite
                        font.family: "DejaVu Sans"
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }
                MouseArea {
                    id: refreshMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: win.refresh()
                }
            }
        }
    }

    // Sidebar.
    Rectangle {
        id: sidebar
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        width: 190
        color: "#0D1014"

        Rectangle {
            anchors.right: parent.right
            width: 1
            height: parent.height
            color: "#262C35"
        }

        Column {
            anchors.top: parent.top
            anchors.topMargin: 16
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: 6

            Repeater {
                model: win.panes
                Rectangle {
                    width: parent.width
                    height: 40
                    radius: 9
                    color: win.pane === modelData.id ? "#232830" : (navMouse.containsMouse ? "#1A1F26" : "transparent")
                    border.width: 1
                    border.color: win.pane === modelData.id ? "#3A424E" : "transparent"

                    Rectangle {
                        visible: win.pane === modelData.id
                        width: 3
                        height: 18
                        radius: 1.5
                        color: win.cRed
                        anchors.left: parent.left
                        anchors.leftMargin: 2
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    MouseArea {
                        id: navMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.pane = modelData.id
                    }
                    Row {
                        anchors.left: parent.left
                        anchors.leftMargin: 14
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 10
                        Text {
                            text: modelData.glyph
                            color: win.pane === modelData.id ? win.cWhite : win.cMetalDim
                            font.family: "DejaVu Sans"
                            font.pixelSize: 13
                            font.weight: Font.Bold
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Text {
                            text: modelData.label
                            color: win.pane === modelData.id ? win.cWhite : win.cMetal
                            font.family: "DejaVu Sans"
                            font.pixelSize: 13
                            font.weight: win.pane === modelData.id ? Font.DemiBold : Font.Normal
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                }
            }
        }

        Text {
            anchors.left: parent.left
            anchors.leftMargin: 16
            anchors.right: parent.right
            anchors.rightMargin: 12
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 14
            wrapMode: Text.WordWrap
            text: "YeeYeeOS Linux 0.7.0  ·  Live session"
            color: win.cMetalDim
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }
    }

    // Content pane.
    Item {
        id: content
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.left: sidebar.right
        anchors.right: parent.right
        anchors.margins: 24

        Text {
            id: paneTitle
            text: {
                for (var i = 0; i < win.panes.length; ++i)
                    if (win.panes[i].id === win.pane)
                        return win.panes[i].label;
                return "Settings";
            }
            color: win.cWhite
            font.family: "DejaVu Sans"
            font.pixelSize: 22
            font.weight: Font.Bold
        }
        Text {
            id: paneSub
            anchors.top: paneTitle.bottom
            anchors.topMargin: 4
            text: win.paneSubtitle
            color: win.cMetalDim
            font.family: "DejaVu Sans"
            font.pixelSize: 12
        }

        Flickable {
            id: rowsFlick
            anchors.top: paneSub.bottom
            anchors.topMargin: 16
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            contentWidth: width
            contentHeight: rowsCol.height + 8
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: rowsCol
                width: rowsFlick.width
                spacing: 8

                Repeater {
                    model: win.paneRows
                    Rectangle {
                        width: rowsCol.width
                        height: rowItem.implicitHeight + 18
                        radius: 10
                        color: "#151920"
                        border.width: 1
                        border.color: "#232A33"

                        Item {
                            id: rowItem
                            anchors.left: parent.left
                            anchors.leftMargin: 16
                            anchors.right: parent.right
                            anchors.rightMargin: 16
                            anchors.top: parent.top
                            anchors.topMargin: 9
                            implicitHeight: Math.max(keyText.implicitHeight, valueText.implicitHeight)

                            Text {
                                id: keyText
                                text: modelData.key
                                width: 170
                                wrapMode: Text.Wrap
                                color: win.cMetalDim
                                font.family: "DejaVu Sans"
                                font.pixelSize: 12
                                anchors.left: parent.left
                                anchors.top: parent.top
                            }
                            Text {
                                id: valueText
                                text: modelData.value
                                width: rowItem.width - 196
                                wrapMode: Text.Wrap
                                lineHeight: 1.25
                                color: win.cWhite
                                font.family: "DejaVu Sans"
                                font.pixelSize: 12
                                anchors.left: keyText.right
                                anchors.leftMargin: 20
                                anchors.top: parent.top
                            }
                        }
                    }
                }
            }
        }
    }

    Component.onCompleted: refresh()
}
