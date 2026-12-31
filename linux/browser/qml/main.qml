// SPDX-License-Identifier: LicenseRef-XyldaraOS-Proprietary
// Xyldara Browser 0.1.0 window: a private Qt WebEngine (Chromium) browser.
// Header: 58 px. Toolbar: y 58..106 (Back, Forward, Reload, Home, address
// field, Go). WebEngineView: y 106..516. Status footer: y 516..560.
// Content origin on the 1280x800 desktop is screen (140, 108).
import QtQuick
import QtQuick.Window
import QtWebEngine

Window {
    id: win
    width: 1000
    height: 560
    visible: true
    title: "Xyldara Browser"
    color: "#101317"

    property string statusMessage: "Opening private session..."
    property bool statusOk: true
    property string currentTitle: "Xyldara Start"
    readonly property url startUrl: typeof initialUrl !== "undefined" ? initialUrl : "xyldara://start"

    function navigate(text) {
        var r = JSON.parse(browser.resolveUrl(text))
        if (r.ok === true && r.url && r.url.length > 0) {
            if (web.url.toString() === r.url) {
                web.reload()
            } else {
                web.url = r.url
            }
            statusMessage = "Loading " + r.url + " ..."
            statusOk = true
        } else {
            statusMessage = r.message || "Enter a web address."
            statusOk = false
        }
    }

    function goHome() {
        navigate("xyldara://start")
    }

    function reloadPage() {
        if (web.url.toString().length === 0) {
            navigate("xyldara://start")
        } else {
            web.reload()
        }
    }

    function clearData() {
        var r = JSON.parse(browser.clearData())
        statusOk = r.ok === true
        statusMessage = r.message || ""
    }

    Component.onCompleted: {
        addressInput.text = win.startUrl.toString()
        browser.reportReady(win.startUrl.toString())
    }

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
            text: "Xyldara Browser"
            color: "#F2F4F7"
            font.family: "DejaVu Sans"
            font.pixelSize: 18
            font.weight: Font.DemiBold
        }
        Rectangle {
            x: 240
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
            anchors.right: clearButton.left
            anchors.rightMargin: 14
            anchors.verticalCenter: parent.verticalCenter
            text: "Blocked: " + browser.blockedCount
            color: "#AEB6C2"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }
        // Clear button: center content (824, 29) -> screen (964, 137).
        BrowserButton {
            id: clearButton
            x: 780
            y: 13
            width: 88
            height: 32
            label: "Clear"
            onClicked: win.clearData()
        }
        // Privacy button: center content (928, 29) -> screen (1068, 137).
        BrowserButton {
            id: privacyButton
            x: 876
            y: 13
            width: 104
            height: 32
            label: "Privacy"
            onClicked: win.navigate("xyldara://privacy")
        }
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: "#232830"
        }
    }

    // Toolbar (y 58..106). Button centers at content y=82 -> screen y=190:
    // Back (52,82), Forward (122,82), Reload (199,82), Home (269,82),
    // address field (308..900, 66..98), Go (942,82).
    Rectangle {
        id: toolbar
        x: 0
        y: 58
        width: parent.width
        height: 48
        color: "#13171C"

        BrowserButton {
            x: 24
            y: 8
            width: 56
            height: 32
            label: "Back"
            enabled: web.canGoBack
            onClicked: web.goBack()
        }
        BrowserButton {
            x: 86
            y: 8
            width: 72
            height: 32
            label: "Forward"
            enabled: web.canGoForward
            onClicked: web.goForward()
        }
        BrowserButton {
            x: 164
            y: 8
            width: 70
            height: 32
            label: "Reload"
            onClicked: win.reloadPage()
        }
        BrowserButton {
            x: 240
            y: 8
            width: 58
            height: 32
            label: "Home"
            onClicked: win.goHome()
        }

        Rectangle {
            id: addressBox
            x: 308
            y: 8
            width: 592
            height: 32
            radius: 8
            color: "#101317"
            border.width: 1
            border.color: addressInput.activeFocus ? "#D62B2B" : "#343B46"

            TextInput {
                id: addressInput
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
                onActiveFocusChanged: if (activeFocus) selectAll()
                onAccepted: win.navigate(text)
            }
            // A click selects the whole address so typing replaces it.
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.IBeamCursor
                onClicked: {
                    addressInput.forceActiveFocus()
                    addressInput.selectAll()
                }
            }
        }

        BrowserButton {
            x: 908
            y: 8
            width: 68
            height: 32
            label: "Go"
            primary: true
            onClicked: win.navigate(addressInput.text)
        }
        Rectangle {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 1
            color: "#232830"
        }
    }

    // Page view (y 106..516)
    WebEngineView {
        id: web
        x: 0
        y: 106
        width: win.width
        height: 410
        profile: browser.profile
        url: win.startUrl
        backgroundColor: "#101317"
        onTitleChanged: win.currentTitle = web.title
        onUrlChanged: addressInput.text = web.url.toString()
        onLoadingChanged: function(loadInfo) {
            if (loadInfo.status === WebEngineView.LoadStartedStatus) {
                win.statusMessage = "Loading " + loadInfo.url.toString() + " ..."
                win.statusOk = true
            } else if (loadInfo.status === WebEngineView.LoadSucceededStatus) {
                var title = web.title.length > 0 ? web.title : loadInfo.url.toString()
                win.currentTitle = title
                win.statusMessage = "Loaded \"" + title + "\" - private session"
                win.statusOk = true
                browser.reportLoad(loadInfo.url.toString(), web.title, true)
            } else if (loadInfo.status === WebEngineView.LoadFailedStatus) {
                var reason = loadInfo.errorString && loadInfo.errorString.length > 0
                             ? " (" + loadInfo.errorString + ")" : ""
                win.statusMessage = "Could not load " + loadInfo.url.toString() + reason
                win.statusOk = false
                browser.reportLoad(loadInfo.url.toString(), "", false)
            }
        }
        onNavigationRequested: function(request) {
            var u = request.url.toString()
            var ok = u.indexOf("xyldara://") === 0 || u.indexOf("http://") === 0
                     || u.indexOf("https://") === 0 || u.indexOf("about:") === 0
                     || u.indexOf("data:") === 0 || u.indexOf("file://") === 0
            if (!ok) {
                request.action = WebEngineView.IgnoreRequest
                win.statusMessage = "Blocked navigation to " + u
                win.statusOk = false
            }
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
            width: 780
            anchors.verticalCenter: parent.verticalCenter
            text: win.statusMessage
            color: win.statusOk ? "#4CC38A" : "#F05A5A"
            font.family: "DejaVu Sans"
            font.pixelSize: 12
            elide: Text.ElideRight
        }
        Text {
            anchors.right: parent.right
            anchors.rightMargin: 24
            anchors.verticalCenter: parent.verticalCenter
            text: "Private · XYLDARA OS 0.7.0"
            color: "#6E7783"
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }
    }
}
