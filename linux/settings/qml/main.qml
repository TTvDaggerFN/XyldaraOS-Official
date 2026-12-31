// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Control 0.7.0: reads the xyldara-hwd hardware report, runtime facts,
// NetworkManager state, and the PipeWire/WirePlumber audio state. The Network
// pane can scan Wi-Fi, join a network, and disconnect or reconnect devices;
// the Audio pane lists the output devices, the input source, and playback
// streams, and changes the default output, output/input volume and mute, and
// application volume and mute through wpctl (a timer watches for hot-plugged
// devices while the pane is open). The System pane sets the computer name
// (hostnamectl) and the time zone and language (timedatectl / localectl); the
// Display pane writes top-bar clock options to
// /etc/xyldara/display.conf for the Xyldara shell and lists and changes the
// labwc output mode and scale with wlr-randr. Up/Down or Left/Right switch
// panes; F5 refreshes. All values come from the live system.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1000
    height: 560
    minimumWidth: 820
    minimumHeight: 460
    visible: true
    title: "Xyldara Control"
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

    // Network pane state (NetworkManager through nmcli).
    property var net: ({})
    property bool netBusy: false
    property string netMessage: ""
    property bool netMessageOk: true
    property int selectedWifi: -1
    property string wifiSsid: ""
    property string wifiPassword: ""

    // Audio pane state (WirePlumber through wpctl).
    property var aud: ({})
    property bool audBusy: false
    property string audMessage: ""
    property bool audMessageOk: true
    readonly property bool netBarVisible: win.pane === "network" && win.netMessage.length > 0

    // System pane control state (computer name through hostnamectl, time
    // zone and language through timedatectl / localectl).
    property var sysInfo: ({})
    property string hostnameInput: ""
    property bool sysBusy: false
    property string sysMessage: ""
    property bool sysMessageOk: true
    property string sysLastAction: ""
    property string regionMessage: ""
    property bool regionMessageOk: true
    property string kbMessage: ""
    property bool kbMessageOk: true
    property string proxyInput: ""
    property string proxyMessage: ""
    property bool proxyMessageOk: true

    // Display pane control state: top-bar clock in /etc/xyldara/display.conf
    // and the labwc output mode/scale from wlr-randr.
    property var dispInfo: ({})
    property string dispMessage: ""
    property bool dispMessageOk: true
    property string screenMessage: ""
    property bool screenMessageOk: true
    property string dispLastAction: ""

    readonly property var paneIds: ["system", "hardware", "network", "audio", "display"]
    readonly property var panes: [
        { id: "system", label: "System", glyph: "S", sub: "Operating system, kernel, and session identity" },
        { id: "hardware", label: "Hardware", glyph: "H", sub: "CPU, memory, graphics, storage, and firmware" },
        { id: "network", label: "Network", glyph: "N", sub: "NetworkManager: devices, Wi-Fi scan, and connections" },
        { id: "audio", label: "Audio", glyph: "A", sub: "PipeWire stack, output devices, volume, mute, and sound hardware" },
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
        refreshNetwork();
        refreshAudio();
        refreshSystem();
        refreshDisplay();
        lastRefresh = Qt.formatTime(new Date(), "HH:mm:ss");
    }

    // With silent=true (the hot-plug watch) the UI is updated only when the
    // set of PipeWire devices changed (outputs, default output, input, or
    // playback streams). Volume and mute values are left for an explicit
    // Refresh, F5, or button action. The status message and the "Updated"
    // time stay as they are.
    function audioDeviceSig(a) {
        if (!a)
            return "";
        var input = null;
        if (a.input) {
            input = {
                available: a.input.available === true,
                name: a.input.name || "",
                description: a.input.description || ""
            };
        }
        var streams = [];
        var list = a.streams || [];
        for (var i = 0; i < list.length; ++i)
            streams.push([list[i].id, list[i].name || "", list[i].app || ""]);
        try {
            return JSON.stringify({
                available: a.available === true,
                sink: a.sink || "",
                outputs: a.outputs || [],
                input: input,
                streams: streams
            });
        } catch (e) {
            return "";
        }
    }

    function refreshAudio(silent) {
        var next = {};
        try {
            next = JSON.parse(backend.audioJson());
        } catch (e) {
            next = ({});
        }
        if (silent === true) {
            if (audioDeviceSig(next) !== audioDeviceSig(aud))
                aud = next;
            return;
        }
        aud = next;
    }

    function refreshSystem() {
        try {
            sysInfo = JSON.parse(backend.systemJson());
        } catch (e) {
            sysInfo = ({});
        }
        hostnameInput = sysInfo.hostname || "";
        proxyInput = sysInfo.proxy || "";
    }

    function refreshDisplay() {
        try {
            dispInfo = JSON.parse(backend.displayJson());
        } catch (e) {
            dispInfo = ({});
        }
    }

    function applyHostname() {
        if (sysBusy)
            return;
        sysBusy = true;
        sysLastAction = "set-hostname";
        sysMessage = "";
        backend.systemAction("set-hostname", hostnameInput);
    }

    function regionAction(action, value) {
        if (sysBusy)
            return;
        sysLastAction = action;
        regionMessage = "";
        backend.systemAction(action, value);
    }

    function keyboardAction(value) {
        if (sysBusy)
            return;
        sysLastAction = "set-keymap";
        kbMessage = "";
        backend.systemAction("set-keymap", value);
    }

    function proxyAction(action, value) {
        if (sysBusy)
            return;
        sysLastAction = action;
        proxyMessage = "";
        backend.systemAction(action, value);
    }

    function screenOutputInfo() {
        return (dispInfo && dispInfo.output) ? dispInfo.output : ({});
    }

    function scalePercent() {
        var o = screenOutputInfo();
        return Math.round((o.scale || 1) * 100);
    }

    function screenSummary() {
        var o = screenOutputInfo();
        if (o.available !== true) {
            return (o.error && String(o.error).length)
                ? String(o.error)
                : "No Wayland output found.";
        }
        return (o.name || "Output") + "  ·  " + (o.width || 0) + " × " + (o.height || 0)
            + "  ·  scale " + scalePercent() + "%";
    }

    function screenModes() {
        var o = screenOutputInfo();
        var list = o.modes || [];
        var out = [];
        for (var i = 0; i < list.length; ++i) {
            var w = list[i][0];
            var h = list[i][1];
            out.push({ label: w + " × " + h, arg: w + "x" + h,
                       current: o.available === true && w === o.width && h === o.height });
        }
        return out;
    }

    function displayToggle(action, value) {
        dispLastAction = action;
        if (action === "set-clock24" || action === "set-seconds")
            dispMessage = "";
        else
            screenMessage = "";
        backend.displayAction(action, value);
    }

    function refreshNetwork() {
        try {
            net = JSON.parse(backend.networkJson());
        } catch (e) {
            net = ({});
        }
        var count = (net.wifi && net.wifi.length) ? net.wifi.length : 0;
        if (selectedWifi >= count) {
            selectedWifi = -1;
            wifiSsid = "";
            wifiPassword = "";
            keyCatcher.forceActiveFocus();
        }
        lastRefresh = Qt.formatTime(new Date(), "HH:mm:ss");
    }

    function audioAction(action, value) {
        if (audBusy)
            return;
        audBusy = true;
        audMessage = "";
        backend.audioAction(action, value || "");
    }

    function selectPane(id) {
        pane = id;
        if (id === "network") {
            refreshNetwork();
        } else if (id === "audio") {
            refreshAudio();
            audioFlick.contentY = 0;
        } else if (id === "system") {
            refreshSystem();
            rowsFlick.contentY = 0;
        } else if (id === "display") {
            refreshDisplay();
            rowsFlick.contentY = 0;
        } else {
            // Hardware and the other fact panes share rowsFlick with System;
            // switching panes starts at the top again.
            rowsFlick.contentY = 0;
        }
        // A hidden Wi-Fi password field drops keyboard focus; take it back
        // so arrow keys and F5 keep working.
        keyCatcher.forceActiveFocus();
    }

    // Arrow keys switch panes and F5 refreshes. keyCatcher holds active focus
    // by default; the content item calls the same handler for keys that a
    // focused child (the Wi-Fi password field) leaves unhandled.
    function handleKey(event) {
        var idx = win.paneIds.indexOf(win.pane);
        if (event.key === Qt.Key_Down || event.key === Qt.Key_Right) {
            win.selectPane(win.paneIds[Math.min(win.paneIds.length - 1, idx + 1)]);
            event.accepted = true;
        } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Left) {
            win.selectPane(win.paneIds[Math.max(0, idx - 1)]);
            event.accepted = true;
        } else if (event.key === Qt.Key_F5) {
            win.refresh();
            event.accepted = true;
        }
    }

    function networkAction(action, a1, a2) {
        if (netBusy)
            return;
        netBusy = true;
        netMessage = "";
        backend.networkAction(action, a1 || "", a2 || "");
    }

    function selectWifi(index, ssid) {
        if (selectedWifi === index) {
            selectedWifi = -1;
            wifiSsid = "";
            wifiPassword = "";
        } else {
            selectedWifi = index;
            wifiSsid = ssid;
            wifiPassword = "";
            // The join form sits below the network list; bring it into view.
            Qt.callLater(function() {
                netFlick.contentY = Math.max(0, netFlick.contentHeight - netFlick.height);
            });
        }
        if (selectedWifi < 0)
            keyCatcher.forceActiveFocus();
        netMessage = "";
    }

    function submitWifi() {
        if (netBusy || wifiSsid === "")
            return;
        networkAction("join", wifiSsid, wifiPassword);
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
        var aud = d.audio || {};
        var fw = d.firmware || {};
        var disp = r.display || {};

        if (pane === "system") {
            add("Operating system", sys.os);
            add("Version", sys.version_id);
            add("Kernel", sys.kernel);
            add("Hostname", (win.sysInfo && win.sysInfo.hostname) ? win.sysInfo.hostname : sys.hostname);
            add("Architecture", sys.arch);
            add("Machine", [sys.vendor, sys.product].filter(function (x) { return x; }).join(" "));
            add("Product version", sys.product_version);
            add("Desktop", "Wayland via labwc  ·  XYLDARA OS Qt 6 / QML shell  ·  Xyldara Control  ·  Xyldara login manager");
            add("Brand", "XYLDARA OS — Beyond the Expected.  ·  Developed by YeeYeeDevelopment");
            add("License", "XYLDARA OS components are proprietary  ·  Linux kernel GPLv2  ·  Arch packages keep their own licenses");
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
            var live = (win.dispInfo && win.dispInfo.output && win.dispInfo.output.available === true)
                ? win.dispInfo.output : null;
            add("Resolution", live ? (live.width + " × " + live.height)
                : ((disp.width || 0) + " × " + (disp.height || 0)));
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

    // Keyboard pane switching and refresh (the window takes keyboard focus
    // when labwc activates it).
    Item {
        id: keyCatcher
        anchors.fill: parent
        z: -1
        focus: true
        Keys.onPressed: function (event) {
            win.handleKey(event);
        }
    }

    Connections {
        target: win
        function onActiveChanged() {
            if (win.active)
                keyCatcher.forceActiveFocus();
        }
    }

    Connections {
        target: backend
        function onNetworkFinished(ok, message) {
            win.netBusy = false;
            win.netMessageOk = ok;
            win.netMessage = message;
            if (ok) {
                win.wifiPassword = "";
                win.selectedWifi = -1;
                win.wifiSsid = "";
                keyCatcher.forceActiveFocus();
            }
            win.refreshNetwork();
            // Keep the join form in view while a network is still selected;
            // otherwise show the result message with the top of the list.
            Qt.callLater(function() {
                netFlick.contentY = (win.selectedWifi >= 0 && win.wifiSsid !== "")
                    ? Math.max(0, netFlick.contentHeight - netFlick.height)
                    : 0;
            });
        }

        function onAudioFinished(ok, message) {
            win.audBusy = false;
            win.audMessageOk = ok;
            win.audMessage = message;
            win.refreshAudio();
        }

        function onSystemFinished(ok, message) {
            win.sysBusy = false;
            if (win.sysLastAction === "set-timezone" || win.sysLastAction === "set-locale") {
                win.regionMessageOk = ok;
                win.regionMessage = message;
            } else if (win.sysLastAction === "set-keymap") {
                win.kbMessageOk = ok;
                win.kbMessage = message;
            } else if (win.sysLastAction === "set-proxy" || win.sysLastAction === "clear-proxy") {
                win.proxyMessageOk = ok;
                win.proxyMessage = message;
            } else {
                win.sysMessageOk = ok;
                win.sysMessage = message;
            }
            win.refreshSystem();
            if (ok)
                keyCatcher.forceActiveFocus();
        }

        function onDisplayFinished(ok, message) {
            if (win.dispLastAction === "set-clock24" || win.dispLastAction === "set-seconds") {
                win.dispMessageOk = ok;
                win.dispMessage = message;
            } else {
                win.screenMessageOk = ok;
                win.screenMessage = message;
            }
            win.refreshDisplay();
        }
    }

    Timer {
        interval: 8000
        repeat: true
        running: win.pane === "network" && !win.netBusy
        onTriggered: win.refreshNetwork()
    }

    // Hot-plug watch: while the Audio pane is visible, re-read the PipeWire
    // state and update the pane when a sink, source, or stream appeared or
    // disappeared. Silent: it does not touch the status message or the
    // "Updated" time.
    Timer {
        interval: 1500
        repeat: true
        running: win.pane === "audio" && !win.audBusy
        onTriggered: win.refreshAudio(true)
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
                color: "#1B2027"
                border.width: 1
                border.color: "#3A424E"
                anchors.verticalCenter: parent.verticalCenter
                XyldaraEmblem {
                    anchors.centerIn: parent
                    size: 15
                }
            }
            Text {
                text: "Xyldara Control"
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
                        onClicked: win.selectPane(modelData.id)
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
            text: "XYLDARA OS 0.7.0  ·  Live session\n↑ ↓ panes  ·  F5 refresh"
            color: win.cMetalDim
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }
    }

    // Content pane. Keys that a focused child (for example the Wi-Fi
    // password field) does not handle reach this handler.
    Item {
        id: content
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.left: sidebar.right
        anchors.right: parent.right
        anchors.margins: 24
        Keys.onPressed: function (event) {
            win.handleKey(event);
        }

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

        // Fact row delegate shared by the Audio fact rows and the other fact
        // panes (System, Hardware, Display).
        Component {
            id: factRowDelegate
            Rectangle {
                width: parent ? parent.width : 0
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

        // Audio pane: WirePlumber controls in a scrolling page: output volume
        // and output devices, input volume, application streams, and the
        // read-only audio fact rows. With scroll 0 the output card keeps its
        // original position below the pane subtitle.
        Flickable {
            id: audioFlick
            visible: win.pane === "audio"
            anchors.top: paneSub.bottom
            anchors.topMargin: 10
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            contentWidth: width
            contentHeight: audioPage.height + 8
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: audioPage
                width: audioFlick.width
                spacing: 8

            // Output volume, mute, and the output-device picker.
            Rectangle {
                id: audioCard
                width: audioPage.width
                height: audioCol.implicitHeight + 24
                radius: 10
                color: "#151920"
                border.width: 1
                border.color: "#232A33"

            Column {
                id: audioCol
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                anchors.topMargin: 12
                spacing: 10

                Item {
                    width: parent.width
                    height: audioState.implicitHeight

                    Text {
                        id: audioCaption
                        text: "OUTPUT VOLUME"
                        color: win.cMetal
                        font.family: "DejaVu Sans"
                        font.pixelSize: 11
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.2
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Text {
                        anchors.left: audioCaption.right
                        anchors.leftMargin: 12
                        anchors.right: audioState.left
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        text: win.aud.description ? win.aud.description : ""
                        color: win.cMetalDim
                        elide: Text.ElideRight
                        font.family: "DejaVu Sans"
                        font.pixelSize: 11
                    }
                    Text {
                        id: audioState
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        text: win.aud.available === true
                              ? (win.aud.muted === true ? "Muted" : (win.aud.volume + "%"))
                              : "Unavailable"
                        color: win.aud.available === true && win.aud.muted !== true
                               ? win.cWhite : "#F05A5A"
                        font.family: "DejaVu Sans"
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                    }
                }

                // Level meter: green fill tracks the volume, grey when muted.
                Rectangle {
                    width: parent.width
                    height: 10
                    radius: 5
                    color: "#11151A"
                    border.width: 1
                    border.color: "#232A33"
                    Rectangle {
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.margins: 1
                        width: Math.max(0, (parent.width - 2)
                                          * Math.min(100, Math.max(0, win.aud.volume || 0)) / 100)
                        radius: 4
                        color: win.aud.muted === true ? "#6E7783" : "#4CC38A"
                    }
                }

                Item {
                    width: parent.width
                    height: 30

                    Row {
                        id: audioButtons
                        spacing: 8
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter

                        NetButton {
                            label: "Volume down"
                            enabled: win.aud.available === true && !win.audBusy
                            onClicked: win.audioAction("volume-down")
                        }
                        NetButton {
                            label: "Volume up"
                            enabled: win.aud.available === true && !win.audBusy
                            onClicked: win.audioAction("volume-up")
                        }
                        NetButton {
                            label: win.aud.muted === true ? "Unmute" : "Mute"
                            primary: win.aud.muted === true
                            enabled: win.aud.available === true && !win.audBusy
                            onClicked: win.audioAction("toggle-mute")
                        }
                    }
                    Text {
                        anchors.left: audioButtons.right
                        anchors.leftMargin: 14
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideRight
                        text: win.audBusy ? "Talking to WirePlumber…"
                              : (win.audMessage.length ? win.audMessage
                                 : "Default output sink  ·  5% per click  ·  wpctl")
                        color: win.audMessage.length > 0 && !win.audMessageOk
                               ? "#F05A5A" : win.cMetalDim
                        font.family: "DejaVu Sans"
                        font.pixelSize: 11
                    }
                }

                // Output-device picker: every output sink that WirePlumber
                // reports. A click makes that sink the default output.
                Item {
                    visible: win.aud.outputs !== undefined && win.aud.outputs.length > 0
                    width: parent.width
                    height: visible ? 14 : 0
                    Text {
                        text: "OUTPUT DEVICES"
                        color: win.cMetal
                        font.family: "DejaVu Sans"
                        font.pixelSize: 11
                        font.weight: Font.DemiBold
                        font.letterSpacing: 1.2
                        anchors.left: parent.left
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }

                Column {
                    id: audioOutputs
                    visible: win.aud.outputs !== undefined && win.aud.outputs.length > 0
                    width: parent.width
                    spacing: 6

                    Repeater {
                        model: win.aud.outputs || []
                        Rectangle {
                            width: audioOutputs.width
                            height: 40
                            radius: 8
                            color: outMouse.containsMouse ? "#1B2027" : "#11151A"
                            border.width: 1
                            border.color: modelData.is_default === true ? "#2F6B4F" : "#232A33"

                            MouseArea {
                                id: outMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: win.audioAction("set-default", String(modelData.id))
                            }

                            Column {
                                anchors.left: parent.left
                                anchors.leftMargin: 12
                                anchors.right: outDefault.visible ? outDefault.left : parent.right
                                anchors.rightMargin: 12
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: 2
                                Text {
                                    width: parent.width
                                    text: modelData.description
                                    elide: Text.ElideRight
                                    color: win.cWhite
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    width: parent.width
                                    visible: text.length > 0
                                    text: modelData.name ? String(modelData.name) : ""
                                    elide: Text.ElideMiddle
                                    color: win.cMetalDim
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 10
                                }
                            }

                            Rectangle {
                                id: outDefault
                                visible: modelData.is_default === true
                                anchors.right: parent.right
                                anchors.rightMargin: 12
                                anchors.verticalCenter: parent.verticalCenter
                                width: outDefaultText.implicitWidth + 16
                                height: 20
                                radius: 10
                                color: "#1B2027"
                                border.width: 1
                                border.color: "#2F6B4F"
                                Text {
                                    id: outDefaultText
                                    anchors.centerIn: parent
                                    text: "Default"
                                    color: "#4CC38A"
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 10
                                    font.weight: Font.DemiBold
                                }
                            }
                        }
                    }
                }

                Text {
                    visible: win.aud.available !== true
                    width: parent.width
                    wrapMode: Text.Wrap
                    text: (win.aud.error && win.aud.error.length)
                          ? String(win.aud.error)
                          : "No default audio output is available. Volume and mute controls need a PipeWire output sink."
                    color: "#F05A5A"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
            }
            }

            // Default audio input (source): volume, mute, and meter from
            // wpctl on @DEFAULT_AUDIO_SOURCE@.
            Rectangle {
                id: inputCard
                width: audioPage.width
                height: inputCol.implicitHeight + 24
                radius: 10
                color: "#151920"
                border.width: 1
                border.color: "#232A33"

                Column {
                    id: inputCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 14
                    anchors.rightMargin: 14
                    anchors.topMargin: 12
                    spacing: 10

                    Item {
                        width: parent.width
                        height: inputState.implicitHeight

                        Text {
                            id: inputCaption
                            text: "INPUT VOLUME"
                            color: win.cMetal
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.2
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Text {
                            anchors.left: inputCaption.right
                            anchors.leftMargin: 12
                            anchors.right: inputState.left
                            anchors.rightMargin: 12
                            anchors.verticalCenter: parent.verticalCenter
                            text: (win.aud.input && win.aud.input.available === true)
                                  ? (win.aud.input.description ? win.aud.input.description : "Audio input")
                                  : "No input device"
                            color: win.cMetalDim
                            elide: Text.ElideRight
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                        }
                        Text {
                            id: inputState
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            text: (win.aud.input && win.aud.input.available === true)
                                  ? (win.aud.input.muted === true ? "Muted" : (win.aud.input.volume + "%"))
                                  : "Unavailable"
                            color: (win.aud.input && win.aud.input.available === true && win.aud.input.muted !== true)
                                   ? win.cWhite : "#F05A5A"
                            font.family: "DejaVu Sans"
                            font.pixelSize: 14
                            font.weight: Font.DemiBold
                        }
                    }

                    // Input level meter: green fill tracks the source volume,
                    // grey when the source is muted.
                    Rectangle {
                        width: parent.width
                        height: 10
                        radius: 5
                        color: "#11151A"
                        border.width: 1
                        border.color: "#232A33"
                        Rectangle {
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            anchors.margins: 1
                            width: Math.max(0, (parent.width - 2)
                                              * Math.min(100, Math.max(0,
                                                    (win.aud.input && win.aud.input.available === true)
                                                    ? (win.aud.input.volume || 0) : 0)) / 100)
                            radius: 4
                            color: (win.aud.input && win.aud.input.muted === true) ? "#6E7783" : "#4CC38A"
                        }
                    }

                    Item {
                        width: parent.width
                        height: 30

                        Row {
                            id: inputButtons
                            spacing: 8
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter

                            NetButton {
                                id: inputDownButton
                                label: "Volume down"
                                enabled: win.aud.input !== undefined && win.aud.input.available === true && !win.audBusy
                                onClicked: win.audioAction("input-volume-down")
                            }
                            NetButton {
                                id: inputUpButton
                                label: "Volume up"
                                enabled: win.aud.input !== undefined && win.aud.input.available === true && !win.audBusy
                                onClicked: win.audioAction("input-volume-up")
                            }
                            NetButton {
                                id: inputMuteButton
                                label: (win.aud.input && win.aud.input.muted === true) ? "Unmute" : "Mute"
                                primary: win.aud.input !== undefined && win.aud.input.muted === true
                                enabled: win.aud.input !== undefined && win.aud.input.available === true && !win.audBusy
                                onClicked: win.audioAction("toggle-input-mute")
                            }
                        }
                        Text {
                            anchors.left: inputButtons.right
                            anchors.leftMargin: 14
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            horizontalAlignment: Text.AlignRight
                            elide: Text.ElideRight
                            text: (win.aud.input && win.aud.input.available === true)
                                  ? "Default input source  ·  5% per click  ·  wpctl"
                                  : "Microphone or line input  ·  wpctl"
                            color: win.cMetalDim
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                        }
                    }
                }
            }

            // Application mixer: every PipeWire playback stream
            // (Stream/Output/Audio). Each row changes that stream only.
            Item {
                width: audioPage.width
                height: 14
                Text {
                    text: "APPLICATIONS"
                    color: win.cMetal
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                    font.weight: Font.DemiBold
                    font.letterSpacing: 1.2
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            Text {
                visible: !(win.aud.streams !== undefined && win.aud.streams.length > 0)
                width: audioPage.width
                text: "No applications playing audio."
                color: win.cMetalDim
                font.family: "DejaVu Sans"
                font.pixelSize: 11
            }

            Column {
                id: audioStreams
                visible: win.aud.streams !== undefined && win.aud.streams.length > 0
                width: audioPage.width
                spacing: 6

                Repeater {
                    model: win.aud.streams || []
                    Rectangle {
                        width: audioStreams.width
                        height: 40
                        radius: 8
                        color: "#11151A"
                        border.width: 1
                        border.color: "#232A33"

                        Text {
                            id: streamApp
                            anchors.left: parent.left
                            anchors.leftMargin: 12
                            anchors.right: streamControls.left
                            anchors.rightMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.app
                            elide: Text.ElideRight
                            color: win.cWhite
                            font.family: "DejaVu Sans"
                            font.pixelSize: 12
                            font.weight: Font.DemiBold
                        }

                        Row {
                            id: streamControls
                            anchors.right: parent.right
                            anchors.rightMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 8

                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 42
                                horizontalAlignment: Text.AlignRight
                                text: modelData.muted === true ? "Muted" : (modelData.volume + "%")
                                color: modelData.muted === true ? "#F05A5A" : win.cWhite
                                font.family: "DejaVu Sans"
                                font.pixelSize: 12
                                font.weight: Font.DemiBold
                            }
                            NetButton {
                                label: "Vol -"
                                enabled: !win.audBusy
                                onClicked: win.audioAction("stream-volume-down", String(modelData.id))
                            }
                            NetButton {
                                label: "Vol +"
                                enabled: !win.audBusy
                                onClicked: win.audioAction("stream-volume-up", String(modelData.id))
                            }
                            NetButton {
                                label: modelData.muted === true ? "Unmute" : "Mute"
                                primary: modelData.muted === true
                                enabled: !win.audBusy
                                onClicked: win.audioAction("toggle-stream-mute", String(modelData.id))
                            }
                        }
                    }
                }
            }

            // Read-only audio fact rows.
            Column {
                id: audioFacts
                width: audioPage.width
                spacing: 8

                Repeater {
                    model: win.paneRows
                    delegate: factRowDelegate
                }
            }
            }
        }

        // Read-only fact panes (System, Hardware, Display) with their controls.
        Flickable {
            id: rowsFlick
            anchors.top: paneSub.bottom
            anchors.topMargin: 16
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            visible: win.pane !== "network" && win.pane !== "audio"
            contentWidth: width
            contentHeight: rowsCol.height + 8
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: rowsCol
                width: rowsFlick.width
                spacing: 8

                // Computer-name control for the System pane. It sits above
                // the fact rows so it is visible without scrolling.
                Rectangle {
                    visible: win.pane === "system"
                    width: rowsCol.width
                    height: sysCardCol.implicitHeight + 28
                    radius: 10
                    color: "#151920"
                    border.width: 1
                    border.color: "#232A33"

                    Column {
                        id: sysCardCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        anchors.topMargin: 14
                        spacing: 10

                        Text {
                            text: "COMPUTER NAME"
                            color: win.cMetal
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.2
                        }
                        Row {
                            spacing: 10
                            Rectangle {
                                width: 260
                                height: 34
                                radius: 8
                                color: "#0F1216"
                                border.width: 1
                                border.color: sysInput.activeFocus ? win.cRed : "#343B46"
                                TextInput {
                                    id: sysInput
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    verticalAlignment: TextInput.AlignVCenter
                                    color: win.cWhite
                                    selectionColor: win.cRed
                                    selectedTextColor: "#FFFFFF"
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 12
                                    clip: true
                                    text: win.hostnameInput
                                    onTextEdited: win.hostnameInput = text
                                    onAccepted: win.applyHostname()
                                    Keys.onPressed: function (event) {
                                        if (event.key === Qt.Key_Escape) {
                                            keyCatcher.forceActiveFocus();
                                            event.accepted = true;
                                        }
                                    }
                                }
                            }
                            NetButton {
                                id: hostnameApplyButton
                                label: win.sysBusy ? "Applying…" : "Apply"
                                primary: true
                                enabled: !win.sysBusy
                                onClicked: win.applyHostname()
                            }
                        }
                        Text {
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: win.sysMessage.length
                                  ? win.sysMessage
                                  : "Sets the computer name now (hostnamectl)  ·  live session only"
                            color: win.sysMessage.length > 0 && !win.sysMessageOk
                                   ? "#F05A5A"
                                   : (win.sysMessage.length ? "#4CC38A" : win.cMetalDim)
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                        }
                    }
                }

                // Regional controls for the System pane: time zone and
                // language (LANG). A chip click changes the live system
                // through timedatectl / localectl.
                Rectangle {
                    visible: win.pane === "system"
                    width: rowsCol.width
                    height: regionCardCol.implicitHeight + 28
                    radius: 10
                    color: "#151920"
                    border.width: 1
                    border.color: "#232A33"

                    Column {
                        id: regionCardCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        anchors.topMargin: 14
                        spacing: 8

                        Row {
                            spacing: 10
                            Text {
                                text: "REGIONAL"
                                color: win.cMetal
                                font.family: "DejaVu Sans"
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                font.letterSpacing: 1.2
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            Text {
                                objectName: "regionSummary"
                                text: ((win.sysInfo && win.sysInfo.timezone) ? win.sysInfo.timezone : "—")
                                      + "  ·  " + ((win.sysInfo && win.sysInfo.locale) ? win.sysInfo.locale : "—")
                                color: win.cWhite
                                font.family: "DejaVu Sans"
                                font.pixelSize: 12
                                anchors.verticalCenter: parent.verticalCenter
                            }
                        }
                        Text {
                            text: "TIME ZONE"
                            color: win.cMetal
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.2
                        }
                        Flow {
                            id: zoneFlow
                            width: parent.width
                            spacing: 6
                            Repeater {
                                model: (win.sysInfo && win.sysInfo.zones) ? win.sysInfo.zones : []
                                delegate: Rectangle {
                                    property bool current: win.sysInfo && win.sysInfo.timezone === modelData.id
                                    height: 24
                                    width: zoneChipLabel.implicitWidth + 16
                                    radius: 7
                                    color: current
                                           ? "#3A1416"
                                           : (zoneChipMouse.containsMouse ? "#2E3540" : "#232830")
                                    border.width: 1
                                    border.color: current
                                                 ? "#F05A5A"
                                                 : (zoneChipMouse.containsMouse ? "#3E4754" : "#343B46")
                                    Text {
                                        id: zoneChipLabel
                                        anchors.centerIn: parent
                                        text: modelData.label
                                        color: current ? "#FFFFFF" : win.cWhite
                                        font.family: "DejaVu Sans"
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                    }
                                    MouseArea {
                                        id: zoneChipMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: win.regionAction("set-timezone", modelData.id)
                                    }
                                }
                            }
                        }
                        Text {
                            text: "LANGUAGE"
                            color: win.cMetal
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.2
                        }
                        Flow {
                            id: localeFlow
                            width: parent.width
                            spacing: 6
                            Repeater {
                                model: (win.sysInfo && win.sysInfo.locales) ? win.sysInfo.locales : []
                                delegate: Rectangle {
                                    property bool current: win.sysInfo && win.sysInfo.locale === modelData.id
                                    height: 24
                                    width: localeChipLabel.implicitWidth + 16
                                    radius: 7
                                    color: current
                                           ? "#3A1416"
                                           : (localeChipMouse.containsMouse ? "#2E3540" : "#232830")
                                    border.width: 1
                                    border.color: current
                                                 ? "#F05A5A"
                                                 : (localeChipMouse.containsMouse ? "#3E4754" : "#343B46")
                                    Text {
                                        id: localeChipLabel
                                        anchors.centerIn: parent
                                        text: modelData.label
                                        color: current ? "#FFFFFF" : win.cWhite
                                        font.family: "DejaVu Sans"
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                    }
                                    MouseArea {
                                        id: localeChipMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: win.regionAction("set-locale", modelData.id)
                                    }
                                }
                            }
                        }
                        Text {
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: win.regionMessage.length
                                  ? win.regionMessage
                                  : "Changes the live system (timedatectl / localectl)  ·  the language applies to new sessions"
                            color: win.regionMessage.length > 0 && !win.regionMessageOk
                                   ? "#F05A5A"
                                   : (win.regionMessage.length ? "#4CC38A" : win.cMetalDim)
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                        }
                    }
                }

                // Keyboard layout control for the System pane: console
                // keymap (localectl) and the labwc desktop layout for new
                // sessions (/etc/xdg/labwc/environment).
                Rectangle {
                    visible: win.pane === "system"
                    width: rowsCol.width
                    height: kbCardCol.implicitHeight + 28
                    radius: 10
                    color: "#151920"
                    border.width: 1
                    border.color: "#232A33"

                    Column {
                        id: kbCardCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        anchors.topMargin: 14
                        spacing: 8

                        Row {
                            spacing: 10
                            Text {
                                text: "KEYBOARD"
                                color: win.cMetal
                                font.family: "DejaVu Sans"
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                font.letterSpacing: 1.2
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            Text {
                                objectName: "kbSummary"
                                text: ((win.sysInfo && win.sysInfo.keyboard) ? win.sysInfo.keyboard : "—")
                                color: win.cWhite
                                font.family: "DejaVu Sans"
                                font.pixelSize: 12
                                anchors.verticalCenter: parent.verticalCenter
                            }
                        }
                        Flow {
                            id: kbFlow
                            width: parent.width
                            spacing: 6
                            Repeater {
                                model: (win.sysInfo && win.sysInfo.keyboards) ? win.sysInfo.keyboards : []
                                delegate: Rectangle {
                                    property bool current: win.sysInfo && win.sysInfo.keyboard === modelData.id
                                    height: 24
                                    width: kbChipLabel.implicitWidth + 16
                                    radius: 7
                                    color: current
                                           ? "#3A1416"
                                           : (kbChipMouse.containsMouse ? "#2E3540" : "#232830")
                                    border.width: 1
                                    border.color: current
                                                 ? "#F05A5A"
                                                 : (kbChipMouse.containsMouse ? "#3E4754" : "#343B46")
                                    Text {
                                        id: kbChipLabel
                                        anchors.centerIn: parent
                                        text: modelData.label
                                        color: current ? "#FFFFFF" : win.cWhite
                                        font.family: "DejaVu Sans"
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                    }
                                    MouseArea {
                                        id: kbChipMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: win.keyboardAction(modelData.id)
                                    }
                                }
                            }
                        }
                        Text {
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: win.kbMessage.length
                                  ? win.kbMessage
                                  : "Console keymap (localectl) and desktop layout for new sessions"
                            color: win.kbMessage.length > 0 && !win.kbMessageOk
                                   ? "#F05A5A"
                                   : (win.kbMessage.length ? "#4CC38A" : win.cMetalDim)
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                        }
                    }
                }

                // Network proxy control for the System pane: writes
                // /etc/xyldara/proxy.conf and /etc/profile.d/xyldara-proxy.sh.
                Rectangle {
                    visible: win.pane === "system"
                    width: rowsCol.width
                    height: proxyCardCol.implicitHeight + 28
                    radius: 10
                    color: "#151920"
                    border.width: 1
                    border.color: "#232A33"

                    Column {
                        id: proxyCardCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        anchors.topMargin: 14
                        spacing: 10

                        Row {
                            spacing: 10
                            Text {
                                text: "NETWORK PROXY"
                                color: win.cMetal
                                font.family: "DejaVu Sans"
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                font.letterSpacing: 1.2
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            Text {
                                objectName: "proxySummary"
                                text: (win.sysInfo && win.sysInfo.proxy && win.sysInfo.proxy.length)
                                      ? win.sysInfo.proxy : "Not set"
                                color: (win.sysInfo && win.sysInfo.proxy && win.sysInfo.proxy.length)
                                       ? win.cWhite : win.cMetalDim
                                font.family: "DejaVu Sans"
                                font.pixelSize: 12
                                anchors.verticalCenter: parent.verticalCenter
                            }
                        }
                        Row {
                            spacing: 10
                            Rectangle {
                                width: 260
                                height: 34
                                radius: 8
                                color: "#0F1216"
                                border.width: 1
                                border.color: proxyBox.activeFocus ? win.cRed : "#343B46"
                                TextInput {
                                    id: proxyBox
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    verticalAlignment: TextInput.AlignVCenter
                                    color: win.cWhite
                                    selectionColor: win.cRed
                                    selectedTextColor: "#FFFFFF"
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 12
                                    clip: true
                                    text: win.proxyInput
                                    onTextEdited: win.proxyInput = text
                                    onAccepted: win.proxyAction("set-proxy", win.proxyInput)
                                    Keys.onPressed: function (event) {
                                        if (event.key === Qt.Key_Escape) {
                                            keyCatcher.forceActiveFocus();
                                            event.accepted = true;
                                        }
                                    }
                                }
                            }
                            NetButton {
                                id: proxyApplyButton
                                label: "Apply"
                                primary: true
                                enabled: !win.sysBusy
                                onClicked: win.proxyAction("set-proxy", win.proxyInput)
                            }
                            NetButton {
                                id: proxyClearButton
                                label: "Clear"
                                enabled: !win.sysBusy
                                onClicked: win.proxyAction("clear-proxy", "")
                            }
                        }
                        Text {
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: win.proxyMessage.length
                                  ? win.proxyMessage
                                  : "Sets http_proxy / https_proxy for new login shells  ·  saved in /etc/xyldara/proxy.conf"
                            color: win.proxyMessage.length > 0 && !win.proxyMessageOk
                                   ? "#F05A5A"
                                   : (win.proxyMessage.length ? "#4CC38A" : win.cMetalDim)
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                        }
                    }
                }

                // Screen controls for the Display pane: the active labwc
                // output, its modes (wlr-randr), and the scale presets.
                Rectangle {
                    visible: win.pane === "display"
                    width: rowsCol.width
                    height: screenCardCol.implicitHeight + 28
                    radius: 10
                    color: "#151920"
                    border.width: 1
                    border.color: "#232A33"

                    Column {
                        id: screenCardCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        anchors.topMargin: 14
                        spacing: 8

                        Row {
                            spacing: 10
                            Text {
                                text: "SCREEN"
                                color: win.cMetal
                                font.family: "DejaVu Sans"
                                font.pixelSize: 11
                                font.weight: Font.DemiBold
                                font.letterSpacing: 1.2
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            Text {
                                objectName: "screenSummary"
                                text: win.screenSummary()
                                color: win.cWhite
                                font.family: "DejaVu Sans"
                                font.pixelSize: 12
                                anchors.verticalCenter: parent.verticalCenter
                            }
                        }
                        Text {
                            text: "RESOLUTION"
                            color: win.cMetal
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.2
                        }
                        Flow {
                            id: modeFlow
                            width: parent.width
                            spacing: 6
                            Repeater {
                                model: win.screenModes()
                                delegate: Rectangle {
                                    height: 24
                                    width: chipLabel.implicitWidth + 16
                                    radius: 7
                                    color: modelData.current
                                           ? "#3A1416"
                                           : (chipMouse.containsMouse ? "#2E3540" : "#232830")
                                    border.width: 1
                                    border.color: modelData.current
                                                 ? "#F05A5A"
                                                 : (chipMouse.containsMouse ? "#3E4754" : "#343B46")
                                    Text {
                                        id: chipLabel
                                        anchors.centerIn: parent
                                        text: modelData.label
                                        color: modelData.current ? "#FFFFFF" : win.cWhite
                                        font.family: "DejaVu Sans"
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                    }
                                    MouseArea {
                                        id: chipMouse
                                        anchors.fill: parent
                                        hoverEnabled: true
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: win.displayToggle("set-mode", modelData.arg)
                                    }
                                }
                            }
                        }
                        Text {
                            text: "SCALE"
                            color: win.cMetal
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.2
                        }
                        Row {
                            spacing: 10
                            NetButton {
                                id: scale100Button
                                label: "100%"
                                primary: win.scalePercent() === 100
                                enabled: win.screenOutputInfo().available === true
                                onClicked: win.displayToggle("set-scale", "1")
                            }
                            NetButton {
                                id: scale75Button
                                label: "75%"
                                primary: win.scalePercent() === 75
                                enabled: win.screenOutputInfo().available === true
                                onClicked: win.displayToggle("set-scale", "0.75")
                            }
                        }
                        Text {
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: win.screenMessage.length
                                  ? win.screenMessage
                                  : "Changes the labwc output now (wlr-randr)  ·  live session only"
                            color: win.screenMessage.length > 0 && !win.screenMessageOk
                                   ? "#F05A5A"
                                   : (win.screenMessage.length ? "#4CC38A" : win.cMetalDim)
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                        }
                    }
                }

                // Top-bar clock controls for the Display pane. The Xyldara
                // shell reads /etc/xyldara/display.conf and applies changes.
                Rectangle {
                    visible: win.pane === "display"
                    width: rowsCol.width
                    height: dispCardCol.implicitHeight + 28
                    radius: 10
                    color: "#151920"
                    border.width: 1
                    border.color: "#232A33"

                    Column {
                        id: dispCardCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.leftMargin: 16
                        anchors.rightMargin: 16
                        anchors.topMargin: 14
                        spacing: 10

                        Text {
                            text: "TOP BAR CLOCK"
                            color: win.cMetal
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            font.letterSpacing: 1.2
                        }
                        Row {
                            spacing: 10
                            NetButton {
                                id: clock24Button
                                label: win.dispInfo.clock24 !== false ? "24-hour clock: On" : "24-hour clock: Off"
                                onClicked: win.displayToggle("set-clock24", win.dispInfo.clock24 !== false ? "0" : "1")
                            }
                            NetButton {
                                id: secondsButton
                                label: win.dispInfo.clock_seconds === true ? "Seconds: On" : "Seconds: Off"
                                onClicked: win.displayToggle("set-seconds", win.dispInfo.clock_seconds === true ? "0" : "1")
                            }
                        }
                        Text {
                            width: parent.width
                            wrapMode: Text.Wrap
                            text: win.dispMessage.length
                                  ? win.dispMessage
                                  : "Writes " + (win.dispInfo.path || "/etc/xyldara/display.conf")
                                    + "; the top-bar clock updates within a second."
                            color: win.dispMessage.length > 0 && !win.dispMessageOk
                                   ? "#F05A5A"
                                   : (win.dispMessage.length ? "#4CC38A" : win.cMetalDim)
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                        }
                    }
                }

                Repeater {
                    model: win.paneRows
                    delegate: factRowDelegate
                }
            }
        }

        // Result message for network actions (fixed above the scrolling pane,
        // so it stays visible while the list or the join form is scrolled).
        Rectangle {
            id: netMessageBar
            visible: win.netBarVisible
            anchors.top: paneSub.bottom
            anchors.topMargin: 10
            anchors.left: parent.left
            anchors.right: parent.right
            height: msgText.implicitHeight + 20
            radius: 8
            color: "#151920"
            border.width: 1
            border.color: win.netMessageOk ? "#2F6B4F" : "#7A2A2A"
            Text {
                id: msgText
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                text: win.netMessage
                color: win.netMessageOk ? "#4CC38A" : "#F05A5A"
                font.family: "DejaVu Sans"
                font.pixelSize: 12
                wrapMode: Text.Wrap
            }
        }

        // Network pane: NetworkManager devices, Wi-Fi scan/join, radio.
        Flickable {
            id: netFlick
            anchors.top: win.netBarVisible ? netMessageBar.bottom : paneSub.bottom
            anchors.topMargin: 16
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            visible: win.pane === "network"
            contentWidth: width
            contentHeight: netCol.height + 8
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            Column {
                id: netCol
                width: netFlick.width
                spacing: 10

                // Status card.
                Rectangle {
                    width: netCol.width
                    height: 62
                    radius: 10
                    color: "#151920"
                    border.width: 1
                    border.color: "#232A33"

                    Row {
                        anchors.left: parent.left
                        anchors.leftMargin: 16
                        anchors.right: parent.right
                        anchors.rightMargin: 16
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 10

                        Rectangle {
                            width: 9
                            height: 9
                            radius: 5
                            color: !win.net.running ? "#6E7783"
                                 : (win.net.state === "connected" ? "#4CC38A"
                                 : (win.net.state === "connecting" ? "#E0A84C" : "#D62B2B"))
                            anchors.verticalCenter: parent.verticalCenter
                        }
                        Column {
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 2
                            Text {
                                text: {
                                    if (!win.net.running)
                                        return "NetworkManager is not running";
                                    var st = win.net.state || "unknown";
                                    return st.charAt(0).toUpperCase() + st.slice(1)
                                        + "  ·  connectivity: " + (win.net.connectivity || "unknown");
                                }
                                color: win.cWhite
                                font.family: "DejaVu Sans"
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                            }
                            Text {
                                text: win.net.running
                                      ? ("NetworkManager " + (win.net.nm_version || "") + "  ·  DNS through systemd-resolved")
                                      : (win.net.error || "nmcli is not available")
                                color: win.cMetalDim
                                font.family: "DejaVu Sans"
                                font.pixelSize: 11
                            }
                        }
                    }
                }

                // Devices.
                Text {
                    text: "DEVICES"
                    color: win.cMetal
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                    font.weight: Font.DemiBold
                    font.letterSpacing: 1.2
                }
                Text {
                    visible: !(win.net.devices && win.net.devices.length)
                    text: win.net.running ? "No network devices found." : "Start NetworkManager to manage connections."
                    color: win.cMetalDim
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                }
                Repeater {
                    model: win.net.devices || []
                    Rectangle {
                        width: netCol.width
                        height: 74
                        radius: 10
                        color: "#151920"
                        border.width: 1
                        border.color: "#232A33"

                        Column {
                            anchors.left: parent.left
                            anchors.right: devButtons.left
                            anchors.rightMargin: 12
                            anchors.leftMargin: 16
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 5

                            Row {
                                spacing: 8
                                Text {
                                    text: modelData.device
                                    color: win.cWhite
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 13
                                    font.weight: Font.DemiBold
                                }
                                Text {
                                    text: modelData.type === "ethernet" ? "Ethernet"
                                          : (modelData.type === "wifi" ? "Wi-Fi" : modelData.type)
                                    color: win.cMetalDim
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 12
                                }
                                Rectangle {
                                    width: devStateText.implicitWidth + 16
                                    height: 20
                                    radius: 10
                                    color: "#1B2027"
                                    border.width: 1
                                    border.color: modelData.state === "connected" ? "#2F6B4F" : "#2C333D"
                                    Text {
                                        id: devStateText
                                        anchors.centerIn: parent
                                        text: modelData.state
                                        color: modelData.state === "connected" ? "#4CC38A" : win.cMetal
                                        font.family: "DejaVu Sans"
                                        font.pixelSize: 10
                                        font.weight: Font.DemiBold
                                    }
                                }
                            }
                            Text {
                                width: parent.width
                                text: (modelData.connection && modelData.connection.length
                                          ? "Connection: " + modelData.connection
                                          : "No active connection")
                                      + (modelData.ip4 && modelData.ip4.length
                                          ? "  ·  IPv4 " + modelData.ip4.join(", ")
                                          : "  ·  no IPv4 address")
                                      + (modelData.mac ? "  ·  MAC " + modelData.mac : "")
                                color: win.cMetal
                                font.family: "DejaVu Sans"
                                font.pixelSize: 12
                                wrapMode: Text.Wrap
                            }
                        }

                        Row {
                            id: devButtons
                            anchors.right: parent.right
                            anchors.rightMargin: 14
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 8
                            NetButton {
                                visible: modelData.managed && modelData.state === "connected"
                                label: "Disconnect"
                                enabled: !win.netBusy
                                onClicked: win.networkAction("disconnect", modelData.device, "")
                            }
                            NetButton {
                                visible: modelData.managed && modelData.state !== "connected"
                                         && modelData.state !== "unavailable"
                                         && modelData.state !== "unmanaged"
                                label: "Connect"
                                primary: true
                                enabled: !win.netBusy
                                onClicked: win.networkAction("connect", modelData.device, "")
                            }
                        }
                    }
                }

                // Wi-Fi.
                Text {
                    text: "WI-FI"
                    color: win.cMetal
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                    font.weight: Font.DemiBold
                    font.letterSpacing: 1.2
                }
                Rectangle {
                    width: netCol.width
                    height: wifiCol.implicitHeight + 28
                    radius: 10
                    color: "#151920"
                    border.width: 1
                    border.color: "#232A33"

                    Column {
                        id: wifiCol
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.top: parent.top
                        anchors.leftMargin: 14
                        anchors.rightMargin: 14
                        anchors.topMargin: 14
                        spacing: 10

                        Row {
                            spacing: 10
                            Rectangle {
                                width: 9
                                height: 9
                                radius: 5
                                color: win.net.wifi_radio ? "#4CC38A" : "#6E7783"
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            Text {
                                text: win.net.has_wifi
                                      ? (win.net.wifi_radio ? "Wi-Fi radio on" : "Wi-Fi radio off")
                                      : "No Wi-Fi hardware detected"
                                color: win.cWhite
                                font.family: "DejaVu Sans"
                                font.pixelSize: 13
                                font.weight: Font.DemiBold
                                anchors.verticalCenter: parent.verticalCenter
                            }
                            NetButton {
                                label: win.net.wifi_radio ? "Turn Wi-Fi off" : "Turn Wi-Fi on"
                                enabled: win.net.running === true && !win.netBusy
                                anchors.verticalCenter: parent.verticalCenter
                                onClicked: win.networkAction(win.net.wifi_radio ? "wifi-off" : "wifi-on", "", "")
                            }
                            NetButton {
                                label: win.netBusy ? "Scanning…" : "Scan"
                                enabled: win.net.running === true && win.net.has_wifi === true && !win.netBusy
                                anchors.verticalCenter: parent.verticalCenter
                                onClicked: win.networkAction("scan", "", "")
                            }
                        }

                        Text {
                            visible: !win.net.has_wifi
                            width: wifiCol.width
                            wrapMode: Text.Wrap
                            text: "NetworkManager manages wired connections here. Wi-Fi controls appear when a wireless adapter is present. Wireless networks use wpa_supplicant; DNS uses systemd-resolved."
                            color: win.cMetalDim
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                        }
                        Text {
                            visible: win.net.has_wifi && !(win.net.wifi && win.net.wifi.length)
                            text: win.netBusy ? "Scanning for Wi-Fi networks…" : "No Wi-Fi networks in range. Press Scan to search again."
                            color: win.cMetalDim
                            font.family: "DejaVu Sans"
                            font.pixelSize: 11
                        }

                        Repeater {
                            model: win.net.wifi || []
                            Rectangle {
                                width: wifiCol.width
                                height: 42
                                radius: 8
                                color: win.selectedWifi === index ? "#232830" : "#11151A"
                                border.width: 1
                                border.color: win.selectedWifi === index ? "#D62B2B" : "#232A33"

                                MouseArea {
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: win.selectWifi(index, modelData.ssid)
                                }
                                Text {
                                    anchors.left: parent.left
                                    anchors.leftMargin: 12
                                    anchors.right: wifiMeta.left
                                    anchors.rightMargin: 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: modelData.ssid
                                    elide: Text.ElideRight
                                    color: win.cWhite
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                }
                                Row {
                                    id: wifiMeta
                                    anchors.right: parent.right
                                    anchors.rightMargin: 12
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 10
                                    Text {
                                        visible: modelData.in_use
                                        text: "Connected"
                                        color: "#4CC38A"
                                        font.family: "DejaVu Sans"
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                        anchors.verticalCenter: parent.verticalCenter
                                    }
                                    Text {
                                        text: (modelData.security && modelData.security.length ? modelData.security : "Open")
                                        color: win.cMetalDim
                                        font.family: "DejaVu Sans"
                                        font.pixelSize: 11
                                        anchors.verticalCenter: parent.verticalCenter
                                    }
                                    Text {
                                        text: modelData.signal + "%"
                                        color: win.cMetal
                                        font.family: "DejaVu Sans"
                                        font.pixelSize: 11
                                        font.weight: Font.DemiBold
                                        anchors.verticalCenter: parent.verticalCenter
                                    }
                                }
                            }
                        }

                        // Join form for the selected Wi-Fi network.
                        Rectangle {
                            visible: win.selectedWifi >= 0 && win.wifiSsid !== ""
                            width: wifiCol.width
                            height: joinCol.implicitHeight + 24
                            radius: 8
                            color: "#11151A"
                            border.width: 1
                            border.color: "#3A424E"

                            Column {
                                id: joinCol
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.top: parent.top
                                anchors.leftMargin: 12
                                anchors.rightMargin: 12
                                anchors.topMargin: 10
                                spacing: 8

                                Text {
                                    text: "Join \"" + win.wifiSsid + "\""
                                    color: win.cWhite
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 12
                                    font.weight: Font.DemiBold
                                }
                                Row {
                                    spacing: 8
                                    Rectangle {
                                        width: 240
                                        height: 32
                                        radius: 8
                                        color: "#0D1014"
                                        border.width: 1
                                        border.color: wifiInput.activeFocus ? "#D62B2B" : "#343B46"
                                        TextInput {
                                            id: wifiInput
                                            anchors.fill: parent
                                            anchors.leftMargin: 10
                                            anchors.rightMargin: 10
                                            verticalAlignment: TextInput.AlignVCenter
                                            echoMode: TextInput.Password
                                            passwordCharacter: "●"
                                            color: win.cWhite
                                            selectionColor: "#D62B2B"
                                            font.family: "DejaVu Sans"
                                            font.pixelSize: 12
                                            clip: true
                                            text: win.wifiPassword
                                            onTextEdited: win.wifiPassword = text
                                            onAccepted: win.submitWifi()
                                        }
                                        Text {
                                            visible: wifiInput.text.length === 0
                                            anchors.left: parent.left
                                            anchors.leftMargin: 10
                                            anchors.verticalCenter: parent.verticalCenter
                                            text: "Password"
                                            color: win.cMetalDim
                                            font.family: "DejaVu Sans"
                                            font.pixelSize: 12
                                        }
                                    }
                                    NetButton {
                                        label: win.netBusy ? "Connecting…" : "Connect"
                                        primary: true
                                        enabled: !win.netBusy
                                        anchors.verticalCenter: parent.verticalCenter
                                        onClicked: win.submitWifi()
                                    }
                                    NetButton {
                                        label: "Cancel"
                                        enabled: !win.netBusy
                                        anchors.verticalCenter: parent.verticalCenter
                                        onClicked: win.selectWifi(-1, "")
                                    }
                                }
                                Text {
                                    text: "Open networks need no password. WPA/WPA2/WPA3 passwords go to NetworkManager (wpa_supplicant)."
                                    color: win.cMetalDim
                                    font.family: "DejaVu Sans"
                                    font.pixelSize: 11
                                }
                            }
                        }
                    }
                }

                Text {
                    visible: win.netBusy
                    text: "Talking to NetworkManager…"
                    color: win.cMetalDim
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }

                Text {
                    width: netCol.width
                    wrapMode: Text.Wrap
                    text: "Profile: /etc/NetworkManager/system-connections  ·  DHCP client: NetworkManager internal  ·  Wi-Fi backend: wpa_supplicant  ·  DNS: systemd-resolved"
                    color: win.cMetalDim
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
            }
        }
    }

    Component.onCompleted: {
        refresh()
        keyCatcher.forceActiveFocus()
    }
}
