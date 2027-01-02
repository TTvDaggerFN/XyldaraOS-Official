// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Updater 0.1.0 whole-OS update window. Content origin on the
// 1280x800 desktop is screen (140, 108). Header: 0..58. Left "THIS SYSTEM"
// panel: x 16..344, y 70..502. Right "OS UPDATE" panel: x 360..984,
// y 70..502 (Check button x 376..546, Install button x 562..712,
// window y 422..454 -> screen y 530..562). Footer: y 516..560.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1000
    height: 560
    visible: true
    title: "Xyldara Updater"
    color: "#101317"

    property var statusObj: ({})
    property var releaseObj: ({})
    property bool hasChecked: false
    property bool updateAvailable: false
    property bool busy: false
    property bool installing: false
    property bool passwordOpen: false
    property string statusMessage: "Loading..."
    property bool statusOk: true

    onClosing: function(close) {
        // Keep the window open while a check or update worker runs.
        if (win.busy)
            close.accepted = false
    }

    Connections {
        target: updater
        function onCheckFinished(result) {
            var r = null
            try {
                r = JSON.parse(result)
            } catch (e) {
                r = null
            }
            win.busy = false
            win.hasChecked = true
            if (r && r.ok === true && r.release) {
                win.releaseObj = r.release || ({})
                win.updateAvailable = r.release.update_available === true
                win.statusOk = true
                win.statusMessage = r.message || "Update repository checked."
            } else {
                win.updateAvailable = false
                win.statusOk = false
                win.statusMessage = (r && r.message) || "Check failed."
            }
        }
        function onInstallFinished(result) {
            var r = null
            try {
                r = JSON.parse(result)
            } catch (e) {
                r = null
            }
            win.busy = false
            win.installing = false
            win.passwordOpen = false
            if (r && r.ok === true) {
                var msg = r.message || "Update installed."
                win.updateAvailable = false
                applyStatus(JSON.parse(updater.refresh()))
                win.statusOk = true
                win.statusMessage = msg
            } else {
                win.statusOk = false
                win.statusMessage = (r && r.message) || "Update failed."
            }
        }
        function onStepFinished(name, ok, detail) {
            win.statusOk = true
            win.statusMessage = "Installing update: " + detail
        }
    }

    function fact(value) {
        return (value === undefined || value === null || value === "") ? "—" : String(value)
    }
    function gib(bytes) {
        if (!bytes) return "—"
        return (bytes / 1073741824).toFixed(2) + " GiB"
    }
    function installedText() {
        return statusObj.installed === true ? "Installed system" : "Live ISO (RAM only)"
    }
    function keysText() {
        var keys = statusObj.trusted_keys
        if (!keys || keys.length === 0) return "no trusted keys"
        return keys.length + " key: " + keys[0]
    }
    function notesText() {
        return fact(releaseObj.notes)
    }
    function applyStatus(r) {
        if (r.ok === true && r.status) {
            statusObj = r.status || ({})
            statusOk = true
            statusMessage = r.message || "Ready."
        } else {
            statusOk = false
            statusMessage = r.message || "Xyldara Updater is not ready."
        }
    }
    function checkUpdates() {
        if (busy) return
        busy = true
        statusOk = true
        statusMessage = "Checking the signed update repository..."
        updater.startCheck()
    }
    function installUpdate() {
        if (busy || !updateAvailable || statusObj.installed !== true) return
        if (statusObj.is_root !== true) {
            passField.text = ""
            passwordOpen = true
            return
        }
        startInstallWithPassword("")
    }
    function startInstallWithPassword(password) {
        if (busy) return
        busy = true
        installing = true
        passwordOpen = false
        statusOk = true
        statusMessage = "Installing update: starting..."
        updater.startInstall(password)
        passField.text = ""
    }

    Component.onCompleted: {
        applyStatus(JSON.parse(updater.refresh()))
    }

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
            text: "Xyldara Updater"
            color: "#F2F4F7"
            font.family: "DejaVu Sans"
            font.pixelSize: 18
            font.weight: Font.DemiBold
        }
        Rectangle {
            x: 232
            anchors.verticalCenter: parent.verticalCenter
            width: badgeText.implicitWidth + 20
            height: 24
            radius: 12
            color: "#232830"
            border.width: 1
            border.color: "#343B46"
            Text {
                id: badgeText
                anchors.centerIn: parent
                text: "0.1.0 Preview"
                color: "#AEB6C2"
                font.family: "DejaVu Sans"
                font.pixelSize: 11
            }
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            text: "Whole-OS update · signed repository"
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

    // Left panel: this system (x 16..344, y 70..502)
    Rectangle {
        x: 16
        y: 70
        width: 328
        height: 432
        radius: 10
        color: "#14171C"
        border.width: 1
        border.color: "#232830"

        Text {
            x: 16
            y: 14
            text: "THIS SYSTEM"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Repeater {
            model: [
                { key: "SYSTEM", value: fact(statusObj.os_pretty) },
                { key: "VERSION", value: fact(statusObj.os_version) },
                { key: "KERNEL", value: fact(statusObj.kernel) },
                { key: "INSTALLED", value: installedText() },
                { key: "HOST", value: fact(statusObj.hostname) + (statusObj.user ? " · " + statusObj.user : "") },
                { key: "UPDATE SOURCE", value: fact(statusObj.repo) },
                { key: "SIGNED BY", value: keysText() }
            ]
            delegate: Item {
                x: 16
                y: 44 + index * 50
                width: 296
                height: 44
                Text {
                    x: 0
                    y: 0
                    text: modelData.key
                    color: "#8E98A6"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                }
                Text {
                    x: 0
                    y: 15
                    width: 296
                    elide: Text.ElideRight
                    text: modelData.value
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
            }
        }
    }

    // Right panel: OS update (x 360..984, y 70..502)
    Rectangle {
        x: 360
        y: 70
        width: 624
        height: 432
        radius: 10
        color: "#14171C"
        border.width: 1
        border.color: "#232830"

        Text {
            x: 16
            y: 14
            text: "OS UPDATE"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Rectangle {
            anchors.right: parent.right
            anchors.rightMargin: 16
            y: 8
            width: stateText.implicitWidth + 20
            height: 24
            radius: 12
            color: "#232830"
            border.width: 1
            border.color: win.updateAvailable ? "#F05A5A" : (win.hasChecked ? "#4CC38A" : "#343B46")
            Text {
                id: stateText
                anchors.centerIn: parent
                text: win.updateAvailable ? "Update available" : (win.hasChecked ? "Up to date" : "Not checked")
                color: win.updateAvailable ? "#F05A5A" : (win.hasChecked ? "#4CC38A" : "#AEB6C2")
                font.family: "DejaVu Sans"
                font.pixelSize: 10
            }
        }

        // Release details
        Column {
            x: 16
            y: 48
            width: 592
            spacing: 8
            visible: releaseObj && releaseObj.version !== undefined

            Text {
                text: "XYLDARA OS " + fact(releaseObj.version)
                color: "#F2F4F7"
                font.family: "DejaVu Sans"
                font.pixelSize: 20
                font.weight: Font.DemiBold
            }
            Text {
                width: 592
                elide: Text.ElideRight
                text: fact(notesText())
                color: "#AEB6C2"
                font.family: "DejaVu Sans"
                font.pixelSize: 12
            }
            Rectangle {
                width: 592
                height: 1
                color: "#232830"
            }
            Text {
                text: "ISO FILE"
                color: "#8E98A6"
                font.family: "DejaVu Sans"
                font.pixelSize: 10
                font.weight: Font.DemiBold
            }
            Text {
                width: 592
                elide: Text.ElideRight
                text: fact(releaseObj.iso) + " · " + gib(releaseObj.size) + " · " + fact(releaseObj.signature)
                color: "#F2F4F7"
                font.family: "DejaVu Sans"
                font.pixelSize: 11
            }
            Text {
                text: "SHA-256"
                color: "#8E98A6"
                font.family: "DejaVu Sans"
                font.pixelSize: 10
                font.weight: Font.DemiBold
            }
            Text {
                width: 592
                wrapMode: Text.WrapAnywhere
                text: fact(releaseObj.sha256)
                color: "#AEB6C2"
                font.family: "DejaVu Sans"
                font.pixelSize: 10
            }
        }

        Column {
            x: 16
            y: 56
            width: 592
            spacing: 8
            visible: !releaseObj || releaseObj.version === undefined

            Text {
                width: 592
                wrapMode: Text.Wrap
                text: "Check the signed update repository for a new XYLDARA OS release."
                color: "#F2F4F7"
                font.family: "DejaVu Sans"
                font.pixelSize: 14
            }
            Text {
                width: 592
                wrapMode: Text.Wrap
                text: "The updater reads index.json and its Ed25519 signature, checks the ISO size and SHA-256, then updates the installed system. The live ISO runs from RAM only; install XYLDARA OS to a disk to enable updates."
                color: "#8E98A6"
                font.family: "DejaVu Sans"
                font.pixelSize: 11
            }
        }

        // Buttons: window centers Check (461, 438) -> screen (601, 546),
        // Install (787, 438) -> screen (927, 546).
        UpdaterButton {
            x: 16
            y: 352
            width: 170
            height: 32
            label: "Check for updates"
            enabled: !win.busy
            onClicked: win.checkUpdates()
        }
        UpdaterButton {
            x: 202
            y: 352
            width: 150
            height: 32
            label: "Install update"
            primary: true
            enabled: win.updateAvailable && win.statusObj.installed === true && !win.busy
            onClicked: win.installUpdate()
        }
        Text {
            x: 16
            y: 394
            width: 592
            wrapMode: Text.Wrap
            text: "Install replaces the OS files and keeps accounts, home, fstab, machine-id, and XYLDARA settings. It needs root and about 3x the ISO size free in /var/tmp. Restart after the update to use the new kernel."
            color: "#6E7783"
            font.family: "DejaVu Sans"
            font.pixelSize: 10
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
            width: 720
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
            text: "Ed25519 signed index · GitHub updates branch"
            color: "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 10
        }
    }

    // Administrator password dialog for non-root desktop sessions.
    Rectangle {
        anchors.fill: parent
        z: 100
        visible: win.passwordOpen
        color: "#CC0B0D10"

        MouseArea {
            anchors.fill: parent
        }

        Rectangle {
            width: 460
            height: 220
            anchors.centerIn: parent
            radius: 10
            color: "#171A1F"
            border.width: 1
            border.color: "#2C333D"

            Text {
                x: 24
                y: 22
                text: "Administrator password"
                color: "#F2F4F7"
                font.family: "DejaVu Sans"
                font.pixelSize: 16
                font.weight: Font.DemiBold
            }
            Text {
                x: 24
                y: 54
                width: 412
                wrapMode: Text.Wrap
                text: "Installing an update replaces the OS files. Enter the administrator password to continue."
                color: "#AEB6C2"
                font.family: "DejaVu Sans"
                font.pixelSize: 11
            }
            Rectangle {
                x: 24
                y: 106
                width: 412
                height: 36
                radius: 6
                color: "#101317"
                border.width: 1
                border.color: passField.activeFocus ? "#4CC38A" : "#2C333D"

                TextInput {
                    id: passField
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    verticalAlignment: TextInput.AlignVCenter
                    echoMode: TextInput.Password
                    color: "#F2F4F7"
                    selectionColor: "#2F6F52"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 13
                    clip: true
                    focus: win.passwordOpen
                    Keys.onReturnPressed: {
                        if (passField.text.length > 0)
                            win.startInstallWithPassword(passField.text)
                    }
                    Keys.onEscapePressed: {
                        passField.text = ""
                        win.passwordOpen = false
                    }
                }
            }
            UpdaterButton {
                x: 24
                y: 160
                width: 120
                height: 32
                label: "Cancel"
                onClicked: {
                    passField.text = ""
                    win.passwordOpen = false
                }
            }
            UpdaterButton {
                x: 316
                y: 160
                width: 120
                height: 32
                label: "Install"
                primary: true
                enabled: passField.text.length > 0 && !win.busy
                onClicked: win.startInstallWithPassword(passField.text)
            }
        }
    }
}
