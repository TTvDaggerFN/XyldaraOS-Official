// SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
// YeeYee Files 0.7.0: folder browser and file previewer for the live desktop.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1000
    height: 560
    minimumWidth: 820
    minimumHeight: 460
    visible: true
    title: "YeeYee Files"
    color: "#101317"

    property color cMetal: "#AEB6C2"
    property color cMetalDim: "#6E7783"
    property color cRed: "#D62B2B"
    property color cWhite: "#F2F4F7"

    property string currentPath: files.homePath()
    property var entries: []
    property string errorText: ""
    property string selectedPath: ""
    property var previewData: ({})
    property var placesList: []

    function navigate(path) {
        var data = {};
        try {
            data = JSON.parse(files.list(path));
        } catch (e) {
            data = { error: "Invalid folder listing" };
        }
        if (data.error) {
            errorText = data.error + "  ·  " + path;
            return;
        }
        errorText = "";
        currentPath = data.path;
        entries = data.entries || [];
        selectedPath = "";
        previewData = ({});
    }

    function goUp() {
        if (currentPath === "/")
            return;
        var data = {};
        try {
            data = JSON.parse(files.list(currentPath));
        } catch (e) {
            data = {};
        }
        if (data.parent)
            navigate(data.parent);
    }

    function selectFile(entry) {
        selectedPath = entry.path;
        try {
            previewData = JSON.parse(files.preview(entry.path));
        } catch (e) {
            previewData = { type: "note", message: "Cannot read this file." };
        }
    }

    function openEntry(entry) {
        if (entry.isDir)
            navigate(entry.path);
        else
            selectFile(entry);
    }

    function sizeText(bytes) {
        if (bytes === undefined || bytes === null)
            return "";
        if (bytes < 1024)
            return bytes + " B";
        if (bytes < 1048576)
            return (bytes / 1024).toFixed(1) + " KiB";
        if (bytes < 1073741824)
            return (bytes / 1048576).toFixed(1) + " MiB";
        return (bytes / 1073741824).toFixed(2) + " GiB";
    }

    function kindGlyph(kind) {
        if (kind === "folder") return "DIR";
        if (kind === "image") return "IMG";
        if (kind === "text") return "TXT";
        return "FILE";
    }

    function kindColor(kind) {
        if (kind === "folder") return "#D62B2B";
        if (kind === "image") return "#4CC38A";
        if (kind === "text") return "#5B8DEF";
        return "#6E7783";
    }

    Component.onCompleted: {
        try {
            placesList = JSON.parse(files.places());
        } catch (e) {
            placesList = [];
        }
        navigate(files.homePath());
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: "#11151A" }
            GradientStop { position: 1.0; color: "#0B0D10" }
        }
    }

    // Header with navigation and path.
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
                text: "YeeYee Files"
                color: win.cWhite
                font.family: "DejaVu Sans"
                font.pixelSize: 16
                font.weight: Font.DemiBold
                anchors.verticalCenter: parent.verticalCenter
            }
            Rectangle {
                width: 1
                height: 20
                color: "#343B46"
                anchors.verticalCenter: parent.verticalCenter
            }
            Repeater {
                model: [
                    { label: "↑ Up", action: "up" },
                    { label: "Home", action: "home" },
                    { label: "Root", action: "root" }
                ]
                Rectangle {
                    width: navLabel.implicitWidth + 22
                    height: 30
                    radius: 8
                    color: navMouse.containsMouse ? "#2E3540" : "#1C2129"
                    border.width: 1
                    border.color: "#343B46"
                    anchors.verticalCenter: parent.verticalCenter
                    Text {
                        id: navLabel
                        anchors.centerIn: parent
                        text: modelData.label
                        color: win.cWhite
                        font.family: "DejaVu Sans"
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                    }
                    MouseArea {
                        id: navMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            if (modelData.action === "up") win.goUp();
                            else if (modelData.action === "home") win.navigate(files.homePath());
                            else win.navigate("/");
                        }
                    }
                }
            }
        }

        Text {
            anchors.right: parent.right
            anchors.rightMargin: 20
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(420, parent.width * 0.36)
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideMiddle
            text: win.errorText.length ? win.errorText : win.currentPath
            color: win.errorText.length ? "#F05A5A" : win.cMetal
            font.family: "DejaVu Sans"
            font.pixelSize: 12
        }
    }

    // Places sidebar.
    Rectangle {
        id: sidebar
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        width: 180
        color: "#0D1014"

        Rectangle {
            anchors.right: parent.right
            width: 1
            height: parent.height
            color: "#262C35"
        }

        Column {
            anchors.top: parent.top
            anchors.topMargin: 14
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            spacing: 4

            Text {
                text: "PLACES"
                color: win.cMetalDim
                font.family: "DejaVu Sans"
                font.pixelSize: 10
                font.weight: Font.DemiBold
                font.letterSpacing: 1.4
                leftPadding: 8
                bottomPadding: 6
            }
            Repeater {
                model: win.placesList
                Rectangle {
                    width: parent.width
                    height: 36
                    radius: 8
                    color: win.currentPath === modelData.path ? "#232830" : (placeMouse.containsMouse ? "#1A1F26" : "transparent")
                    MouseArea {
                        id: placeMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.navigate(modelData.path)
                    }
                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 10
                        anchors.right: parent.right
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.name
                        elide: Text.ElideRight
                        color: win.currentPath === modelData.path ? win.cWhite : win.cMetal
                        font.family: "DejaVu Sans"
                        font.pixelSize: 12
                        font.weight: win.currentPath === modelData.path ? Font.DemiBold : Font.Normal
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
            text: "Live session  ·  read-only"
            color: win.cMetalDim
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }
    }

    // File list.
    Rectangle {
        id: listPane
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.left: sidebar.right
        anchors.right: previewPane.left
        color: "transparent"

        Item {
            id: listRoot
            anchors.fill: parent
            focus: true
            Keys.onPressed: function (event) {
                if (event.key === Qt.Key_Backspace) {
                    win.goUp();
                    event.accepted = true;
                }
            }

            Rectangle {
                id: listHeader
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                height: 30
                color: "#11151A"
                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: 18
                    anchors.verticalCenter: parent.verticalCenter
                    text: "NAME"
                    color: win.cMetalDim
                    font.family: "DejaVu Sans"
                    font.pixelSize: 10
                    font.weight: Font.DemiBold
                    font.letterSpacing: 1.2
                }
                Text {
                    anchors.right: parent.right
                    anchors.rightMargin: 18
                    anchors.verticalCenter: parent.verticalCenter
                    text: win.entries.length + " items"
                    color: win.cMetalDim
                    font.family: "DejaVu Sans"
                    font.pixelSize: 11
                }
            }

            ListView {
                id: fileList
                anchors.top: listHeader.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: win.entries
                spacing: 2

                delegate: Rectangle {
                    width: fileList.width
                    height: 38
                    color: win.selectedPath === modelData.path ? "#232830" : (entryMouse.containsMouse ? "#1A1F26" : "transparent")

                    MouseArea {
                        id: entryMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            listRoot.forceActiveFocus();
                            win.selectedPath = modelData.path;
                            if (modelData.isDir) win.navigate(modelData.path);
                            else win.selectFile(modelData);
                        }
                    }

                    Rectangle {
                        anchors.left: parent.left
                        anchors.leftMargin: 16
                        anchors.verticalCenter: parent.verticalCenter
                        width: 34
                        height: 20
                        radius: 5
                        color: "#1B2027"
                        border.width: 1
                        border.color: win.kindColor(modelData.kind)
                        Text {
                            anchors.centerIn: parent
                            text: win.kindGlyph(modelData.kind)
                            color: win.kindColor(modelData.kind)
                            font.family: "DejaVu Sans"
                            font.pixelSize: 8
                            font.weight: Font.Bold
                        }
                    }
                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 62
                        anchors.right: sizeText.left
                        anchors.rightMargin: 12
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.name
                        elide: Text.ElideRight
                        color: win.cWhite
                        font.family: "DejaVu Sans"
                        font.pixelSize: 12
                        font.weight: modelData.isDir ? Font.DemiBold : Font.Normal
                    }
                    Text {
                        id: sizeText
                        anchors.right: modifiedText.left
                        anchors.rightMargin: 16
                        anchors.verticalCenter: parent.verticalCenter
                        width: 70
                        horizontalAlignment: Text.AlignRight
                        text: modelData.isDir ? "" : win.sizeText(modelData.size)
                        color: win.cMetalDim
                        font.family: "DejaVu Sans"
                        font.pixelSize: 11
                    }
                    Text {
                        id: modifiedText
                        anchors.right: parent.right
                        anchors.rightMargin: 16
                        anchors.verticalCenter: parent.verticalCenter
                        width: 108
                        horizontalAlignment: Text.AlignRight
                        text: modelData.modified
                        color: win.cMetalDim
                        font.family: "DejaVu Sans"
                        font.pixelSize: 11
                    }
                }
            }

            Text {
                anchors.centerIn: parent
                visible: win.entries.length === 0 && !win.errorText.length
                text: "This folder is empty."
                color: win.cMetalDim
                font.family: "DejaVu Sans"
                font.pixelSize: 13
            }
        }
    }

    // Preview pane.
    Rectangle {
        id: previewPane
        anchors.top: header.bottom
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        width: 320
        color: "#0D1014"

        Rectangle {
            anchors.left: parent.left
            width: 1
            height: parent.height
            color: "#262C35"
        }

        Text {
            id: previewTitle
            anchors.top: parent.top
            anchors.topMargin: 14
            anchors.left: parent.left
            anchors.leftMargin: 16
            anchors.right: parent.right
            anchors.rightMargin: 16
            elide: Text.ElideMiddle
            text: {
                if (win.previewData && win.previewData.name)
                    return win.previewData.name;
                if (win.previewData && win.previewData.error)
                    return "Preview";
                return "Preview";
            }
            color: win.cWhite
            font.family: "DejaVu Sans"
            font.pixelSize: 13
            font.weight: Font.DemiBold
        }
        Text {
            id: previewHint
            anchors.top: previewTitle.bottom
            anchors.topMargin: 3
            anchors.left: parent.left
            anchors.leftMargin: 16
            anchors.right: parent.right
            anchors.rightMargin: 16
            visible: win.previewData.type === "text" && win.previewData.truncated
            text: "Preview cut at 512 KiB"
            color: win.cMetalDim
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }

        // Text preview.
        Flickable {
            id: textFlick
            visible: win.previewData.type === "text"
            anchors.top: previewHint.visible ? previewHint.bottom : previewTitle.bottom
            anchors.topMargin: 10
            anchors.left: parent.left
            anchors.leftMargin: 14
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 12
            clip: true
            contentWidth: width
            contentHeight: previewEdit.height + 8
            boundsBehavior: Flickable.StopAtBounds

            TextEdit {
                id: previewEdit
                width: textFlick.width - 6
                height: contentHeight
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.WrapAnywhere
                text: win.previewData.content || ""
                color: win.cMetal
                selectionColor: "#D62B2B"
                font.family: "DejaVu Sans Mono"
                font.pixelSize: 11
            }
        }

        // Image preview.
        Image {
            visible: win.previewData.type === "image"
            anchors.top: previewTitle.bottom
            anchors.topMargin: 12
            anchors.left: parent.left
            anchors.leftMargin: 14
            anchors.right: parent.right
            anchors.rightMargin: 14
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 16
            fillMode: Image.PreserveAspectFit
            asynchronous: true
            source: visible ? (win.previewData.url || "") : ""
        }

        Text {
            anchors.centerIn: parent
            anchors.verticalCenterOffset: 40
            width: parent.width - 48
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            visible: win.previewData.type === "binary" || win.previewData.type === "note" || win.previewData.type === "error"
            text: win.previewData.message || win.previewData.error || ""
            color: win.cMetalDim
            font.family: "DejaVu Sans"
            font.pixelSize: 12
        }

        Text {
            anchors.centerIn: parent
            anchors.verticalCenterOffset: 40
            width: parent.width - 48
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            visible: !win.previewData.type
            text: "Select a file to preview text or images."
            color: win.cMetalDim
            font.family: "DejaVu Sans"
            font.pixelSize: 12
        }
    }
}
