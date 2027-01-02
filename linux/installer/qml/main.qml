// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Installer 0.1.0 window. Content origin on the 1280x800 desktop is
// screen (140, 108). Header: 0..58. Left "This live system / Install plan"
// panel: x 16..344, y 70..502. Right "Target disk / Install progress" panel:
// x 360..984, y 70..502. Install button center window (472, 456) -> screen
// (612, 564). Disk row 0 center window (672, 126) -> screen (812, 234).
// Confirmation dialog: window x 250..750, y 84..454. Account fields in the
// dialog: user name center window (373, 235) -> screen (513, 343); password
// center window (604, 235) -> screen (744, 343); confirm password center
// window (373, 291) -> screen (513, 399). Cancel center window (380, 402) ->
// screen (520, 510); Erase and install center window (600, 402) -> screen
// (740, 510). Footer: y 516..560 (status text screen x 164..900).
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1000
    height: 560
    visible: true
    title: "Xyldara Installer"
    color: "#101317"

    property var systemFacts: ({})
    property var planDisk: ({})
    property string selectedPath: ""
    property int eligibleCount: 0
    property int diskCount: 0
    property bool busy: false
    property bool statusOk: true
    property string statusMessage: "Loading..."
    property string page: "main"
    property bool installed: false

    onClosing: function(close) {
        // Keep the window open while the install worker runs; closing the
        // window would exit the app and stop the install midway.
        if (win.busy)
            close.accepted = false
    }

    Connections {
        target: installer
        function onInstallFinished(result) {
            var r = null
            try {
                r = JSON.parse(result)
            } catch (e) {
                r = null
            }
            applyResult(r)
        }
        function onStepFinished(name, ok, detail) {
            for (var i = 0; i < stepModel.count; ++i) {
                if (stepModel.get(i).name === name) {
                    stepModel.setProperty(i, "stateText", ok === true ? "OK" : "FAIL")
                    stepModel.setProperty(i, "stateCode", ok === true ? 1 : 2)
                    break
                }
            }
            win.statusMessage = "Installing XYLDARA OS: " + name + " — " + detail
        }
    }

    function fact(v) {
        return (v === undefined || v === null || v === "") ? "—" : String(v)
    }
    function gib(bytes) {
        return (Number(bytes) / 1073741824).toFixed(1)
    }
    function findDisk(path) {
        for (var i = 0; i < diskModel.count; ++i) {
            var m = diskModel.get(i)
            if (m.path === path) return m
        }
        return null
    }
    function selectDisk(path) {
        if (win.busy) return
        var d = findDisk(path)
        if (!d || !d.eligible) return
        win.selectedPath = path
        win.planDisk = d
        for (var i = 0; i < diskModel.count; ++i) {
            diskModel.setProperty(i, "selected", diskModel.get(i).path === path)
        }
        win.statusOk = true
        win.statusMessage = "Target " + path + " selected. Press Install XYLDARA OS."
    }
    function applyInfo(r) {
        if (r && r.ok === true && r.disks) {
            win.systemFacts = r.system || ({})
            win.eligibleCount = r.eligible || 0
            diskModel.clear()
            var first = ""
            for (var i = 0; i < r.disks.length && i < 3; ++i) {
                var d = r.disks[i]
                var sel = (d.eligible === true && r.target === d.path)
                if (sel && first === "") first = d.path
                diskModel.append({
                    name: d.name || "",
                    path: d.path || "",
                    sizeText: (d.size_gib !== undefined ? Number(d.size_gib).toFixed(1) : "0.0") + " GiB",
                    sizeBytes: d.size_bytes || 0,
                    modelName: d.model || "disk",
                    eligible: d.eligible === true,
                    reason: d.reason || "",
                    badge: d.eligible ? "READY" : "SKIP",
                    stateCode: d.eligible ? 1 : 0,
                    selected: sel
                })
            }
            win.diskCount = r.disks.length
            if (first !== "") {
                win.planDisk = findDisk(first)
                win.selectedPath = first
            } else {
                win.planDisk = ({})
                win.selectedPath = ""
            }
            win.statusOk = true
            win.statusMessage = r.message || "Ready."
        } else {
            win.statusOk = false
            win.statusMessage = (r && r.message) ? r.message : "Disk data is not available."
        }
    }
    function resetSteps() {
        for (var i = 0; i < stepModel.count; ++i) {
            stepModel.setProperty(i, "stateText", "—")
            stepModel.setProperty(i, "stateCode", 0)
        }
    }
    function applyResult(r) {
        win.busy = false
        if (r && r.ok === true && r.steps) {
            var items = r.steps
            for (var j = 0; j < items.length; ++j) {
                var st = items[j]
                for (var i = 0; i < stepModel.count; ++i) {
                    if (stepModel.get(i).name === st.name) {
                        var good = st.ok === true
                        stepModel.setProperty(i, "stateText", good ? "OK" : "FAIL")
                        stepModel.setProperty(i, "stateCode", good ? 1 : 2)
                        break
                    }
                }
            }
            win.installed = r.statusOk === true
            win.statusOk = r.statusOk === true
            if (win.installed !== true && r.failed_step !== undefined && r.failed_step !== "") {
                for (var k = 0; k < stepModel.count; ++k) {
                    if (stepModel.get(k).name === r.failed_step &&
                            stepModel.get(k).stateCode !== 2) {
                        stepModel.setProperty(k, "stateText", "FAIL")
                        stepModel.setProperty(k, "stateCode", 2)
                        break
                    }
                }
            }
            win.statusMessage = r.message || (win.installed ? "Install finished." : "Install failed.")
        } else {
            win.statusOk = false
            win.statusMessage = "Installer backend error."
        }
    }
    function openConfirm() {
        if (win.busy || win.selectedPath === "") return
        userField.text = ""
        passField.text = ""
        confirmField.text = ""
        win.page = "confirm"
        userField.forceActiveFocus()
    }
    function confirmInstall() {
        if (win.busy || win.selectedPath === "") return
        win.page = "main"
        win.busy = true
        win.statusOk = true
        win.installed = false
        win.statusMessage = "Installing XYLDARA OS to " + win.selectedPath + "..."
        resetSteps()
        // startInstall returns at once; the worker thread sends step and
        // result signals so the window stays responsive during the copy.
        installer.startInstall(win.selectedPath, userField.text,
                               passField.text, confirmField.text)
    }
    Component.onCompleted: {
        var r = null
        try {
            r = JSON.parse(installer.refresh())
        } catch (e) {
            r = null
        }
        applyInfo(r)
    }

    ListModel { id: diskModel }

    ListModel {
        id: stepModel
        ListElement { name: "validate"; label: "Check target"; stateText: "—"; stateCode: 0 }
        ListElement { name: "wipe"; label: "Wipe signatures"; stateText: "—"; stateCode: 0 }
        ListElement { name: "partition"; label: "Write GPT layout"; stateText: "—"; stateCode: 0 }
        ListElement { name: "mkfs_esp"; label: "Format ESP (FAT32)"; stateText: "—"; stateCode: 0 }
        ListElement { name: "mkfs_root"; label: "Format root (ext4)"; stateText: "—"; stateCode: 0 }
        ListElement { name: "mount"; label: "Mount target"; stateText: "—"; stateCode: 0 }
        ListElement { name: "copy_rootfs"; label: "Copy live system"; stateText: "—"; stateCode: 0 }
        ListElement { name: "configure"; label: "Configure system"; stateText: "—"; stateCode: 0 }
        ListElement { name: "user"; label: "Create user account"; stateText: "—"; stateCode: 0 }
        ListElement { name: "initramfs"; label: "Build initramfs"; stateText: "—"; stateCode: 0 }
        ListElement { name: "bootloader"; label: "Install systemd-boot"; stateText: "—"; stateCode: 0 }
        ListElement { name: "manifest"; label: "Write install manifest"; stateText: "—"; stateCode: 0 }
        ListElement { name: "unmount"; label: "Sync and unmount"; stateText: "—"; stateCode: 0 }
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
            text: "Xyldara Installer"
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
            text: "Erases the selected disk"
            color: "#E0A861"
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

    // Left panel: live system facts and the install plan (x 16..344, y 70..502)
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
            text: "THIS LIVE SYSTEM"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Repeater {
            model: [
                { key: "HOST", value: fact(win.systemFacts.hostname) },
                { key: "KERNEL", value: fact(win.systemFacts.kernel_version) },
                { key: "ROOTFS", value: win.systemFacts.rootfs_ready ? "live · ready" : "not ready" },
                { key: "BOOT MEDIA", value: fact(win.systemFacts.boot_medium) },
                { key: "DISKS", value: String(win.diskCount) },
                { key: "ELIGIBLE", value: String(win.eligibleCount) },
                { key: "USER", value: win.systemFacts.is_root ? "root" : "not root" },
                { key: "MIN DISK", value: "8.0 GiB" }
            ]
            delegate: Item {
                x: 16
                y: 36 + index * 22
                width: 296
                height: 21
                Text {
                    x: 0
                    y: 5
                    width: 108
                    text: modelData.key
                    color: "#6E7783"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 9
                    font.weight: Font.DemiBold
                }
                Text {
                    x: 110
                    y: 3
                    width: 186
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignRight
                    text: modelData.value
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
            }
        }
        Rectangle {
            x: 16
            y: 224
            width: 296
            height: 1
            color: "#232830"
        }
        Text {
            x: 16
            y: 234
            text: "INSTALL PLAN"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Repeater {
            model: [
                { key: "TARGET", value: win.selectedPath !== "" ? win.selectedPath : "—" },
                { key: "SIZE", value: win.planDisk && win.planDisk.path ? win.planDisk.sizeText : "—" },
                { key: "ESP", value: "512 MiB · FAT32" },
                { key: "ROOT", value: (win.planDisk && win.planDisk.path)
                        ? gib(Number(win.planDisk.sizeBytes) - 537919488) + " GiB · ext4" : "—" },
                { key: "BOOT", value: "systemd-boot" },
                { key: "HOSTNAME", value: "xyldara" }
            ]
            delegate: Item {
                x: 16
                y: 256 + index * 22
                width: 296
                height: 21
                Text {
                    x: 0
                    y: 5
                    width: 108
                    text: modelData.key
                    color: "#6E7783"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 9
                    font.weight: Font.DemiBold
                }
                Text {
                    x: 110
                    y: 3
                    width: 186
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignRight
                    text: modelData.value
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
            }
        }
    }

    // Right panel: target disk list and install progress (x 360..984, y 70..502)
    Rectangle {
        x: 360
        y: 70
        width: 624
        height: 432
        radius: 10
        color: "#14171C"
        border.width: 1
        border.color: "#232830"
        clip: true

        Text {
            x: 16
            y: 14
            text: "TARGET DISK"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Rectangle {
            anchors.right: parent.right
            anchors.rightMargin: 16
            y: 8
            width: planPillText.implicitWidth + 20
            height: 24
            radius: 12
            color: "#232830"
            border.width: 1
            border.color: "#343B46"
            Text {
                id: planPillText
                anchors.centerIn: parent
                text: "UEFI · GPT"
                color: "#AEB6C2"
                font.family: "DejaVu Sans"
                font.pixelSize: 10
            }
        }
        Repeater {
            model: diskModel
            delegate: Rectangle {
                x: 12
                y: 38 + index * 40
                width: 600
                height: 36
                radius: 8
                color: model.selected ? "#1C2A25" : (diskMouse.containsMouse && model.eligible ? "#1A1F26" : "#181C22")
                border.width: 1
                border.color: model.selected ? "#2E7D5B" : "#232830"
                opacity: model.eligible ? 1.0 : 0.65

                Text {
                    x: 14
                    y: 5
                    text: model.path
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                }
                Text {
                    x: 14
                    y: 21
                    width: 260
                    elide: Text.ElideRight
                    text: model.modelName + " · " + model.sizeText
                    color: "#8E98A6"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 9
                }
                Text {
                    x: 282
                    y: 11
                    width: 226
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignRight
                    text: model.eligible ? "selected target" : model.reason
                    color: model.eligible ? "#8E98A6" : "#E0A861"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 9
                }
                Rectangle {
                    x: 518
                    y: 8
                    width: 68
                    height: 20
                    radius: 10
                    color: model.stateCode === 1 ? "#16352A" : "#2A2418"
                    border.width: 1
                    border.color: model.stateCode === 1 ? "#2E7D5B" : "#5A4A2A"
                    Text {
                        anchors.centerIn: parent
                        text: model.badge
                        color: model.stateCode === 1 ? "#4CC38A" : "#E0A861"
                        font.family: "DejaVu Sans"
                        font.pixelSize: 9
                        font.weight: Font.DemiBold
                    }
                }
                MouseArea {
                    id: diskMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    enabled: model.eligible && !win.busy
                    cursorShape: Qt.PointingHandCursor
                    onClicked: win.selectDisk(model.path)
                }
            }
        }
        Text {
            x: 16
            y: 48
            visible: diskModel.count === 0
            text: "No target disk found. Attach a blank disk of at least 8 GiB."
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }
        Text {
            x: 16
            y: 166
            width: 592
            elide: Text.ElideRight
            text: "Plan: 512 MiB ESP (FAT32) + ext4 root + systemd-boot (UEFI), root mounted by UUID"
            color: "#6E7783"
            font.family: "DejaVu Sans"
            font.pixelSize: 10
        }
        Text {
            x: 16
            y: 186
            text: "INSTALL PROGRESS"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Repeater {
            model: stepModel
            delegate: Item {
                x: 16 + Math.floor(index / 7) * 304
                y: 208 + (index % 7) * 22
                width: 286
                height: 20
                Text {
                    x: 0
                    y: 3
                    width: 196
                    elide: Text.ElideRight
                    text: (index + 1) + ". " + model.label
                    color: model.stateCode === 2 ? "#F05A5A" : (model.stateCode === 1 ? "#F2F4F7" : "#8E98A6")
                    font.family: "DejaVu Sans"
                    font.pixelSize: 10
                }
                Text {
                    x: 200
                    y: 3
                    width: 84
                    horizontalAlignment: Text.AlignRight
                    text: model.stateText
                    color: model.stateCode === 1 ? "#4CC38A" : (model.stateCode === 2 ? "#F05A5A" : "#6E7783")
                    font.family: "DejaVu Sans"
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                }
                Rectangle {
                    x: 0
                    y: 19
                    width: 286
                    height: 1
                    color: "#1E232A"
                }
            }
        }

        // Install button: window x 372..572, y 438..474 -> screen center (612, 564)
        InstallerButton {
            x: 12
            y: 368
            width: 200
            height: 36
            label: win.installed ? "Install again" : "Install XYLDARA OS"
            primary: true
            enabled: !win.busy && win.selectedPath !== ""
            onClicked: win.openConfirm()
        }
        Text {
            x: 224
            y: 362
            width: 384
            height: 44
            wrapMode: Text.WordWrap
            text: "Preview installer. You set the user name and password in the next step. The selected disk is erased after you confirm."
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
            width: 760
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
            text: "Xyldara Installer 0.1.0 · preview"
            color: "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 10
        }
    }

    // Confirmation overlay (page "confirm")
    Item {
        anchors.fill: parent
        visible: win.page === "confirm"
        z: 50

        Rectangle {
            anchors.fill: parent
            color: "#C40A0C10"
        }
        MouseArea {
            anchors.fill: parent
            hoverEnabled: false
            onClicked: {}
            onWheel: {}
        }
        Rectangle {
            x: 250
            y: 84
            width: 500
            height: 370
            radius: 12
            color: "#171A1F"
            border.width: 1
            border.color: "#3A4250"

            Text {
                x: 28
                y: 18
                width: 444
                wrapMode: Text.WordWrap
                text: "Erase " + win.selectedPath + " and install XYLDARA OS?"
                color: "#F2F4F7"
                font.family: "DejaVu Sans"
                font.pixelSize: 17
                font.weight: Font.DemiBold
            }
            Text {
                x: 28
                y: 50
                width: 444
                wrapMode: Text.WordWrap
                text: "All data on " + win.selectedPath + " ("
                      + (win.planDisk && win.planDisk.sizeText ? win.planDisk.sizeText : "") + ") will be erased. "
                      + "New layout: GPT, 512 MiB EFI system partition (FAT32) and an ext4 root filesystem. "
                      + "The installer creates your user account and locks the preview accounts."
                color: "#C9D1DB"
                font.family: "DejaVu Sans"
                font.pixelSize: 11
            }
            Text {
                x: 28
                y: 118
                text: "USER NAME"
                color: "#8E98A6"
                font.family: "DejaVu Sans"
                font.pixelSize: 9
                font.weight: Font.DemiBold
            }
            Rectangle {
                x: 28
                y: 136
                width: 190
                height: 30
                radius: 6
                color: "#101317"
                border.width: 1
                border.color: userField.activeFocus ? "#C62828" : "#343B46"
                // User name field center window (373, 235) -> screen (513, 343)
                TextInput {
                    id: userField
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    verticalAlignment: TextInput.AlignVCenter
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                    selectionColor: "#7A1F1F"
                    selectedTextColor: "#FFFFFF"
                    clip: true
                    KeyNavigation.tab: passField
                }
            }
            Text {
                x: 236
                y: 118
                text: "PASSWORD"
                color: "#8E98A6"
                font.family: "DejaVu Sans"
                font.pixelSize: 9
                font.weight: Font.DemiBold
            }
            Rectangle {
                x: 236
                y: 136
                width: 236
                height: 30
                radius: 6
                color: "#101317"
                border.width: 1
                border.color: passField.activeFocus ? "#C62828" : "#343B46"
                // Password field center window (604, 235) -> screen (744, 343)
                TextInput {
                    id: passField
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    verticalAlignment: TextInput.AlignVCenter
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                    echoMode: TextInput.Password
                    selectionColor: "#7A1F1F"
                    selectedTextColor: "#FFFFFF"
                    clip: true
                    KeyNavigation.tab: confirmField
                }
            }
            Text {
                x: 28
                y: 174
                text: "CONFIRM PASSWORD"
                color: "#8E98A6"
                font.family: "DejaVu Sans"
                font.pixelSize: 9
                font.weight: Font.DemiBold
            }
            Rectangle {
                x: 28
                y: 192
                width: 190
                height: 30
                radius: 6
                color: "#101317"
                border.width: 1
                border.color: confirmField.activeFocus ? "#C62828" : "#343B46"
                // Confirm password field center window (373, 291) -> screen (513, 399)
                TextInput {
                    id: confirmField
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    verticalAlignment: TextInput.AlignVCenter
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                    echoMode: TextInput.Password
                    selectionColor: "#7A1F1F"
                    selectedTextColor: "#FFFFFF"
                    clip: true
                }
            }
            Text {
                x: 236
                y: 190
                width: 236
                height: 40
                wrapMode: Text.WordWrap
                text: "8+ characters (letters, digits, symbols; no space or ':'). Root is locked; this user gets sudo."
                color: "#6E7783"
                font.family: "DejaVu Sans"
                font.pixelSize: 9
            }
            Text {
                x: 28
                y: 236
                width: 444
                wrapMode: Text.WordWrap
                text: "This cannot be undone. The live image stays in RAM until you power off."
                color: "#E0A861"
                font.family: "DejaVu Sans"
                font.pixelSize: 10
            }
            // Cancel center window (380, 402) -> screen (520, 510)
            InstallerButton {
                x: 40
                y: 300
                width: 180
                height: 36
                label: "Cancel"
                primary: false
                enabled: !win.busy
                onClicked: win.page = "main"
            }
            // Erase and install center window (600, 402) -> screen (740, 510)
            InstallerButton {
                x: 240
                y: 300
                width: 220
                height: 36
                label: "Erase and install"
                primary: true
                enabled: !win.busy
                onClicked: win.confirmInstall()
            }
        }
    }
}
