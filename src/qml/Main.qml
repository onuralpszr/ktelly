// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs as Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.coreaddons as KCoreAddons

Kirigami.ApplicationWindow {
    id: root
    title: i18n("Telly")
    width: Kirigami.Units.gridUnit * 26
    height: Kirigami.Units.gridUnit * 32
    minimumWidth: Kirigami.Units.gridUnit * 15
    minimumHeight: Kirigami.Units.gridUnit * 20
    visible: false

    // Phones and narrow windows: buttons show only their icons and rarer actions go in a menu.
    readonly property bool narrow: width < Kirigami.Units.gridUnit * 24

    function kindIcon(kind) {
        return "qrc:/qt/qml/io/github/onuralpszr/telly/icons/devices/device-" + kind + ".svg"
    }

    function kindTitle(kind) {
        switch (kind) {
        case "tv": return i18n("TVs")
        case "cast": return i18n("Chromecasts")
        case "projector": return i18n("Projectors")
        }
        return i18n("Other screens")
    }

    // 1:02:03 or 2:03 for a time in milliseconds.
    function clock(ms) {
        const s = Math.max(0, Math.floor(ms / 1000))
        const h = Math.floor(s / 3600)
        const m = Math.floor(s / 60) % 60
        const sec = (s % 60).toString().padStart(2, "0")
        return h > 0 ? h + ":" + m.toString().padStart(2, "0") + ":" + sec : m + ":" + sec
    }

    function fileName(url) {
        const text = decodeURIComponent(url.toString())
        return text.substring(text.lastIndexOf("/") + 1)
    }

    // Ask what to play and where. device is the index of the screen to preselect, files a list of URLs.
    function openPlayDialog(device, files) {
        // The one asked for, else the first that answered the search, else the first known.
        const online = telly.devices.find(d => d.online)
        playDialog.device = device >= 0 ? device : online ? online.index : (telly.devices.length > 0 ? telly.devices[0].index : -1)
        // Opened from a TV's own button: that TV is the choice, so no need to ask again.
        playDialog.deviceChosen = device >= 0
        playDialog.setFiles(files)
        playDialog.open()
    }

    // Files opened with Telly from the file manager. More of them join the open dialog.
    function takeOfferedFiles() {
        const files = telly.offeredFiles
        if (files.length === 0)
            return
        telly.clearOfferedFiles()
        if (playDialog.opened)
            playDialog.addFiles(files)
        else
            openPlayDialog(-1, files)
    }
    Connections {
        target: telly
        function onOfferedFilesChanged() {
            root.takeOfferedFiles()
        }
    }
    Component.onCompleted: takeOfferedFiles()

    Dialogs.FileDialog {
        id: mediaPicker
        title: i18n("Choose Videos or Music")
        fileMode: Dialogs.FileDialog.OpenFiles
        nameFilters: [
            i18n("Videos and music (%1)", "*.mp4 *.m4v *.mkv *.webm *.avi *.mov *.ts *.m2ts *.mts *.mpg *.mpeg *.wmv *.flv *.ogv *.mp3 *.m4a *.aac *.flac *.ogg *.opus *.wav *.wma"),
            i18n("All files (*)")
        ]
        onAccepted: playDialog.addFiles(selectedFiles)
    }

    Dialogs.FileDialog {
        id: subtitlePicker
        title: i18n("Choose Subtitles")
        nameFilters: [i18n("Subtitles (%1)", "*.srt *.vtt"), i18n("All files (*)")]
        onAccepted: {
            playDialog.subtitles = selectedFile
            playDialog.withSubtitles = true
        }
    }

    Kirigami.Dialog {
        id: playDialog
        title: i18n("Play a File")
        standardButtons: Kirigami.Dialog.NoButton
        preferredWidth: Math.min(Kirigami.Units.gridUnit * 24, root.width - Kirigami.Units.gridUnit * 2)
        padding: Kirigami.Units.largeSpacing

        property int device: -1
        property bool deviceChosen: false
        property var files: []
        // Subtitles can be picked by hand when there is one file; more files use the ones next to each.
        property url subtitles: ""
        property bool withSubtitles: true

        function setFiles(urls) {
            files = []
            withSubtitles = true
            addFiles(urls)
        }
        function addFiles(urls) {
            const list = files.slice()
            for (const url of urls) {
                if (url.toString() !== "" && !list.some(f => f.toString() === url.toString()))
                    list.push(url)
            }
            files = list
            subtitles = files.length === 1 ? telly.subtitlesFor(files[0]) : ""
        }
        function removeFile(i) {
            const list = files.slice()
            list.splice(i, 1)
            files = list
            subtitles = files.length === 1 ? telly.subtitlesFor(files[0]) : ""
        }
        function moveFile(i, to) {
            if (to < 0 || to >= files.length)
                return
            const list = files.slice()
            list.splice(to, 0, list.splice(i, 1)[0])
            files = list
        }

        customFooterActions: [
            Kirigami.Action {
                text: i18nc("@action:button", "Play")
                icon.name: "media-playback-start"
                enabled: playDialog.files.length > 0 && playDialog.device >= 0 && telly.idle
                onTriggered: {
                    if (playDialog.files.length === 1)
                        telly.playFile(playDialog.device, playDialog.files[0], playDialog.subtitles, playDialog.withSubtitles)
                    else
                        telly.playFiles(playDialog.device, playDialog.files, playDialog.withSubtitles)
                    playDialog.close()
                }
            },
            Kirigami.Action {
                text: i18nc("@action:button", "Cancel")
                icon.name: "dialog-cancel"
                onTriggered: playDialog.close()
            }
        ]

        Kirigami.FormLayout {
            QQC2.Label {
                Kirigami.FormData.label: i18n("Play on:")
                visible: playDialog.deviceChosen
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: telly.devices.find(d => d.index === playDialog.device)?.name ?? ""
            }
            QQC2.ComboBox {
                Kirigami.FormData.label: i18n("Play on:")
                visible: !playDialog.deviceChosen
                Layout.fillWidth: true
                model: telly.devices
                textRole: "name"
                currentIndex: telly.devices.findIndex(d => d.index === playDialog.device)
                onActivated: index => playDialog.device = telly.devices[index].index
                displayText: currentIndex >= 0 ? currentText : i18n("No TV found yet")
            }

            ColumnLayout {
                Kirigami.FormData.label: playDialog.files.length > 1 ? i18n("Files, in order:") : i18n("File:")
                Layout.fillWidth: true
                spacing: 0

                QQC2.Label {
                    visible: playDialog.files.length === 0
                    text: i18n("None chosen")
                    color: Kirigami.Theme.disabledTextColor
                }
                Repeater {
                    model: playDialog.files
                    delegate: RowLayout {
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        QQC2.Label {
                            visible: playDialog.files.length > 1
                            text: (index + 1) + "."
                            color: Kirigami.Theme.disabledTextColor
                            font.features: { "tnum": 1 }
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            elide: Text.ElideMiddle
                            text: root.fileName(modelData)
                        }
                        QQC2.ToolButton {
                            visible: playDialog.files.length > 1
                            enabled: index > 0
                            icon.name: "arrow-up"
                            display: QQC2.AbstractButton.IconOnly
                            text: i18n("Play earlier")
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: hovered
                            onClicked: playDialog.moveFile(index, index - 1)
                        }
                        QQC2.ToolButton {
                            icon.name: "list-remove"
                            display: QQC2.AbstractButton.IconOnly
                            text: i18n("Remove")
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: hovered
                            onClicked: playDialog.removeFile(index)
                        }
                    }
                }
                QQC2.Button {
                    text: playDialog.files.length > 0 ? i18n("Add More…") : i18n("Choose…")
                    icon.name: playDialog.files.length > 0 ? "list-add" : "document-open"
                    onClicked: mediaPicker.open()
                }
            }

            QQC2.CheckBox {
                Kirigami.FormData.label: i18n("Subtitles:")
                visible: playDialog.files.length > 1
                text: i18n("Show the subtitles found next to each video")
                checked: playDialog.withSubtitles
                onToggled: playDialog.withSubtitles = checked
            }

            RowLayout {
                Kirigami.FormData.label: i18n("Subtitles:")
                visible: playDialog.files.length <= 1
                Layout.fillWidth: true
                QQC2.CheckBox {
                    id: subtitleSwitch
                    checked: playDialog.withSubtitles
                    enabled: playDialog.subtitles.toString() !== ""
                    onToggled: playDialog.withSubtitles = checked
                    QQC2.ToolTip.text: i18n("Show the subtitles")
                    QQC2.ToolTip.visible: hovered
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    text: playDialog.subtitles.toString() !== "" ? root.fileName(playDialog.subtitles) : i18n("None found next to the file")
                    color: playDialog.subtitles.toString() !== "" && playDialog.withSubtitles ? Kirigami.Theme.textColor : Kirigami.Theme.disabledTextColor
                }
                QQC2.Button {
                    text: i18n("Choose…")
                    icon.name: "document-open"
                    onClicked: subtitlePicker.open()
                }
            }

            QQC2.Label {
                Layout.fillWidth: true
                Layout.maximumWidth: Kirigami.Units.gridUnit * 20
                wrapMode: Text.WordWrap
                color: Kirigami.Theme.disabledTextColor
                text: i18n("The TV plays the file itself, so you can pause and skip with its remote. Files it cannot play are converted while they play, with the subtitles drawn into the picture. More files play one after another.")
            }
        }
    }

    pageStack.initialPage: Kirigami.ScrollablePage {
        id: page
        title: i18n("Share your screen")

        actions: [
            Kirigami.Action {
                text: telly.searching ? i18n("Searching") : i18n("Search again")
                icon.name: "view-refresh"
                enabled: !telly.searching
                onTriggered: telly.search()
            },
            Kirigami.Action {
                text: i18n("Play a File…")
                icon.name: "folder-videos"
                enabled: telly.idle
                onTriggered: root.openPlayDialog(-1, [])
            },
            Kirigami.Action {
                text: i18n("Settings")
                icon.name: "configure"
                displayHint: Kirigami.DisplayHint.AlwaysHide
                onTriggered: root.pageStack.push(settingsPage)
            },
            Kirigami.Action {
                text: i18n("About Telly")
                icon.name: "help-about"
                displayHint: Kirigami.DisplayHint.AlwaysHide
                onTriggered: root.pageStack.push(aboutPage)
            },
            Kirigami.Action {
                text: i18n("Remember what I share")
                icon.name: "bookmark-new"
                checkable: true
                checked: telly.rememberChoice
                displayHint: Kirigami.DisplayHint.AlwaysHide
                tooltip: i18n("Skip the screen picker next time and share the same screen or window")
                onToggled: telly.rememberChoice = checked
            }
        ]

        header: ColumnLayout {
            spacing: 0

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: telly.sharing
                type: Kirigami.MessageType.Positive
                icon.name: "video-display"
                text: telly.playingFile && telly.queue.length > 1 ? i18n("%1 (%2 of %3)", telly.message, telly.queueIndex + 1, telly.queue.length) : telly.message
                actions: [
                    Kirigami.Action {
                        visible: telly.playingFile && telly.queue.length > 1
                        enabled: telly.queueIndex > 0
                        text: i18n("Previous")
                        icon.name: "media-skip-backward"
                        displayHint: Kirigami.DisplayHint.IconOnly
                        onTriggered: telly.playPrevious()
                    },
                    Kirigami.Action {
                        visible: telly.canSeek
                        text: telly.paused ? i18n("Play") : i18n("Pause")
                        icon.name: telly.paused ? "media-playback-start" : "media-playback-pause"
                        onTriggered: telly.setPaused(!telly.paused)
                    },
                    Kirigami.Action {
                        visible: telly.playingFile && telly.queue.length > 1
                        enabled: telly.queueIndex + 1 < telly.queue.length
                        text: i18n("Next")
                        icon.name: "media-skip-forward"
                        displayHint: Kirigami.DisplayHint.IconOnly
                        onTriggered: telly.playNext()
                    },
                    Kirigami.Action {
                        text: i18n("Stop")
                        icon.name: "media-playback-stop"
                        onTriggered: telly.stop()
                    }
                ]
            }

            // Where the TV is in the file, and a slider to jump around in it.
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.largeSpacing
                Layout.rightMargin: Kirigami.Units.largeSpacing
                // A converted file plays straight through, with nothing to show here.
                visible: telly.canSeek && telly.duration > 0

                QQC2.Label {
                    text: root.clock(positionSlider.pressed ? positionSlider.value : telly.position)
                    font.features: { "tnum": 1 }
                }
                QQC2.Slider {
                    id: positionSlider
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(1, telly.duration)
                    onPressedChanged: {
                        if (!pressed)
                            telly.seek(value)
                    }
                    Binding on value {
                        when: !positionSlider.pressed
                        value: telly.position
                        restoreMode: Binding.RestoreNone
                    }
                }
                QQC2.Label {
                    text: root.clock(telly.duration)
                    font.features: { "tnum": 1 }
                }
            }

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: !telly.sharing && telly.message !== ""
                type: telly.messageIsWarning ? Kirigami.MessageType.Warning : Kirigami.MessageType.Information
                text: telly.message
                actions: [
                    Kirigami.Action {
                        visible: !telly.idle
                        text: i18n("Cancel")
                        icon.name: "dialog-cancel"
                        onTriggered: telly.stop()
                    },
                    Kirigami.Action {
                        visible: telly.idle
                        text: i18n("Dismiss")
                        icon.name: "dialog-close"
                        displayHint: Kirigami.DisplayHint.IconOnly
                        onTriggered: telly.dismissMessage()
                    }
                ]
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                visible: telly.searching

                QQC2.BusyIndicator {
                    running: telly.searching
                    Layout.preferredWidth: Kirigami.Units.iconSizes.medium
                    Layout.preferredHeight: Kirigami.Units.iconSizes.medium
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    text: i18n("Looking for TVs and other displays on your network...")
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.disabledTextColor
                }
            }
        }

        ListView {
            id: list
            model: telly.devices
            spacing: Kirigami.Units.smallSpacing

            delegate: ColumnLayout {
                id: row
                required property var modelData
                required property int index
                width: ListView.view.width
                spacing: 0

                // A heading above the first TV, the first Chromecast and so on.
                Kirigami.ListSectionHeader {
                    Layout.fillWidth: true
                    visible: row.index === 0 || telly.devices[row.index - 1].kind !== row.modelData.kind
                    text: root.kindTitle(row.modelData.kind)
                }

                QQC2.ItemDelegate {
                    id: item
                    Layout.fillWidth: true
                    enabled: telly.idle
                    onClicked: telly.cast(row.modelData.index)

                    contentItem: RowLayout {
                        spacing: Kirigami.Units.largeSpacing

                        Kirigami.Icon {
                            source: root.kindIcon(row.modelData.kind)
                            opacity: row.modelData.online || telly.searching ? 1 : 0.5
                            Layout.preferredWidth: root.narrow ? Kirigami.Units.iconSizes.medium : Kirigami.Units.iconSizes.large
                            Layout.preferredHeight: Layout.preferredWidth
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Kirigami.Heading {
                                level: 3
                                text: row.modelData.name
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                color: Kirigami.Theme.disabledTextColor
                                text: {
                                    let parts = [row.modelData.address]
                                    if (row.modelData.model && !root.narrow)
                                        parts.push(row.modelData.model)
                                    if (!row.modelData.online && !telly.searching)
                                        parts.push(i18n("not seen right now"))
                                    return parts.join(i18nc("separator between address and model", ", "))
                                }
                            }
                        }
                        QQC2.Button {
                            text: i18nc("@action:button share the screen to this device", "Share")
                            icon.name: "media-playback-start"
                            display: root.narrow ? QQC2.AbstractButton.IconOnly : QQC2.AbstractButton.TextBesideIcon
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: root.narrow && hovered
                            onClicked: telly.cast(row.modelData.index)
                        }
                        QQC2.ToolButton {
                            visible: !root.narrow
                            icon.name: "folder-videos"
                            display: QQC2.AbstractButton.IconOnly
                            text: i18n("Play a file on this device")
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: hovered
                            onClicked: root.openPlayDialog(row.modelData.index, [])
                        }
                        QQC2.ToolButton {
                            visible: !root.narrow
                            icon.name: "edit-delete-remove"
                            display: QQC2.AbstractButton.IconOnly
                            text: i18n("Forget this device")
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: hovered
                            onClicked: telly.forget(row.modelData.index)
                        }
                        QQC2.ToolButton {
                            visible: root.narrow
                            icon.name: "overflow-menu"
                            display: QQC2.AbstractButton.IconOnly
                            text: i18n("More")
                            onClicked: moreMenu.popup()

                            QQC2.Menu {
                                id: moreMenu
                                QQC2.MenuItem {
                                    text: i18n("Play a File…")
                                    icon.name: "folder-videos"
                                    onTriggered: root.openPlayDialog(row.modelData.index, [])
                                }
                                QQC2.MenuItem {
                                    text: i18n("Forget This Device")
                                    icon.name: "edit-delete-remove"
                                    onTriggered: telly.forget(row.modelData.index)
                                }
                            }
                        }
                    }
                }
            }

            // Experimental: Miracast TVs found over Wi-Fi Direct, each with a Share button.
            footer: ColumnLayout {
                width: ListView.view.width
                visible: telly.miracast
                spacing: 0

                Kirigami.ListSectionHeader {
                    Layout.fillWidth: true
                    text: i18n("Miracast TVs (experimental)")
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.margins: Kirigami.Units.largeSpacing
                    visible: telly.miracastDevices.length === 0
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.disabledTextColor
                    text: i18n("None found yet. On the TV, open Screen Mirroring and search again.")
                }
                Repeater {
                    model: telly.miracastDevices

                    delegate: RowLayout {
                        id: mira
                        required property var modelData
                        required property int index
                        Layout.fillWidth: true
                        Layout.margins: Kirigami.Units.largeSpacing
                        spacing: Kirigami.Units.largeSpacing

                        Kirigami.Icon {
                            source: "video-television"
                            Layout.preferredWidth: root.narrow ? Kirigami.Units.iconSizes.medium : Kirigami.Units.iconSizes.large
                            Layout.preferredHeight: Layout.preferredWidth
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Kirigami.Heading {
                                level: 3
                                text: mira.modelData.name
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                color: Kirigami.Theme.disabledTextColor
                                text: mira.modelData.ready
                                    ? (mira.modelData.model || i18n("Miracast over Wi-Fi Direct"))
                                    : i18n("Busy right now")
                            }
                        }
                        QQC2.Button {
                            text: i18nc("@action:button share the screen to this device", "Share")
                            icon.name: "media-playback-start"
                            display: root.narrow ? QQC2.AbstractButton.IconOnly : QQC2.AbstractButton.TextBesideIcon
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: root.narrow && hovered
                            onClicked: telly.castMiracast(mira.index)
                        }
                    }
                }
            }

            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 4
                visible: list.count === 0 && !telly.miracast
                icon.name: telly.searching ? "network-wireless" : "video-display"
                text: telly.searching ? i18n("Searching...") : i18n("Nothing found")
                explanation: telly.searching
                    ? i18n("Displays show up here as soon as they answer.")
                    : i18n("Make sure the TV or display is on and on the same network, or type its IP address below.")
            }
        }

        footer: QQC2.ToolBar {
            contentItem: RowLayout {
                QQC2.TextField {
                    id: ipField
                    Layout.fillWidth: true
                    placeholderText: i18n("IP address, for example 192.168.1.9")
                    inputMethodHints: Qt.ImhPreferNumbers
                    onAccepted: addButton.clicked()
                }
                QQC2.Button {
                    id: addButton
                    text: i18n("Add")
                    icon.name: "list-add"
                    enabled: ipField.text.length > 0
                    onClicked: {
                        telly.addAddress(ipField.text)
                        ipField.text = ""
                    }
                }
            }
        }
    }

    Component {
        id: settingsPage

        Kirigami.ScrollablePage {
            title: i18n("Settings")

            Kirigami.FormLayout {
                QQC2.ComboBox {
                    id: encoderBox
                    Kirigami.FormData.label: i18n("Video encoder:")
                    textRole: "name"
                    valueRole: "id"
                    model: [{ id: "", name: i18n("Automatic, the fastest one that works") }].concat(telly.encoders)
                    Component.onCompleted: currentIndex = Math.max(0, indexOfValue(telly.encoder))
                    onActivated: telly.encoder = currentValue
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 20
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.disabledTextColor
                    text: i18n("The graphics card is the fastest and keeps the computer cool. When an encoder does not work, Telly tries the next one.")
                }

                QQC2.ComboBox {
                    Kirigami.FormData.label: i18n("Smoothness:")
                    textRole: "text"
                    valueRole: "value"
                    model: [
                        { value: 30, text: i18n("30 frames a second") },
                        { value: 60, text: i18n("60 frames a second, for videos and games") }
                    ]
                    Component.onCompleted: currentIndex = indexOfValue(telly.frameRate)
                    onActivated: telly.frameRate = currentValue
                }

                QQC2.ComboBox {
                    Kirigami.FormData.label: i18n("Quality:")
                    textRole: "text"
                    valueRole: "value"
                    model: [
                        { value: 0, text: i18n("Low, for weak Wi-Fi") },
                        { value: 1, text: i18n("Balanced") },
                        { value: 2, text: i18n("High, for a strong network") }
                    ]
                    Component.onCompleted: currentIndex = indexOfValue(telly.quality)
                    onActivated: telly.quality = currentValue
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 20
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.disabledTextColor
                    text: i18n("Changes take effect the next time you share.")
                }

                Kirigami.Separator {
                    Kirigami.FormData.isSection: true
                    Kirigami.FormData.label: i18n("Problems")
                }

                QQC2.Switch {
                    Kirigami.FormData.label: i18n("Debug log:")
                    text: i18n("Save a debug log")
                    checked: telly.debugLog
                    onToggled: telly.debugLog = checked
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 20
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.disabledTextColor
                    text: i18n("Writes everything Telly does to %1. Attach this file when you report a problem.", telly.logPath)
                }
                QQC2.Button {
                    text: i18n("Open Log Folder")
                    icon.name: "folder-open"
                    onClicked: telly.openLogFolder()
                }

                Kirigami.Separator {
                    Kirigami.FormData.isSection: true
                    Kirigami.FormData.label: i18n("Experimental")
                }

                QQC2.Switch {
                    Kirigami.FormData.label: i18n("Miracast:")
                    text: i18n("Find Miracast TVs over Wi-Fi Direct")
                    enabled: telly.miracastAvailable
                    checked: telly.miracast
                    onToggled: telly.miracast = checked
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 20
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.disabledTextColor
                    text: telly.miracastAvailable
                        ? i18n("Lists TVs that support Miracast, and shares the screen to them. This is still experimental and does not connect with every Wi-Fi card yet. Your home Wi-Fi stays connected. Telly saves a debug log of every Miracast try.")
                        : i18n("This computer has no Wi-Fi Direct device, or NetworkManager cannot be reached.")
                }
            }
        }
    }

    Component {
        id: aboutPage

        Kirigami.AboutPage {
            aboutData: KCoreAddons.AboutData
            getInvolvedUrl: "https://github.com/onuralpszr/telly"

            header: Kirigami.InlineMessage {
                position: Kirigami.InlineMessage.Position.Header
                visible: true
                type: Kirigami.MessageType.Information
                icon.name: "dialog-information"
                text: i18n("Telly is in beta. Things can still change or break between releases. Please report anything that goes wrong.")
            }
        }
    }
}
