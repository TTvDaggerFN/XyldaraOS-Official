// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Performance 0.2.0 window. Content origin on the 1280x800 desktop is
// screen (140, 108). Header: 0..58. Left "Boot / System / History" panel:
// x 16..344, y 70..502. Right "Benchmarks" panel: x 360..984, y 70..502.
// Run benchmarks button: window x 372..552, y 406..440 -> screen center
// (602, 531). Footer: y 516..560.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1000
    height: 560
    visible: true
    title: "Xyldara Performance"
    color: "#101317"

    property var systemFacts: ({})
    property var bootFacts: ({})
    property var historyFacts: ({})
    property bool busy: false
    property bool statusOk: true
    property string statusMessage: "Loading..."

    function fact(value) {
        return (value === undefined || value === null || value === "") ? "—" : String(value)
    }
    function secs(value) {
        if (value === undefined || value === null || value < 0) return "—"
        return Number(value).toFixed(2) + " s"
    }
    function slowestService() {
        var services = bootFacts.services
        if (!services || services.length === 0) return "—"
        return services[0].name + " · " + Number(services[0].seconds).toFixed(2) + " s"
    }
    function memoryText() {
        if (!systemFacts.memory_total_mib) return "unavailable"
        return Math.round(systemFacts.memory_used_mib || 0) + " used of " +
            Math.round(systemFacts.memory_total_mib) + " MiB"
    }
    function loadText() {
        return fact(systemFacts.cpu_count) + " cores · load " + Number(systemFacts.load1 || 0).toFixed(2)
    }
    function uptimeText() {
        if (systemFacts.uptime_seconds === undefined) return "—"
        return Math.round(systemFacts.uptime_seconds) + " s"
    }
    function historyTotalText() {
        if (historyFacts.total === undefined) return "—"
        return historyFacts.total + " recorded"
    }
    function lastRunText() {
        var last = historyFacts.last
        if (!last) return "—"
        var total = (last.passed || 0) + (last.failed || 0)
        return last.ok === true ? "All passed · " + last.passed + "/" + total
                                : "Failed · " + last.failed + "/" + total
    }
    function applyInfo(r) {
        if (r.ok === true && r.system) {
            systemFacts = r.system
            bootFacts = r.boot || ({})
            historyFacts = r.history || ({})
            statusOk = true
            statusMessage = r.message || "Ready."
        } else {
            statusOk = false
            statusMessage = r.message || "Performance data is not available."
        }
    }
    function benchValueText(b) {
        if (b.value === undefined || b.value === null) return "—"
        return Number(b.value).toFixed(1) + " " + b.unit
    }
    function applyBenchmarks(items) {
        for (var j = 0; j < items.length; ++j) {
            var b = items[j]
            for (var i = 0; i < benchModel.count; ++i) {
                if (benchModel.get(i).name === b.name) {
                    var good = b.ok === true
                    benchModel.setProperty(i, "valueText", benchValueText(b))
                    benchModel.setProperty(i, "badge", good ? "OK" : "FAIL")
                    benchModel.setProperty(i, "stateCode", good ? 1 : 2)
                    break
                }
            }
        }
    }
    function applyRun(r) {
        if (r.ok === true && r.benchmarks) {
            systemFacts = r.system || ({})
            bootFacts = r.boot || ({})
            historyFacts = r.history || historyFacts
            applyBenchmarks(r.benchmarks)
            statusOk = r.statusOk !== false
            statusMessage = r.message || "Benchmarks finished."
        } else {
            statusOk = false
            statusMessage = r.message || "Benchmarks failed."
        }
    }
    function runBenchmarks() {
        if (busy) return
        busy = true
        statusOk = true
        statusMessage = "Running benchmarks..."
        var r = JSON.parse(perf.run())
        busy = false
        applyRun(r)
    }

    ListModel {
        id: benchModel
        ListElement { name: "cpu_int"; label: "CPU integer"; hint: "20,000,000 xorshift64* steps"; valueText: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "cpu_float"; label: "CPU float"; hint: "10,000,000 double multiply-add steps"; valueText: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "memory_copy"; label: "Memory copy"; hint: "16 MiB x 8 memcpy passes"; valueText: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "tmpfs_write"; label: "tmpfs write"; hint: "32 MiB file + fsync under /tmp"; valueText: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "tmpfs_read"; label: "tmpfs read"; hint: "32 MiB file read back from /tmp"; valueText: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "iso_read"; label: "ISO image read"; hint: "32 MiB from the live image"; valueText: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "process_spawn"; label: "Process spawn"; hint: "fork + exec /bin/true, average of 5"; valueText: "—"; badge: "—"; stateCode: 0 }
        ListElement { name: "app_start"; label: "App start"; hint: "xyldara-perf version, average of 3"; valueText: "—"; badge: "—"; stateCode: 0 }
    }

    Component.onCompleted: applyInfo(JSON.parse(perf.refresh()))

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
            text: "Xyldara Performance"
            color: "#F2F4F7"
            font.family: "DejaVu Sans"
            font.pixelSize: 18
            font.weight: Font.DemiBold
        }
        Rectangle {
            x: 278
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

    // Left panel: boot breakdown and system snapshot (x 16..344, y 70..502)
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
            y: 12
            text: "BOOT"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Repeater {
            model: [
                { key: "KERNEL", value: secs(bootFacts.kernel_s) },
                { key: "USERSPACE", value: secs(bootFacts.userspace_s) },
                { key: "INITRD", value: secs(bootFacts.initrd_s) },
                { key: "FIRMWARE", value: secs(bootFacts.firmware_s) },
                { key: "LOADER", value: secs(bootFacts.loader_s) },
                { key: "TOTAL", value: secs(bootFacts.total_s) },
                { key: "GRAPHICAL TARGET", value: secs(bootFacts.graphical_target_s) },
                { key: "SLOWEST SERVICE", value: slowestService() }
            ]
            delegate: Item {
                x: 16
                y: 34 + index * 24
                width: 296
                height: 22
                Text {
                    x: 0
                    y: 4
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
            y: 230
            width: 296
            height: 1
            color: "#232830"
        }
        Text {
            x: 16
            y: 236
            text: "SYSTEM"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Repeater {
            model: [
                { key: "CPU", value: fact(systemFacts.cpu_model) },
                { key: "CORES", value: loadText() },
                { key: "MEMORY", value: memoryText() },
                { key: "UPTIME", value: uptimeText() }
            ]
            delegate: Item {
                x: 16
                y: 256 + index * 22
                width: 296
                height: 22
                Text {
                    x: 0
                    y: 4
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
            y: 352
            width: 296
            height: 1
            color: "#232830"
        }
        Text {
            x: 16
            y: 358
            text: "HISTORY"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Repeater {
            model: [
                { key: "HISTORY", value: historyTotalText() },
                { key: "LAST RUN", value: lastRunText() }
            ]
            delegate: Item {
                x: 16
                y: 378 + index * 22
                width: 296
                height: 22
                Text {
                    x: 0
                    y: 4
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

    // Right panel: benchmark rows and Run button (x 360..984, y 70..502)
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
            text: "BENCHMARKS"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Rectangle {
            anchors.right: parent.right
            anchors.rightMargin: 16
            y: 8
            width: benchPillText.implicitWidth + 20
            height: 24
            radius: 12
            color: "#232830"
            border.width: 1
            border.color: "#343B46"
            Text {
                id: benchPillText
                anchors.centerIn: parent
                text: "8 local benchmarks"
                color: "#AEB6C2"
                font.family: "DejaVu Sans"
                font.pixelSize: 10
            }
        }
        Repeater {
            model: benchModel
            delegate: Item {
                x: 12
                y: 42 + index * 34
                width: 600
                height: 34
                Text {
                    x: 0
                    y: 2
                    text: model.label
                    color: "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                }
                Text {
                    x: 0
                    y: 18
                    text: model.hint
                    color: "#6E7783"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 10
                }
                Text {
                    x: 344
                    y: 8
                    width: 186
                    horizontalAlignment: Text.AlignRight
                    text: model.valueText
                    color: model.stateCode === 0 ? "#8E98A6" : "#F2F4F7"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 12
                    font.weight: Font.DemiBold
                }
                Rectangle {
                    x: 540
                    y: 6
                    width: 56
                    height: 22
                    radius: 11
                    color: model.stateCode === 1 ? "#16352A" : (model.stateCode === 2 ? "#3A1D1D" : "#1B1F25")
                    border.width: 1
                    border.color: model.stateCode === 1 ? "#2E7D5B" : (model.stateCode === 2 ? "#8A3A3A" : "#343B46")
                    Text {
                        anchors.centerIn: parent
                        text: model.badge
                        color: model.stateCode === 1 ? "#4CC38A" : (model.stateCode === 2 ? "#F05A5A" : "#8E98A6")
                        font.family: "DejaVu Sans"
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                    }
                }
                Rectangle {
                    x: 0
                    y: 33
                    width: 600
                    height: 1
                    color: "#1E232A"
                }
            }
        }

        // Run benchmarks button: window x 372..552, y 406..440
        // -> screen center (602, 531).
        PerfButton {
            x: 12
            y: 336
            width: 180
            height: 34
            label: "Run benchmarks"
            primary: true
            enabled: !win.busy
            onClicked: win.runBenchmarks()
        }
        Text {
            x: 206
            y: 334
            width: 390
            wrapMode: Text.WordWrap
            text: "Measures 8 local benchmarks in memory and /tmp. Thresholds are low sanity limits for QEMU."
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
