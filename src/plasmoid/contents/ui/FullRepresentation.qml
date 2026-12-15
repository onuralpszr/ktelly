// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.extras as PlasmaExtras
import org.kde.plasma.plasmoid

PlasmaExtras.Representation {
    id: full

    required property PlasmoidItem plasmoidItem
    readonly property var info: plasmoidItem.info

    Layout.minimumWidth: Kirigami.Units.gridUnit * 18
    Layout.minimumHeight: Kirigami.Units.gridUnit * 12
    Layout.preferredWidth: Kirigami.Units.gridUnit * 22
    Layout.preferredHeight: Kirigami.Units.gridUnit * 20

    collapseMarginsHint: true

    header: PlasmaExtras.PlasmoidHeading {
        contentItem: RowLayout {
            spacing: Kirigami.Units.smallSpacing

            PlasmaComponents3.Switch {
                id: rememberSwitch
                Layout.fillWidth: true
                text: i18n("Remember what I share")
                checked: full.info.rememberChoice
                enabled: full.plasmoidItem.reachable
                onToggled: full.plasmoidItem.call("SetRememberChoice", [checked])

                PlasmaComponents3.ToolTip.text: i18n("Skip the screen picker next time and share the same screen or window")
                PlasmaComponents3.ToolTip.visible: hovered
                PlasmaComponents3.ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            PlasmaComponents3.ToolButton {
                icon.name: "list-add"
                display: PlasmaComponents3.AbstractButton.IconOnly
                text: i18n("Add a device by its address")
                checkable: true
                checked: addRow.visible
                enabled: full.plasmoidItem.reachable
                onToggled: {
                    addRow.visible = checked;
                    if (checked) {
                        addField.forceActiveFocus();
                    }
                }
                PlasmaComponents3.ToolTip.text: text
                PlasmaComponents3.ToolTip.visible: hovered
            }

            PlasmaComponents3.ToolButton {
                icon.name: "view-refresh"
                display: PlasmaComponents3.AbstractButton.IconOnly
                text: i18n("Search again")
                enabled: full.plasmoidItem.reachable && !full.info.searching
                onClicked: full.plasmoidItem.call("Search")
                PlasmaComponents3.ToolTip.text: text
                PlasmaComponents3.ToolTip.visible: hovered
            }

            PlasmaComponents3.ToolButton {
                icon.name: "configure"
                display: PlasmaComponents3.AbstractButton.IconOnly
                text: i18n("Open Ktelly")
                onClicked: full.plasmoidItem.call("Show")
                PlasmaComponents3.ToolTip.text: text
                PlasmaComponents3.ToolTip.visible: hovered
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
            visible: full.info.message !== "" && full.info.state !== "casting"
            type: full.info.warning ? Kirigami.MessageType.Warning : Kirigami.MessageType.Information
            text: full.info.message
            showCloseButton: full.info.warning
        }

        RowLayout {
            id: addRow
            visible: false
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing

            PlasmaComponents3.TextField {
                id: addField
                Layout.fillWidth: true
                placeholderText: i18n("IP address, for example 192.168.1.9")
                onAccepted: addButton.clicked()
            }
            PlasmaComponents3.Button {
                id: addButton
                text: i18n("Add")
                icon.name: "list-add"
                enabled: addField.text.length > 0
                onClicked: {
                    full.plasmoidItem.call("AddAddress", [addField.text]);
                    addField.text = "";
                    addRow.visible = false;
                }
            }
        }

        PlasmaComponents3.ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth - contentItem.leftMargin - contentItem.rightMargin

            contentItem: ListView {
                id: devicesView
                model: full.info.devices
                clip: true
                topMargin: Kirigami.Units.smallSpacing * 2
                bottomMargin: Kirigami.Units.smallSpacing * 2
                leftMargin: Kirigami.Units.smallSpacing * 2
                rightMargin: Kirigami.Units.smallSpacing * 2
                spacing: Kirigami.Units.smallSpacing

                delegate: DeviceItem {
                    width: ListView.view.width - ListView.view.leftMargin - ListView.view.rightMargin
                    plasmoidItem: full.plasmoidItem
                }

                header: RowLayout {
                    width: ListView.view.width - ListView.view.leftMargin - ListView.view.rightMargin
                    visible: full.info.searching && devicesView.count > 0
                    height: visible ? implicitHeight + Kirigami.Units.smallSpacing : 0

                    PlasmaComponents3.BusyIndicator {
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                        running: parent.visible
                    }
                    PlasmaComponents3.Label {
                        Layout.fillWidth: true
                        text: i18n("Looking for more displays…")
                        opacity: 0.7
                        elide: Text.ElideRight
                    }
                }

                Loader {
                    anchors.centerIn: parent
                    width: parent.width - Kirigami.Units.gridUnit * 4
                    active: devicesView.count === 0
                    sourceComponent: PlasmaExtras.PlaceholderMessage {
                        iconName: !full.plasmoidItem.reachable ? "dialog-warning"
                            : full.info.searching ? "network-wireless-acquiring" : "video-display"
                        text: !full.plasmoidItem.reachable ? i18n("Ktelly is not running")
                            : full.info.searching ? i18n("Looking for displays…") : i18n("No displays found")
                        explanation: !full.plasmoidItem.reachable ? ""
                            : full.info.searching ? i18n("TVs and other displays on your network show up here.")
                            : i18n("Make sure the TV is on and on the same network, or add it by its address.")
                        helpfulAction: QQC2.Action {
                            enabled: !full.info.searching
                            text: full.plasmoidItem.reachable ? i18n("Search Again") : i18n("Start Ktelly")
                            icon.name: full.plasmoidItem.reachable ? "view-refresh" : "media-playback-start"
                            onTriggered: full.plasmoidItem.reachable ? full.plasmoidItem.call("Search") : full.plasmoidItem.refresh()
                        }
                    }
                }
            }
        }
    }
}
