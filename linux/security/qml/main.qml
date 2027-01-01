// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Security 0.2.0 window. Content origin on the 1280x800 desktop is
// screen (140, 108). Header: 0..58. Left "System / Audit / Schedule" panel:
// x 16..344, y 70..502 (system facts, audit summary, schedule and history).
// Right "Checks" panel: x 360..984, y 70..502. Run audit button: window
// x 372..552, y 428..462 -> screen center (602, 553). Footer: y 516..560.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1000
    height: 560
    visible: true
    title: "Xyldara Security"
    color: "#101317"

    property var systemFacts: ({})
    property bool busy: false
    property bool statusOk: true
    property string statusMessage: "Loading..."
    property int passedCount: -1
    property int failedCount: -1
    property string resultText: "Pending"
    property string scheduleText: "—"
    property string historyText: "—"
    property string lastAuditText: "—"

    function scheduleLabel(s) {
        if (!s) return "—"
        var cal = s.calendar || "daily"
        if (s.enabled && s.active) return cal + " · active"
        if (s.enabled) return cal + " · enabled"
        return "not enabled"
    }
    function applyHistory(h) {
        if (!h) return
        var total = h.total || 0
        historyText = total + " recorded"
        if (h.last) {
            var p = h.last.passed || 0
            var f = h.last.failed || 0
            lastAuditText = (h.last.ok ? "All passed" : (f + " failed")) + " · " + p + "/" + (p + f)
        } else {
            lastAuditText = "—"
        }
    }
    function fact(value) {
        return (value === undefined || value === null || value === "") ? "—" : String(value)
    }
    function applyInfo(r) {
        if (r.ok === true && r.system) {
            systemFacts = r.system
            if (r.schedule) scheduleText = scheduleLabel(r.schedule)
            applyHistory(r.history)
            statusOk = true
            statusMessage = r.message || "Ready."
        } else {
            statusOk = false
            statusMessage = r.message || "Security data is not available."
        }
    }
    function applyRun(r) {
        if (r.ok === true && r.checks) {
            systemFacts = r.system || ({})
            var items = r.checks
            for (var j = 0; j < items.length; ++j) {
                var c = items[j]
                for (var i = 0; i < checkModel.count; ++i) {
                    if (checkModel.get(i).name === c.name) {
                        var good = c.ok === true
                        if (c.label) checkModel.setProperty(i, "label", c.label)
                        checkModel.setProperty(i, "detail", c.detail || "—")
                        checkModel.setProperty(i, "badge", good ? "PASS" : "FAIL")
                        checkModel.setProperty(i, "stateCode", good ? 1 : 2)
                        break
                    }
                }
            }
            passedCount = r.passed
            failedCount = r.failed
            resultText = r.failed === 0 ? "All passed" : (r.failed + " failed")
            if (r.schedule) scheduleText = scheduleLabel(r.schedule)
            applyHistory(r.history)
            statusOk = r.statusOk !== false
            statusMessage = r.message || "Audit finished."
        } else {
            statusOk = false
            statusMessage = r.message || "Audit failed."
        }
    }
    function runAudit() {
        if (busy) return
        busy = true
        statusOk = true
        statusMessage = "Running security audit..."
        var r = JSON.parse(security.run())
        busy = false
        applyRun(r)
    }

    ListModel {
        id: checkModel
        ListElement { name: "root_password"; label: "Root account is protected"; category: "ACCOUNTS"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "empty_passwords"; label: "No account has an empty password"; category: "ACCOUNTS"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "uid0_accounts"; label: "Only root has UID 0"; category: "ACCOUNTS"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "shadow_permissions"; label: "/etc/shadow is private to root"; category: "ACCOUNTS"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "xyldara_groups"; label: "Admin group membership is correct"; category: "ACCOUNTS"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "world_writable"; label: "No world-writable files in system paths"; category: "FILES"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "suid_safe"; label: "SUID/SGID binaries are safe"; category: "FILES"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "home_permissions"; label: "User home directory is private"; category: "FILES"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "trusted_keys"; label: "Trusted keys are root-owned and read-only"; category: "KEYS"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "aslr"; label: "ASLR is enabled"; category: "KERNEL"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "dmesg_restrict"; label: "Kernel logs are root-only"; category: "KERNEL"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "kptr_restrict"; label: "Kernel pointers are hidden"; category: "KERNEL"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "listening_sockets"; label: "No unexpected TCP listeners"; category: "NETWORK"; detail: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "remote_login"; label: "No SSH server is installed"; category: "NETWORK"; detail: "—"; badge: "—"; stateCode: 0 }
    }

    Component.onCompleted: applyInfo(JSON.parse(security.refresh()))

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
            text: "Xyldara Security"
            color: "#F2F4F7"
            font.family: "DejaVu Sans"
            font.pixelSize: 18
            font.weight: Font.DemiBold
        }
        Rectangle {
            x: 236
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
                text: "0.2.0 Preview"
                color: "#AEB6C2"
                font.family: "DejaVu Sans"
                font.pixelSize: 11
            }
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            text: "Local only · read-only"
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

    // Left panel: system snapshot and audit summary (x 16..344, y 70..502)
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
            text: "SYSTEM"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Repeater {
            model: [
                { key: "HOST", value: fact(systemFacts.hostname) },
                { key: "KERNEL", value: fact(systemFacts.kernel) },
                { key: "OS", value: fact(systemFacts.os) },
                { key: "ARCH", value: fact(systemFacts.architecture) },
                { key: "ACCOUNTS", value: fact(systemFacts.accounts) },
                { key: "UID 0", value: fact(systemFacts.uid0_accounts) },
                { key: "SUID FILES", value: fact(systemFacts.suid_files) },
                { key: "TRUSTED KEYS", value: fact(systemFacts.trusted_keys) }
            ]
            delegate: Item {
                x: 16
                y: 34 + index * 22
                width: 296
                height: 21
                Text {
                    x: 0
                    y: 5
                    width: 118
                    text: modelData.key
                    color: "#8E98A6"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                }
                Text {
                    x: 120
                    y: 3
                    width: 176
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
            y: 214
            width: 296
            height: 1
            color: "#232830"
        }
        Text {
            x: 16
            y: 221
            text: "AUDIT"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Repeater {
            model: [
                { key: "CHECKS", value: "14" },
                { key: "PASSED", value: win.passedCount < 0 ? "—" : String(win.passedCount) },
                { key: "FAILED", value: win.failedCount < 0 ? "—" : String(win.failedCount) },
                { key: "RESULT", value: win.resultText }
            ]
            delegate: Item {
                x: 16
                y: 242 + index * 22
                width: 296
                height: 21
                Text {
                    x: 0
                    y: 5
                    width: 118
                    text: modelData.key
                    color: "#8E98A6"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                }
                Text {
                    x: 120
                    y: 3
                    width: 176
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignRight
                    text: modelData.value
                    color: index === 3 && win.failedCount !== 0 ? (win.failedCount > 0 ? "#F05A5A" : "#F2F4F7") : "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                    font.weight: index === 3 ? Font.DemiBold : Font.Normal
                }
            }
        }
        Rectangle {
            x: 16
            y: 334
            width: 296
            height: 1
            color: "#232830"
        }
        Text {
            x: 16
            y: 341
            text: "SCHEDULE · HISTORY"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Repeater {
            model: [
                { key: "SCHEDULE", value: win.scheduleText },
                { key: "HISTORY", value: win.historyText },
                { key: "LAST AUDIT", value: win.lastAuditText }
            ]
            delegate: Item {
                x: 16
                y: 362 + index * 22
                width: 296
                height: 21
                Text {
                    x: 0
                    y: 5
                    width: 118
                    text: modelData.key
                    color: "#8E98A6"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                }
                Text {
                    x: 120
                    y: 3
                    width: 176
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

    // Right panel: 14 check rows and Run audit button (x 360..984, y 70..502)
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
            text: "CHECKS"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Rectangle {
            anchors.right: parent.right
            anchors.rightMargin: 16
            y: 8
            width: checkPillText.implicitWidth + 20
            height: 24
            radius: 12
            color: "#232830"
            border.width: 1
            border.color: "#343B46"
            Text {
                id: checkPillText
                anchors.centerIn: parent
                text: "14 local checks"
                color: "#AEB6C2"
                font.family: "DejaVu Sans"
                font.pixelSize: 10
            }
        }
        Repeater {
            model: checkModel
            delegate: Item {
                x: 12
                y: 36 + index * 22
                width: 600
                height: 22
                Text {
                    x: 0
                    y: 5
                    width: 62
                    text: model.category
                    color: "#6E7783"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 8
                    font.weight: Font.DemiBold
                }
                Text {
                    x: 68
                    y: 3
                    width: 324
                    elide: Text.ElideRight
                    text: model.label
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
                Text {
                    x: 396
                    y: 5
                    width: 128
                    elide: Text.ElideRight
                    horizontalAlignment: Text.AlignRight
                    text: model.detail
                    color: model.stateCode === 0 ? "#6E7783" : (model.stateCode === 1 ? "#8E98A6" : "#F05A5A")
                    font.family: "DejaVu Sans"
                    font.pixelSize: 9
                }
                Rectangle {
                    x: 544
                    y: 2
                    width: 56
                    height: 18
                    radius: 9
                    color: model.stateCode === 1 ? "#16352A" : (model.stateCode === 2 ? "#3A1D1D" : "#1B1F25")
                    border.width: 1
                    border.color: model.stateCode === 1 ? "#2E7D5B" : (model.stateCode === 2 ? "#8A3A3A" : "#343B46")
                    Text {
                        anchors.centerIn: parent
                        text: model.badge
                        color: model.stateCode === 1 ? "#4CC38A" : (model.stateCode === 2 ? "#F05A5A" : "#8E98A6")
                        font.family: "DejaVu Sans"
                        font.pixelSize: 9
                        font.weight: Font.DemiBold
                    }
                }
                Rectangle {
                    x: 0
                    y: 21
                    width: 600
                    height: 1
                    color: "#1E232A"
                }
            }
        }

        // Run audit button: window x 372..552, y 428..462 -> screen center (602, 553)
        SecurityButton {
            x: 12
            y: 358
            width: 180
            height: 34
            label: "Run audit"
            primary: true
            enabled: !win.busy
            onClicked: win.runAudit()
        }
        Text {
            x: 206
            y: 356
            width: 390
            wrapMode: Text.WordWrap
            text: "Checks accounts, file permissions, kernel settings, listeners, and trusted keys locally. Read-only."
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
            text: "Read-only · local only"
            color: "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 10
        }
    }
}
