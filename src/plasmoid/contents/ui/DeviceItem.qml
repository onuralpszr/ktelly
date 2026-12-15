// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls as QQC2
import org.kde.plasma.extras as PlasmaExtras
import org.kde.plasma.plasmoid

PlasmaExtras.ExpandableListItem {
    id: item

    required property PlasmoidItem plasmoidItem
    required property var modelData

    readonly property var info: plasmoidItem.info
    readonly property bool isCurrent: info.state !== "idle" && info.deviceName === modelData.name
    readonly property bool sharingHere: isCurrent && info.state === "casting"

    // The same pictures as in the window, installed next to the widget.
    icon: Qt.resolvedUrl("../icons/device-" + (modelData.kind || "display") + ".svg")
    iconEmblem: sharingHere ? "emblem-success" : ""
    title: modelData.name
    subtitle: {
        if (sharingHere) {
            return i18n("Showing your screen");
        }
        if (isCurrent) {
            return info.state === "picking" ? i18n("Choose what to share…") : i18n("Connecting…");
        }
        if (!modelData.online && !info.searching) {
            return i18n("Not seen right now");
        }
        return modelData.model ? modelData.model : modelData.address;
    }
    isBusy: isCurrent && !sharingHere
    opacity: modelData.online || info.searching || isCurrent ? 1 : 0.6

    defaultActionButtonAction: QQC2.Action {
        text: item.isCurrent ? i18n("Stop") : i18n("Share")
        icon.name: item.isCurrent ? "media-playback-stop" : "media-playback-start"
        enabled: item.isCurrent || item.info.state === "idle"
        onTriggered: item.isCurrent ? item.plasmoidItem.call("Stop") : item.plasmoidItem.call("Share", [item.modelData.location])
    }

    contextualActions: [
        QQC2.Action {
            text: i18n("Forget This Device")
            icon.name: "edit-delete-remove"
            enabled: !item.isCurrent
            onTriggered: item.plasmoidItem.call("Forget", [item.modelData.location])
        }
    ]

    customExpandedViewContent: null
}
