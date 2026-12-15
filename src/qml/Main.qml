// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs as Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.ApplicationWindow {
    id: root
    title: i18n("Ktelly")
    width: Kirigami.Units.gridUnit * 26
    height: Kirigami.Units.gridUnit * 32
    minimumWidth: Kirigami.Units.gridUnit * 20
    minimumHeight: Kirigami.Units.gridUnit * 20
    visible: false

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
        const online = ktelly.devices.findIndex(d => d.online)
        playDialog.device = device >= 0 ? device : online >= 0 ? online : (ktelly.devices.length > 0 ? 0 : -1)
        playDialog.setFile(file)
        playDialog.open()
    }

    // A file opened with Ktelly from the file manager.
    Connections {
        target: ktelly
        function onOfferedFileChanged() {
            if (ktelly.offeredFile.toString() !== "")
                root.openPlayDialog(-1, ktelly.offeredFile)
        }
    }
    Component.onCompleted: {
        if (ktelly.offeredFile.toString() !== "")
            openPlayDialog(-1, ktelly.offeredFile)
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
        preferredWidth: Kirigami.Units.gridUnit * 24
        padding: Kirigami.Units.largeSpacing

        property int device: -1
        property url file: ""
        property url subtitles: ""
        property bool withSubtitles: true

        function setFile(url) {
            file = url
            subtitles = url.toString() !== "" ? ktelly.subtitlesFor(url) : ""
            withSubtitles = true
        }

        customFooterActions: [
            Kirigami.Action {
                text: i18nc("@action:button", "Play")
                icon.name: "media-playback-start"
                enabled: playDialog.file.toString() !== "" && playDialog.device >= 0 && ktelly.idle
                onTriggered: {
                    ktelly.playFile(playDialog.device, playDialog.file, playDialog.subtitles, playDialog.withSubtitles)
                    ktelly.offeredFile = ""
                    playDialog.close()
                }
            },
            Kirigami.Action {
                text: i18nc("@action:button", "Cancel")
                icon.name: "dialog-cancel"
                onTriggered: {
                    ktelly.offeredFile = ""
                    playDialog.close()
                }
            }
        ]

        Kirigami.FormLayout {
            QQC2.ComboBox {
                Kirigami.FormData.label: i18n("Play on:")
                Layout.fillWidth: true
                model: ktelly.devices
                textRole: "name"
                currentIndex: playDialog.device
                onCurrentIndexChanged: playDialog.device = currentIndex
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
                text: ktelly.searching ? i18n("Searching") : i18n("Search again")
                icon.name: "view-refresh"
                enabled: !ktelly.searching
                onTriggered: ktelly.search()
            },
            Kirigami.Action {
                text: i18n("Play a File…")
                icon.name: "folder-videos"
                enabled: ktelly.idle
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
                checked: ktelly.rememberChoice
                displayHint: Kirigami.DisplayHint.AlwaysHide
                tooltip: i18n("Skip the screen picker next time and share the same screen or window")
                onToggled: ktelly.rememberChoice = checked
            }
        ]

        header: ColumnLayout {
            spacing: 0

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: ktelly.sharing
                type: Kirigami.MessageType.Positive
                icon.name: "video-display"
                text: ktelly.message
                actions: [
                    Kirigami.Action {
                        visible: ktelly.canSeek
                        text: ktelly.paused ? i18n("Play") : i18n("Pause")
                        icon.name: ktelly.paused ? "media-playback-start" : "media-playback-pause"
                        onTriggered: ktelly.setPaused(!ktelly.paused)
                    },
                    Kirigami.Action {
                        text: i18n("Stop")
                        icon.name: "media-playback-stop"
                        onTriggered: ktelly.stop()
                    }
                ]
            }

            // Where the TV is in the file, and a slider to jump around in it.
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Kirigami.Units.largeSpacing
                Layout.rightMargin: Kirigami.Units.largeSpacing
                // A converted file plays straight through, with nothing to show here.
                visible: ktelly.canSeek && ktelly.duration > 0

                QQC2.Label {
                    text: root.clock(positionSlider.pressed ? positionSlider.value : ktelly.position)
                    font.features: { "tnum": 1 }
                }
                QQC2.Slider {
                    id: positionSlider
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(1, ktelly.duration)
                    onPressedChanged: {
                        if (!pressed)
                            ktelly.seek(value)
                    }
                    Binding on value {
                        when: !positionSlider.pressed
                        value: ktelly.position
                        restoreMode: Binding.RestoreNone
                    }
                }
                QQC2.Label {
                    text: root.clock(ktelly.duration)
                    font.features: { "tnum": 1 }
                }
            }

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: !ktelly.sharing && ktelly.message !== ""
                type: ktelly.messageIsWarning ? Kirigami.MessageType.Warning : Kirigami.MessageType.Information
                text: ktelly.message
                actions: Kirigami.Action {
                    visible: !ktelly.idle
                    text: i18n("Cancel")
                    icon.name: "dialog-cancel"
                    onTriggered: ktelly.stop()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                visible: ktelly.searching

                QQC2.BusyIndicator {
                    running: ktelly.searching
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
            model: ktelly.devices
            spacing: Kirigami.Units.smallSpacing

            delegate: QQC2.ItemDelegate {
                id: item
                required property var modelData
                required property int index
                width: ListView.view.width
                enabled: ktelly.idle
                onClicked: ktelly.cast(index)

                contentItem: RowLayout {
                    spacing: Kirigami.Units.largeSpacing

                    Kirigami.Icon {
                        source: item.modelData.icon
                        opacity: item.modelData.online || ktelly.searching ? 1 : 0.5
                        Layout.preferredWidth: Kirigami.Units.iconSizes.large
                        Layout.preferredHeight: Kirigami.Units.iconSizes.large
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Kirigami.Heading {
                            level: 3
                            text: item.modelData.name
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            color: Kirigami.Theme.disabledTextColor
                            text: {
                                let parts = [item.modelData.address]
                                if (item.modelData.model)
                                    parts.push(item.modelData.model)
                                if (!item.modelData.online && !ktelly.searching)
                                    parts.push(i18n("not seen right now"))
                                return parts.join(i18nc("separator between address and model", ", "))
                            }
                        }
                    }
                    QQC2.Button {
                        text: i18nc("@action:button share the screen to this device", "Share")
                        icon.name: "media-playback-start"
                        onClicked: ktelly.cast(item.index)
                    }
                    QQC2.ToolButton {
                        icon.name: "folder-videos"
                        display: QQC2.AbstractButton.IconOnly
                        text: i18n("Play a file on this device")
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        onClicked: root.openPlayDialog(item.index, "")
                    }
                    QQC2.ToolButton {
                        icon.name: "edit-delete-remove"
                        display: QQC2.AbstractButton.IconOnly
                        text: i18n("Forget this device")
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        onClicked: ktelly.forget(item.index)
                    }
                }
            }

            Kirigami.PlaceholderMessage {
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 4
                visible: list.count === 0
                icon.name: ktelly.searching ? "network-wireless" : "video-display"
                text: ktelly.searching ? i18n("Searching...") : i18n("Nothing found")
                explanation: ktelly.searching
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
                        ktelly.addAddress(ipField.text)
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
                    model: [{ id: "", name: i18n("Automatic, the fastest one that works") }].concat(ktelly.encoders)
                    Component.onCompleted: currentIndex = Math.max(0, indexOfValue(ktelly.encoder))
                    onActivated: ktelly.encoder = currentValue
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 20
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.disabledTextColor
                    text: i18n("The graphics card is the fastest and keeps the computer cool. When an encoder does not work, Ktelly tries the next one.")
                }

                QQC2.ComboBox {
                    Kirigami.FormData.label: i18n("Smoothness:")
                    textRole: "text"
                    valueRole: "value"
                    model: [
                        { value: 30, text: i18n("30 frames a second") },
                        { value: 60, text: i18n("60 frames a second, for videos and games") }
                    ]
                    Component.onCompleted: currentIndex = indexOfValue(ktelly.frameRate)
                    onActivated: ktelly.frameRate = currentValue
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
                    Component.onCompleted: currentIndex = indexOfValue(ktelly.quality)
                    onActivated: ktelly.quality = currentValue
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
                    checked: ktelly.debugLog
                    onToggled: ktelly.debugLog = checked
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 20
                    wrapMode: Text.WordWrap
                    color: Kirigami.Theme.disabledTextColor
                    text: i18n("Writes everything Ktelly does to %1. Attach this file when you report a problem.", ktelly.logPath)
                }
                QQC2.Button {
                    text: i18n("Open Log Folder")
                    icon.name: "folder-open"
                    onClicked: ktelly.openLogFolder()
                }
            }
        }
    }
}
