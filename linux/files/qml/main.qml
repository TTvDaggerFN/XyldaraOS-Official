// SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary
// YeeYee Files 0.7.0: folder browser and file previewer for the live desktop.
// Copy, Move, Rename, Delete, Trash, and Undo work on the selected file or
// folder through the toolbar buttons, F2, the Delete key, and Ctrl+Z.
// Ctrl+click adds items to the selection, Ctrl+A selects all, dragging on the
// empty list area draws a rubber band that selects the rows it touches, and
// dragging a row onto a folder row moves it there. An existing target name
// opens a Replace confirmation (from the dialogs or from a drag); replaced
// items go to the Trash first so Undo can restore them. Delete keeps the item
// in a session undo area until Undo or until the app exits. The New folder
// button creates a folder (Undo removes it while empty), and the search box
// in the header finds entries below the current folder.
import QtQuick
import QtQuick.Window

Window {
    id: win
    width: 1000
    height: 560
    minimumWidth: 940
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
    property var selectedPaths: []
    property var previewData: ({})
    property var placesList: []
    property string statusText: ""
    property bool statusOk: true
    property string dialogKind: ""
    property string dialogError: ""
    property var pendingPaths: []
    property string pendingReplaceKind: ""
    property string pendingReplaceText: ""
    property bool searchActive: false
    property bool undoAvailable: false
    property bool dragActive: false
    property bool dragJustFinished: false
    property var dragPaths: []
    property string dragTargetPath: ""
    property string dragLabel: ""
    property real dragX: 0
    property real dragY: 0
    property bool rubberActive: false
    property real rubberX0: 0
    property real rubberY0: 0
    property real rubberX1: 0
    property real rubberY1: 0
    readonly property real rubberLeft: Math.min(rubberX0, rubberX1)
    readonly property real rubberTop: Math.min(rubberY0, rubberY1)
    readonly property real rubberWidth: Math.abs(rubberX1 - rubberX0)
    readonly property real rubberHeight: Math.abs(rubberY1 - rubberY0)
    readonly property bool hasSelection: selectedPaths.length > 0
    readonly property int selectionCount: selectedPaths.length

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
        searchActive = false;
        if (searchInput.text.length > 0)
            searchInput.text = "";
        currentPath = data.path;
        entries = data.entries || [];
        selectedPath = "";
        selectedPaths = [];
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
        if (data.parent) {
            statusText = "";
            navigate(data.parent);
            listRoot.forceActiveFocus();
        }
    }

    function showPreview(entry) {
        if (entry.isDir) {
            previewData = {
                name: entry.name,
                type: "note",
                message: "Folder — double-click or press Enter to open it."
            };
        } else {
            try {
                previewData = JSON.parse(files.preview(entry.path));
            } catch (e) {
                previewData = { type: "note", message: "Cannot read this file." };
            }
        }
    }

    // A single click (or arrow key) selects one file or folder; a folder opens
    // with a double-click or Enter. Ctrl+click adds or removes an entry, and
    // Ctrl+A selects every entry of the folder.
    function selectEntry(entry) {
        selectedPath = entry.path;
        selectedPaths = [entry.path];
        showPreview(entry);
    }

    function toggleEntry(entry) {
        var list = selectedPaths.slice();
        var idx = list.indexOf(entry.path);
        if (idx >= 0)
            list.splice(idx, 1);
        else
            list.push(entry.path);
        selectedPaths = list;
        selectedPath = entry.path;
        showPreview(entry);
    }

    function selectAll() {
        var list = [];
        for (var i = 0; i < entries.length; ++i)
            list.push(entries[i].path);
        selectedPaths = list;
        if (entries.length > 0) {
            selectedPath = entries[0].path;
            showPreview(entries[0]);
        }
    }

    function openEntry(entry) {
        if (searchActive) {
            // A search result: a folder opens; a file reveals its containing
            // folder with the file selected.
            var folder = entry.isDir ? entry.path : (entry.folder || parentOf(entry.path));
            var select = entry.isDir ? "" : entry.path;
            statusText = "";
            searchActive = false;
            if (searchInput.text.length > 0)
                searchInput.text = "";
            navigate(folder);
            if (select.length > 0)
                reload(select);
            listRoot.forceActiveFocus();
            return;
        }
        if (entry.isDir) {
            statusText = "";
            navigate(entry.path);
            listRoot.forceActiveFocus();
        } else {
            selectEntry(entry);
        }
    }

    // Search below the current folder and show the matches in the list.
    function runSearch() {
        var query = searchInput.text.trim();
        if (query.length === 0) {
            statusOk = false;
            statusText = "Type a search text.";
            return;
        }
        var data = {};
        try {
            data = JSON.parse(files.search(currentPath, query));
        } catch (e) {
            data = { error: "Search failed." };
        }
        if (data.error) {
            statusOk = false;
            statusText = data.error;
            return;
        }
        searchActive = true;
        entries = data.entries || [];
        selectedPath = "";
        selectedPaths = [];
        previewData = ({});
        statusOk = true;
        var count = entries.length;
        var phrase = count === 0 ? "No items match \"" + query + "\" in "
                   : count === 1 ? "Found 1 item matching \"" + query + "\" in "
                   : "Found " + count + " items matching \"" + query + "\" in ";
        statusText = phrase + currentPath;
        if (data.truncated)
            statusText += " (more results not shown)";
        fileList.positionViewAtBeginning();
        listRoot.forceActiveFocus();
    }

    // Leave search results and show the current folder again.
    function clearSearch() {
        if (!searchActive && searchInput.text.length === 0)
            return;
        searchActive = false;
        searchInput.text = "";
        statusText = "";
        navigate(currentPath);
        listRoot.forceActiveFocus();
    }

    function selectedEntry() {
        for (var i = 0; i < entries.length; ++i) {
            if (entries[i].path === selectedPath)
                return entries[i];
        }
        return null;
    }

    // Reload the current folder after an operation and select selectPath when
    // it is an entry of this folder.
    function reload(selectPath) {
        navigate(currentPath);
        if (selectPath) {
            for (var i = 0; i < entries.length; ++i) {
                if (entries[i].path === selectPath) {
                    selectEntry(entries[i]);
                    break;
                }
            }
        }
    }

    function moveSelection(delta) {
        if (entries.length === 0)
            return;
        var idx = -1;
        for (var i = 0; i < entries.length; ++i) {
            if (entries[i].path === selectedPath) {
                idx = i;
                break;
            }
        }
        var next = idx < 0 ? (delta > 0 ? 0 : entries.length - 1)
                           : Math.max(0, Math.min(entries.length - 1, idx + delta));
        selectEntry(entries[next]);
        fileList.positionViewAtIndex(next, ListView.Contain);
    }

    function parentOf(path) {
        var slash = path.lastIndexOf("/");
        return slash <= 0 ? "/" : path.substring(0, slash);
    }

    function openDialog(kind) {
        if (kind === "newfolder") {
            dialogError = "";
            pendingReplaceKind = "";
            pendingReplaceText = "";
            pendingPaths = [];
            dialogKind = "newfolder";
            dialogInput.text = "";
            dialogScope.forceActiveFocus();
            dialogInput.forceActiveFocus();
            return;
        }
        var entry = selectedEntry();
        if (!entry || selectedPaths.length === 0)
            return;
        if (kind === "rename" && selectedPaths.length !== 1)
            return;
        dialogError = "";
        pendingReplaceKind = "";
        pendingReplaceText = "";
        pendingPaths = selectedPaths.slice();
        dialogKind = kind;
        if (kind === "copy" || kind === "move") {
            // Default destination: the folder one level up.
            dialogInput.text = parentOf(currentPath);
            dialogInput.selectAll();
            dialogScope.forceActiveFocus();
            dialogInput.forceActiveFocus();
        } else if (kind === "rename") {
            dialogInput.text = entry.name;
            dialogInput.selectAll();
            dialogScope.forceActiveFocus();
            dialogInput.forceActiveFocus();
        } else {
            dialogScope.forceActiveFocus();
        }
    }

    function closeDialog() {
        dialogKind = "";
        dialogError = "";
        pendingPaths = [];
        pendingReplaceKind = "";
        pendingReplaceText = "";
        listRoot.forceActiveFocus();
    }

    function updateUndo() {
        undoAvailable = files.canUndo();
    }

    function runAction(action) {
        if (action === "trash")
            trashSelection();
        else if (action === "undo")
            undoLast();
        else
            openDialog(action);
    }

    // Move every selected entry to the Trash (recoverable with Undo).
    function trashSelection() {
        var paths = selectedPaths.slice();
        if (paths.length === 0)
            return;
        var data = {};
        try {
            data = JSON.parse(files.trashPaths(JSON.stringify(paths)));
        } catch (e) {
            data = { error: "The operation failed." };
        }
        if (data.error) {
            statusOk = false;
            statusText = data.error;
            listRoot.forceActiveFocus();
            return;
        }
        statusOk = true;
        var count = data.count ? data.count : 1;
        statusText = count > 1 ? "Moved " + count + " items to Trash"
                               : "Moved " + data.name + " to Trash";
        updateUndo();
        reload("");
        listRoot.forceActiveFocus();
    }

    // Reverse the last operation recorded by the backend.
    function undoLast() {
        if (dialogKind !== "")
            return;
        var data = {};
        try {
            data = JSON.parse(files.undoLast());
        } catch (e) {
            data = { error: "Undo failed." };
        }
        if (data.error) {
            statusOk = false;
            statusText = data.error;
            updateUndo();
            listRoot.forceActiveFocus();
            return;
        }
        statusOk = true;
        statusText = "Undid " + data.label + ".";
        updateUndo();
        reload(data.target || "");
        listRoot.forceActiveFocus();
    }

    // Rubber-band selection: press on the empty list area and drag to select
    // every row the band touches (Ctrl adds to the current selection). A
    // plain click on the empty area clears the selection.
    function beginRubber(x, y) {
        rubberX0 = x;
        rubberY0 = y;
        rubberX1 = x;
        rubberY1 = y;
        rubberActive = true;
    }

    function updateRubber(x, y) {
        rubberX1 = Math.max(0, Math.min(fileList.width, x));
        rubberY1 = Math.max(0, Math.min(fileList.height, y));
    }

    function finishRubber(additive) {
        var x0 = rubberLeft;
        var x1 = rubberLeft + rubberWidth;
        var y0 = rubberTop;
        var y1 = rubberTop + rubberHeight;
        rubberActive = false;
        statusText = "";
        if (rubberWidth < 4 && rubberHeight < 4) {
            if (!additive) {
                selectedPaths = [];
                selectedPath = "";
                previewData = ({});
            }
            return;
        }
        var list = additive ? selectedPaths.slice() : [];
        var first = null;
        for (var i = 0; i < entries.length; ++i) {
            var top = i * 40 - fileList.contentY;
            var bottom = top + 38;
            if (bottom > y0 && top < y1 && x1 > 0 && x0 < fileList.width) {
                if (list.indexOf(entries[i].path) < 0)
                    list.push(entries[i].path);
                if (first === null)
                    first = entries[i];
            }
        }
        selectedPaths = list;
        if (first !== null) {
            selectedPath = first.path;
            showPreview(first);
        } else if (!additive) {
            selectedPath = "";
            previewData = ({});
        }
    }

    // Drag and drop: dragging rows shows a ghost label and highlights a
    // folder row under the pointer; dropping on it moves the dragged entries
    // (all selected entries when the dragged row is selected) into that folder.
    // A name conflict opens the Replace prompt instead of a red status.
    function startDrag(entry) {
        var list = selectedPaths.indexOf(entry.path) >= 0 ? selectedPaths.slice() : [entry.path];
        dragPaths = list;
        dragLabel = list.length > 1 ? list.length + " items" : entry.name;
        dragTargetPath = "";
        dragActive = true;
    }

    function finishDrag() {
        var target = dragTargetPath;
        var paths = dragPaths.slice();
        dragActive = false;
        dragPaths = [];
        dragTargetPath = "";
        dragLabel = "";
        dragJustFinished = true;
        if (target.length === 0 || paths.length === 0)
            return;
        var data = {};
        try {
            data = JSON.parse(files.movePaths(JSON.stringify(paths), target, false));
        } catch (e) {
            data = { error: "The operation failed." };
        }
        if (data.exists) {
            // The target folder already has an item with this name: ask before
            // replacing it. The dialog input carries the destination folder.
            dialogError = "";
            pendingReplaceKind = "move";
            pendingReplaceText = data.error;
            pendingPaths = paths;
            dialogInput.text = target;
            dialogKind = "replace";
            dialogScope.forceActiveFocus();
            return;
        }
        if (data.error) {
            statusOk = false;
            statusText = data.error;
            listRoot.forceActiveFocus();
            return;
        }
        statusOk = true;
        var count = data.count ? data.count : 1;
        statusText = count > 1 ? "Moved " + count + " items to " + target
                               : "Moved " + data.name + " to " + target;
        updateUndo();
        reload(data.target || "");
        listRoot.forceActiveFocus();
    }

    function confirmDialog() {
        var replace = dialogKind === "replace";
        var kind = replace ? pendingReplaceKind : dialogKind;
        var paths = pendingPaths.length ? pendingPaths.slice()
                                        : (selectedPath ? [selectedPath] : []);
        if (kind !== "newfolder" && paths.length === 0) {
            closeDialog();
            return;
        }
        var entry = selectedEntry();
        var data = {};
        try {
            if (kind === "copy")
                data = JSON.parse(files.copyPaths(JSON.stringify(paths), dialogInput.text, replace));
            else if (kind === "move")
                data = JSON.parse(files.movePaths(JSON.stringify(paths), dialogInput.text, replace));
            else if (kind === "rename")
                data = JSON.parse(files.renameEntry(entry ? entry.path : paths[0], dialogInput.text));
            else if (kind === "delete")
                data = JSON.parse(files.removePaths(JSON.stringify(paths)));
            else if (kind === "newfolder")
                data = JSON.parse(files.makeFolder(currentPath, dialogInput.text));
            else
                return;
        } catch (e) {
            data = { error: "The operation failed." };
        }
        if (data.exists) {
            // Let the user confirm replacing the existing item.
            pendingReplaceKind = kind;
            pendingReplaceText = data.error;
            dialogKind = "replace";
            dialogError = "";
            dialogScope.forceActiveFocus();
            return;
        }
        if (data.error) {
            dialogError = data.error;
            return;
        }
        dialogKind = "";
        dialogError = "";
        pendingPaths = [];
        pendingReplaceKind = "";
        pendingReplaceText = "";
        statusOk = true;
        var count = data.count ? data.count : 1;
        var names = [];
        if (data.sources) {
            for (var i = 0; i < data.sources.length; ++i)
                names.push(data.sources[i].substring(data.sources[i].lastIndexOf("/") + 1));
        }
        var name = names.length ? names[0] : "";
        if (kind === "copy" || kind === "move") {
            var dir = parentOf(data.target);
            var past = data.replaced ? "Replaced" : (kind === "copy" ? "Copied" : "Moved");
            var where = data.replaced ? " in " : " to ";
            if (count > 1)
                statusText = past + " " + count + " items" + where + dir;
            else
                statusText = past + " " + name + where + dir;
        } else if (kind === "rename") {
            statusText = "Renamed " + (entry ? entry.name : name) + " to "
                         + data.target.substring(data.target.lastIndexOf("/") + 1);
        } else if (kind === "newfolder") {
            statusText = "Created folder " + (data.name || name);
        } else {
            statusText = count > 1 ? "Deleted " + count + " items" : "Deleted " + name;
        }
        updateUndo();
        reload(kind === "delete" ? "" : data.target);
        listRoot.forceActiveFocus();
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
        updateUndo();
        listRoot.forceActiveFocus();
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

        // Search box: Enter searches below the current folder; Esc clears the
        // search and shows the folder again.
        Rectangle {
            id: searchBox
            anchors.left: parent.left
            anchors.leftMargin: 380
            anchors.verticalCenter: parent.verticalCenter
            width: 200
            height: 30
            radius: 8
            color: "#1C2129"
            border.width: 1
            border.color: searchInput.activeFocus ? win.cRed : "#343B46"
            TextInput {
                id: searchInput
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
                onTextChanged: {
                    if (text.length === 0 && win.searchActive)
                        win.clearSearch();
                }
                onAccepted: win.runSearch()
                Keys.onPressed: function (event) {
                    if (event.key === Qt.Key_Escape) {
                        if (win.searchActive || text.length > 0)
                            win.clearSearch();
                        else
                            listRoot.forceActiveFocus();
                        event.accepted = true;
                    }
                }
            }
            Text {
                anchors.left: parent.left
                anchors.leftMargin: 10
                anchors.verticalCenter: parent.verticalCenter
                visible: searchInput.text.length === 0 && !searchInput.activeFocus
                text: "Search this folder…"
                color: win.cMetalDim
                font.family: "DejaVu Sans"
                font.pixelSize: 12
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

    // Action toolbar: Copy, Move, Rename, Delete (undoable), Trash, and Undo
    // for the selected entries.
    Rectangle {
        id: toolbar
        anchors.top: header.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        height: 44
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

            Repeater {
                // Fixed widths keep the toolbar button centers stable.
                // Centers: Copy 53, Move 131, Rename 216, Delete 299, Trash 374, Undo 450, New folder 536.
                model: [
                    { label: "Copy…", action: "copy", need: "any", w: 66 },
                    { label: "Move…", action: "move", need: "any", w: 70 },
                    { label: "Rename…", action: "rename", need: "one", w: 80 },
                    { label: "Delete", action: "delete", need: "any", w: 66 },
                    { label: "Trash", action: "trash", need: "any", w: 65 },
                    { label: "Undo", action: "undo", need: "undo", w: 66 },
                    { label: "New folder", action: "newfolder", need: "always", w: 86 }
                ]
                Rectangle {
                    readonly property bool actOn: modelData.need === "always" ? true
                                                     : modelData.need === "undo" ? win.undoAvailable
                                                     : modelData.need === "one" ? win.selectedPaths.length === 1
                                                     : win.hasSelection
                    width: modelData.w
                    height: 30
                    radius: 8
                    color: (actMouse.containsMouse && actOn) ? "#2E3540" : "#1C2129"
                    border.width: 1
                    border.color: "#343B46"
                    opacity: actOn ? 1.0 : 0.45
                    anchors.verticalCenter: parent.verticalCenter
                    Text {
                        id: actLabel
                        anchors.centerIn: parent
                        text: modelData.label
                        color: win.cWhite
                        font.family: "DejaVu Sans"
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                    }
                    MouseArea {
                        id: actMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        enabled: actOn
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.runAction(modelData.action)
                    }
                }
            }
        }

        Text {
            anchors.left: parent.left
            anchors.leftMargin: 590
            anchors.right: parent.right
            anchors.rightMargin: 20
            anchors.verticalCenter: parent.verticalCenter
            horizontalAlignment: Text.AlignRight
            elide: Text.ElideMiddle
            text: win.statusText
            color: win.statusOk ? "#4CC38A" : "#F05A5A"
            font.family: "DejaVu Sans"
            font.pixelSize: 12
        }
    }

    // Places sidebar.
    Rectangle {
        id: sidebar
        anchors.top: toolbar.bottom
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
            text: "Live session  ·  changes stay in RAM"
            color: win.cMetalDim
            font.family: "DejaVu Sans"
            font.pixelSize: 11
        }
    }

    // File list.
    Rectangle {
        id: listPane
        anchors.top: toolbar.bottom
        anchors.bottom: parent.bottom
        anchors.left: sidebar.right
        anchors.right: previewPane.left
        color: "transparent"

        Item {
            id: listRoot
            anchors.fill: parent
            focus: true
            Keys.onPressed: function (event) {
                if (win.dialogKind !== "")
                    return;
                if (event.key === Qt.Key_Backspace) {
                    win.goUp();
                    event.accepted = true;
                } else if (event.key === Qt.Key_Up) {
                    win.moveSelection(-1);
                    event.accepted = true;
                } else if (event.key === Qt.Key_Down) {
                    win.moveSelection(1);
                    event.accepted = true;
                } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                    var entry = win.selectedEntry();
                    if (entry)
                        win.openEntry(entry);
                    event.accepted = true;
                } else if (event.key === Qt.Key_F2) {
                    win.openDialog("rename");
                    event.accepted = true;
                } else if (event.key === Qt.Key_Delete) {
                    win.openDialog("delete");
                    event.accepted = true;
                } else if (event.key === Qt.Key_A && (event.modifiers & Qt.ControlModifier)) {
                    win.selectAll();
                    event.accepted = true;
                } else if (event.key === Qt.Key_Z && (event.modifiers & Qt.ControlModifier)) {
                    win.undoLast();
                    event.accepted = true;
                } else if (event.key === Qt.Key_Escape) {
                    if (win.searchActive) {
                        win.clearSearch();
                    } else {
                        win.selectedPaths = [];
                        win.selectedPath = "";
                        win.previewData = ({});
                    }
                    event.accepted = true;
                }
            }

            // Empty-area mouse handler for rubber-band selection. It sits
            // below the ListView (declared first) and the ListView is not
            // interactive, so presses on rows reach the row delegates and
            // presses on empty space reach this area.
            MouseArea {
                id: rubberArea
                anchors.top: listHeader.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                onPressed: function (mouse) {
                    if (win.dialogKind !== "" || win.dragActive)
                        return;
                    listRoot.forceActiveFocus();
                    win.beginRubber(mouse.x, mouse.y);
                }
                onPositionChanged: function (mouse) {
                    if (pressed && win.rubberActive)
                        win.updateRubber(mouse.x, mouse.y);
                }
                onReleased: function (mouse) {
                    if (!win.rubberActive)
                        return;
                    win.updateRubber(mouse.x, mouse.y);
                    win.finishRubber((mouse.modifiers & Qt.ControlModifier) !== 0);
                }
                onCanceled: win.rubberActive = false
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
                    text: win.searchActive ? "SEARCH RESULTS" : "NAME"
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
                    text: win.searchActive
                          ? (win.entries.length + (win.entries.length === 1 ? " match" : " matches") + "  ·  Esc clears")
                          : (win.entries.length + " items"
                             + (win.selectionCount > 0 ? "  ·  " + win.selectionCount + " selected" : ""))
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
                interactive: false
                boundsBehavior: Flickable.StopAtBounds
                model: win.entries
                spacing: 2

                delegate: Rectangle {
                    width: fileList.width
                    height: 38
                    color: (win.dragActive && win.dragTargetPath === modelData.path) ? "#2E3B4E"
                           : (win.selectedPaths.indexOf(modelData.path) >= 0 ? "#232830"
                              : (entryMouse.containsMouse ? "#1A1F26" : "transparent"))

                    MouseArea {
                        id: entryMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        property real pressX: 0
                        property real pressY: 0
                        property bool dragging: false
                        onPressed: function (mouse) {
                            pressX = mouse.x;
                            pressY = mouse.y;
                            dragging = false;
                            win.dragJustFinished = false;
                        }
                        onPositionChanged: function (mouse) {
                            if (!pressed)
                                return;
                            if (!dragging && Math.abs(mouse.x - pressX) + Math.abs(mouse.y - pressY) > 10) {
                                dragging = true;
                                win.startDrag(modelData);
                            }
                            if (dragging) {
                                var w = entryMouse.mapToItem(win.contentItem, mouse.x, mouse.y);
                                win.dragX = w.x;
                                win.dragY = w.y;
                                var c = entryMouse.mapToItem(fileList.contentItem, mouse.x, mouse.y);
                                var idx = fileList.indexAt(c.x, c.y);
                                if (idx >= 0 && idx < win.entries.length && win.entries[idx].isDir
                                        && win.dragPaths.indexOf(win.entries[idx].path) < 0)
                                    win.dragTargetPath = win.entries[idx].path;
                                else
                                    win.dragTargetPath = "";
                            }
                        }
                        onReleased: function (mouse) {
                            if (dragging) {
                                dragging = false;
                                win.finishDrag();
                            }
                        }
                        onClicked: function (mouse) {
                            if (win.dragJustFinished) {
                                win.dragJustFinished = false;
                                return;
                            }
                            listRoot.forceActiveFocus();
                            win.statusText = "";
                            if (mouse.modifiers & Qt.ControlModifier)
                                win.toggleEntry(modelData);
                            else
                                win.selectEntry(modelData);
                        }
                        onDoubleClicked: function (mouse) {
                            if (modelData.isDir) {
                                win.statusText = "";
                                win.navigate(modelData.path);
                            }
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
                        visible: !win.searchActive
                        anchors.right: modifiedText.left
                        anchors.rightMargin: win.searchActive ? 0 : 16
                        anchors.verticalCenter: parent.verticalCenter
                        width: win.searchActive ? 0 : 70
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
                        width: win.searchActive ? 210 : 108
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideMiddle
                        text: win.searchActive ? (modelData.folder || "") : modelData.modified
                        color: win.cMetalDim
                        font.family: "DejaVu Sans"
                        font.pixelSize: 11
                    }
                }
            }

            // Rubber-band rectangle drawn over the rows while dragging.
            Rectangle {
                visible: win.rubberActive
                x: rubberArea.x + win.rubberLeft
                y: rubberArea.y + win.rubberTop
                width: win.rubberWidth
                height: win.rubberHeight
                color: Qt.rgba(0.84, 0.17, 0.17, 0.14)
                border.width: 1
                border.color: win.cRed
                z: 15
                enabled: false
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
        anchors.top: toolbar.bottom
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

    // Drag ghost label that follows the pointer while rows are dragged.
    Rectangle {
        visible: win.dragActive
        x: win.dragX + 14
        y: win.dragY + 12
        width: dragGhostText.implicitWidth + 22
        height: 26
        radius: 7
        color: "#232830"
        border.width: 1
        border.color: win.cRed
        z: 30
        Text {
            id: dragGhostText
            anchors.centerIn: parent
            text: win.dragLabel
            color: win.cWhite
            font.family: "DejaVu Sans"
            font.pixelSize: 11
            font.weight: Font.DemiBold
        }
    }

    // Modal dialog for Copy, Move, Rename, Delete, and Replace confirmation.
    FocusScope {
        id: dialogScope
        anchors.fill: parent
        visible: win.dialogKind !== ""
        z: 40

        Keys.onPressed: function (event) {
            if (event.key === Qt.Key_Escape) {
                win.closeDialog();
                event.accepted = true;
            } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                       && (win.dialogKind === "delete" || win.dialogKind === "replace")) {
                win.confirmDialog();
                event.accepted = true;
            }
        }

        Rectangle {
            anchors.fill: parent
            color: Qt.rgba(0, 0, 0, 0.6)
            MouseArea {
                anchors.fill: parent
                onClicked: {}
            }
        }

        Rectangle {
            id: dialogPanel
            anchors.centerIn: parent
            width: 480
            height: 214
            radius: 12
            color: "#141920"
            border.width: 1
            border.color: "#343B46"

            Text {
                id: dialogTitle
                anchors.top: parent.top
                anchors.topMargin: 18
                anchors.left: parent.left
                anchors.leftMargin: 22
                text: win.dialogKind === "copy" ? "Copy to folder"
                      : win.dialogKind === "move" ? "Move to folder"
                      : win.dialogKind === "rename" ? "Rename"
                      : win.dialogKind === "newfolder" ? "New folder"
                      : win.dialogKind === "replace" ? "Replace existing item?" : "Delete"
                color: win.cWhite
                font.family: "DejaVu Sans"
                font.pixelSize: 15
                font.weight: Font.DemiBold
            }
            Text {
                id: dialogSubject
                anchors.top: dialogTitle.bottom
                anchors.topMargin: 8
                anchors.left: parent.left
                anchors.leftMargin: 22
                anchors.right: parent.right
                anchors.rightMargin: 22
                elide: Text.ElideMiddle
                text: {
                    if (win.dialogKind === "replace")
                        return win.pendingReplaceText + " Replace it?";
                    var entry = win.selectedEntry();
                    var name = entry ? entry.name : "";
                    var count = win.pendingPaths.length;
                    if (win.dialogKind === "newfolder")
                        return "Folder name in \"" + win.currentPath + "\"";
                    if (win.dialogKind === "delete") {
                        if (count > 1)
                            return "Delete " + count + " items? You can restore them with Undo.";
                        return "Delete \"" + name + "\"? You can restore it with Undo.";
                    }
                    if (win.dialogKind === "rename")
                        return "New name for \"" + name + "\"";
                    if (count > 1)
                        return "Destination folder for " + count + " items";
                    return "Destination folder for \"" + name + "\"";
                }
                color: win.cMetal
                font.family: "DejaVu Sans"
                font.pixelSize: 12
            }
            Rectangle {
                id: inputBox
                visible: win.dialogKind !== "delete" && win.dialogKind !== "replace"
                anchors.top: dialogSubject.bottom
                anchors.topMargin: 12
                anchors.left: parent.left
                anchors.leftMargin: 22
                anchors.right: parent.right
                anchors.rightMargin: 22
                height: 36
                radius: 8
                color: "#0F1216"
                border.width: 1
                border.color: dialogInput.activeFocus ? win.cRed : "#343B46"

                TextInput {
                    id: dialogInput
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 12
                    verticalAlignment: TextInput.AlignVCenter
                    color: win.cWhite
                    selectionColor: win.cRed
                    selectedTextColor: "#FFFFFF"
                    font.family: "DejaVu Sans"
                    font.pixelSize: 13
                    selectByMouse: true
                    clip: true
                    Keys.onPressed: function (event) {
                        if (event.key === Qt.Key_Escape) {
                            win.closeDialog();
                            event.accepted = true;
                        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            win.confirmDialog();
                            event.accepted = true;
                        }
                    }
                }
            }
            Text {
                anchors.top: (win.dialogKind === "delete" || win.dialogKind === "replace") ? dialogSubject.bottom : inputBox.bottom
                anchors.topMargin: (win.dialogKind === "delete" || win.dialogKind === "replace") ? 10 : 8
                anchors.left: parent.left
                anchors.leftMargin: 22
                anchors.right: parent.right
                anchors.rightMargin: 22
                elide: Text.ElideRight
                text: win.dialogError
                color: "#F05A5A"
                font.family: "DejaVu Sans"
                font.pixelSize: 11
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 22
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 18
                spacing: 10

                Rectangle {
                    width: 100
                    height: 34
                    radius: 8
                    color: cancelMouse.containsMouse ? "#2E3540" : "#1C2129"
                    border.width: 1
                    border.color: "#343B46"
                    Text {
                        anchors.centerIn: parent
                        text: "Cancel"
                        color: win.cWhite
                        font.family: "DejaVu Sans"
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                    }
                    MouseArea {
                        id: cancelMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.closeDialog()
                    }
                }
                Rectangle {
                    width: 110
                    height: 34
                    radius: 8
                    color: dialogOkMouse.containsMouse ? "#E23A3A" : win.cRed
                    Text {
                        anchors.centerIn: parent
                        text: win.dialogKind === "copy" ? "Copy"
                              : win.dialogKind === "move" ? "Move"
                              : win.dialogKind === "rename" ? "Rename"
                              : win.dialogKind === "newfolder" ? "Create"
                              : win.dialogKind === "replace" ? "Replace" : "Delete"
                        color: "#FFFFFF"
                        font.family: "DejaVu Sans"
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                    }
                    MouseArea {
                        id: dialogOkMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: win.confirmDialog()
                    }
                }
            }
        }
    }
}
