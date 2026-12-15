// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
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
                actions: Kirigami.Action {
                    text: i18n("Stop")
                    icon.name: "media-playback-stop"
                    onTriggered: ktelly.stop()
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
