// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara AI 0.1.0 OS integration window. Content origin on the 1280x800
// desktop is screen (140, 108). Header: 0..58. Left "This computer" panel:
// x 16..344, y 70..502. Right "Assistant" panel: x 360..984, y 70..502
// (quick prompts y 308..340 at x 12/165/318/471, input y 352..384, Ask
// x 524..612). Footer: y 516..560.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1000
    height: 560
    visible: true
    title: "Xyldara AI"
    color: "#101317"

    property var osFacts: ({})
    property var assistantInfo: ({})
    property string statusMessage: "Loading..."
    property bool statusOk: true
    property bool busy: false
    readonly property string providerLine: assistantInfo.model_installed === true
        ? ("Local model · " + assistantInfo.model)
        : "Offline · no local model"
    readonly property int toolCount: assistantInfo.tools ? assistantInfo.tools.length : 5

    function fact(value) {
        return (value === undefined || value === null || value === "") ? "—" : String(value)
    }
    function memoryText() {
        if (!osFacts.memory_total_mib) return "unavailable"
        return (osFacts.memory_available_mib || 0) + " MiB free of " + osFacts.memory_total_mib + " MiB"
    }
    function storageText() {
        if (osFacts.disk_total_gib === undefined || osFacts.disk_total_gib === null) return "unavailable"
        return (osFacts.disk_free_gib || 0) + " GiB free of " + osFacts.disk_total_gib + " GiB on " + (osFacts.disk_mount || "/")
    }
    function hardwareText() {
        var hw = osFacts.hardware_report
        if (!hw || hw.present !== true) return "not found"
        var gpus = hw.gpus ? hw.gpus.length : 0
        var nets = hw.network_interfaces ? hw.network_interfaces.length : 0
        var audio = hw.audio_cards ? hw.audio_cards.length : 0
        return "present · " + gpus + " GPU(s), " + nets + " net, " + audio + " audio"
    }
    function applyStatus(r) {
        if (r.ok === true && r.os) {
            osFacts = r.os || ({})
            assistantInfo = r.assistant || ({})
            statusOk = true
            statusMessage = r.message || "Ready."
        } else {
            statusOk = false
            statusMessage = r.message || "Xyldara AI backend is not ready."
        }
    }
    function ask(text) {
        var prompt = String(text || "").trim()
        if (prompt.length === 0 || busy) return
        busy = true
        chatModel.append({ msgRole: "You", msgBody: prompt, msgAccent: "user" })
        chatView.positionViewAtEnd()
        var r = JSON.parse(ai.ask(prompt))
        busy = false
        if (r.ok === true && r.reply) {
            var route = r.reply.route || "offline"
            chatModel.append({
                msgRole: route === "model" ? "Xyldara AI · model" : "Xyldara AI · offline",
                msgBody: r.reply.text || "",
                msgAccent: "ai"
            })
            statusOk = true
            statusMessage = r.message || "Offline answer."
        } else {
            chatModel.append({ msgRole: "Xyldara AI", msgBody: r.message || "No answer.", msgAccent: "ai" })
            statusOk = false
            statusMessage = r.message || "Answer failed."
        }
        promptInput.text = ""
        chatView.positionViewAtEnd()
    }
    function askInput() { ask(promptInput.text) }

    ListModel { id: chatModel }

    Component.onCompleted: {
        chatModel.append({
            msgRole: "Xyldara AI · offline",
            msgBody: "Hello. I am Xyldara AI, running locally in XYLDARA OS. I can read OS facts, the time, arithmetic, and text counts offline. No cloud is used.",
            msgAccent: "ai"
        })
        applyStatus(JSON.parse(ai.refresh()))
        chatView.positionViewAtEnd()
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
            text: "Xyldara AI"
            color: "#F2F4F7"
            font.family: "DejaVu Sans"
            font.pixelSize: 18
            font.weight: Font.DemiBold
        }
        Rectangle {
            x: 190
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
                text: "0.1.0 OS Integration Preview"
                color: "#AEB6C2"
                font.family: "DejaVu Sans"
                font.pixelSize: 11
            }
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            text: "Local only · no cloud"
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

    // Left panel: read-only OS facts (x 16..344, y 70..502)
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
            text: "THIS COMPUTER"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Repeater {
            model: [
                { key: "SYSTEM", value: fact(osFacts.pretty) },
                { key: "KERNEL", value: fact(osFacts.kernel) + " · " + fact(osFacts.architecture) },
                { key: "COMPUTER", value: fact(osFacts.hostname) + " · " + fact(osFacts.user) + " · " + fact(osFacts.session) },
                { key: "CPU", value: fact(osFacts.cpu_model) + " ×" + (osFacts.cpu_count || 0) },
                { key: "MEMORY", value: memoryText() },
                { key: "STORAGE", value: storageText() },
                { key: "ASSISTANT", value: fact(assistantInfo.product) + " " + fact(assistantInfo.version) + " · " + providerLine },
                { key: "HARDWARE REPORT", value: hardwareText() }
            ]
            delegate: Item {
                x: 16
                y: 44 + index * 46
                width: 296
                height: 42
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

    // Right panel: assistant conversation (x 360..984, y 70..502)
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
            text: "ASSISTANT"
            color: "#8E98A6"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
        Rectangle {
            anchors.right: parent.right
            anchors.rightMargin: 16
            y: 8
            width: providerText.implicitWidth + 20
            height: 24
            radius: 12
            color: "#232830"
            border.width: 1
            border.color: assistantInfo.model_installed === true ? "#4CC38A" : "#343B46"
            Text {
                id: providerText
                anchors.centerIn: parent
                text: win.providerLine
                color: assistantInfo.model_installed === true ? "#4CC38A" : "#AEB6C2"
                font.family: "DejaVu Sans"
                font.pixelSize: 10
            }
        }

        ListView {
            id: chatView
            x: 12
            y: 40
            width: 600
            height: 262
            clip: true
            spacing: 8
            model: chatModel
            boundsBehavior: Flickable.StopAtBounds
            delegate: Rectangle {
                width: 600
                height: bubble.height
                color: "transparent"
                Rectangle {
                    id: bubble
                    width: msgAccent === "user" ? 380 : 556
                    height: bodyText.implicitHeight + 40
                    x: msgAccent === "user" ? 600 - width : 0
                    radius: 8
                    color: msgAccent === "user" ? "#232830" : "#1B1F25"
                    border.width: 1
                    border.color: msgAccent === "user" ? "#343B46" : "#2A3038"
                    Rectangle {
                        x: 0
                        y: 10
                        width: 3
                        height: parent.height - 20
                        radius: 1
                        color: msgAccent === "user" ? "#AEB6C2" : "#D62B2B"
                    }
                    Text {
                        x: 14
                        y: 8
                        text: msgRole
                        color: "#8E98A6"
                        font.family: "DejaVu Sans"
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                    }
                    Text {
                        id: bodyText
                        x: 14
                        y: 24
                        width: bubble.width - 28
                        text: msgBody
                        wrapMode: Text.Wrap
                        color: "#F2F4F7"
                        font.family: "DejaVu Sans"
                        font.pixelSize: 12
                    }
                }
            }
        }

        // Quick prompts: centers at window (442.5, 394), (595.5, 394),
        // (748.5, 394), (901.5, 394) -> screen (583, 502), (736, 502),
        // (889, 502), (1042, 502).
        AiButton {
            x: 12
            y: 308
            width: 141
            height: 32
            label: "System info"
            onClicked: win.ask("System info")
        }
        AiButton {
            x: 165
            y: 308
            width: 141
            height: 32
            label: "What time is it?"
            onClicked: win.ask("What time is it?")
        }
        AiButton {
            x: 318
            y: 308
            width: 141
            height: 32
            label: "17 * 23"
            onClicked: win.ask("What is 17 * 23?")
        }
        AiButton {
            x: 471
            y: 308
            width: 141
            height: 32
            label: "What can you do?"
            onClicked: win.ask("What can you do?")
        }

        // Input field (window 372..872, 422..454 -> screen 512..1012, 530..562)
        Rectangle {
            id: inputBox
            x: 12
            y: 352
            width: 500
            height: 32
            radius: 8
            color: "#101317"
            border.width: 1
            border.color: promptInput.activeFocus ? "#D62B2B" : "#343B46"

            TextInput {
                id: promptInput
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                verticalAlignment: TextInput.AlignVCenter
                color: "#F2F4F7"
                selectionColor: "#D62B2B"
                selectedTextColor: "#FFFFFF"
                font.family: "DejaVu Sans"
                font.pixelSize: 12
                clip: true
                selectByMouse: true
                onAccepted: win.askInput()
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.IBeamCursor
                onClicked: promptInput.forceActiveFocus()
            }
        }
        // Ask button: center window (928, 438) -> screen (1068, 546).
        AiButton {
            x: 524
            y: 352
            width: 88
            height: 32
            label: "Ask"
            primary: true
            onClicked: win.askInput()
        }
        Text {
            x: 12
            y: 394
            text: "Offline answers use read-only local tools. Free-form questions need a local model."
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
            text: "Local only · " + win.toolCount + " read-only tools"
            color: "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 10
        }
    }
}
