// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs as Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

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
        return "qrc:/qt/qml/io/github/telly/icons/devices/device-" + kind + ".svg"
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

    // Ask what to play and where. device is the index of the screen to preselect, file a URL or "".
    function openPlayDialog(device, file) {
        // The one asked for, else the first that answered the search, else the first known.
        const online = telly.devices.find(d => d.online)
        playDialog.device = device >= 0 ? device : online ? online.index : (telly.devices.length > 0 ? telly.devices[0].index : -1)
        playDialog.setFile(file)
        playDialog.open()
    }

    // A file opened with Telly from the file manager.
    Connections {
        target: telly
        function onOfferedFileChanged() {
            if (telly.offeredFile.toString() !== "")
                root.openPlayDialog(-1, telly.offeredFile)
        }
    }
    Component.onCompleted: {
        if (telly.offeredFile.toString() !== "")
            openPlayDialog(-1, telly.offeredFile)
    }

    Dialogs.FileDialog {
        id: mediaPicker
        title: i18n("Choose a Video or Music File")
        nameFilters: [
            i18n("Videos and music (%1)", "*.mp4 *.m4v *.mkv *.webm *.avi *.mov *.ts *.m2ts *.mts *.mpg *.mpeg *.wmv *.flv *.ogv *.mp3 *.m4a *.aac *.flac *.ogg *.opus *.wav *.wma"),
            i18n("All files (*)")
        ]
        onAccepted: playDialog.setFile(selectedFile)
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
        property url file: ""
        property url subtitles: ""
        property bool withSubtitles: true

        function setFile(url) {
            file = url
            subtitles = url.toString() !== "" ? telly.subtitlesFor(url) : ""
            withSubtitles = true
        }

        customFooterActions: [
            Kirigami.Action {
                text: i18nc("@action:button", "Play")
                icon.name: "media-playback-start"
                enabled: playDialog.file.toString() !== "" && playDialog.device >= 0 && telly.idle
                onTriggered: {
                    telly.playFile(playDialog.device, playDialog.file, playDialog.subtitles, playDialog.withSubtitles)
                    telly.offeredFile = ""
                    playDialog.close()
                }
            },
            Kirigami.Action {
                text: i18nc("@action:button", "Cancel")
                icon.name: "dialog-cancel"
                onTriggered: {
                    telly.offeredFile = ""
                    playDialog.close()
                }
            }
        ]

        Kirigami.FormLayout {
            QQC2.ComboBox {
                Kirigami.FormData.label: i18n("Play on:")
                Layout.fillWidth: true
                model: telly.devices
                textRole: "name"
                currentIndex: telly.devices.findIndex(d => d.index === playDialog.device)
                onActivated: index => playDialog.device = telly.devices[index].index
                displayText: currentIndex >= 0 ? currentText : i18n("No TV found yet")
            }

            RowLayout {
                Kirigami.FormData.label: i18n("File:")
                Layout.fillWidth: true
                QQC2.Label {
                    Layout.fillWidth: true
                    elide: Text.ElideMiddle
                    text: playDialog.file.toString() !== "" ? root.fileName(playDialog.file) : i18n("None chosen")
                    color: playDialog.file.toString() !== "" ? Kirigami.Theme.textColor : Kirigami.Theme.disabledTextColor
                }
                QQC2.Button {
                    text: i18n("Choose…")
                    icon.name: "document-open"
                    onClicked: mediaPicker.open()
                }
            }

            RowLayout {
                Kirigami.FormData.label: i18n("Subtitles:")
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
                text: i18n("The TV plays the file itself, so you can pause and skip with its remote. Files it cannot play are converted while they play, with the subtitles drawn into the picture.")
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
                onTriggered: root.openPlayDialog(-1, "")
            },
            Kirigami.Action {
                text: i18n("Settings")
                icon.name: "configure"
                displayHint: Kirigami.DisplayHint.AlwaysHide
                onTriggered: root.pageStack.push(settingsPage)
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
                text: telly.message
                actions: [
                    Kirigami.Action {
                        visible: telly.canSeek
                        text: telly.paused ? i18n("Play") : i18n("Pause")
                        icon.name: telly.paused ? "media-playback-start" : "media-playback-pause"
                        onTriggered: telly.setPaused(!telly.paused)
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
                actions: Kirigami.Action {
                    visible: !telly.idle
                    text: i18n("Cancel")
                    icon.name: "dialog-cancel"
                    onTriggered: telly.stop()
                }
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
                            onClicked: root.openPlayDialog(row.modelData.index, "")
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
                                    onTriggered: root.openPlayDialog(row.modelData.index, "")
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

            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 4
                visible: list.count === 0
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
            }
        }
    }
}
