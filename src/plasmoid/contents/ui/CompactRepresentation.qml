// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import org.kde.kirigami as Kirigami
import org.kde.plasma.plasmoid

MouseArea {
    id: compact

    required property PlasmoidItem plasmoidItem

    hoverEnabled: true
    acceptedButtons: Qt.LeftButton | Qt.MiddleButton

    property bool wasExpanded: false
    onPressed: wasExpanded = plasmoidItem.expanded
    onClicked: mouse => {
        if (mouse.button === Qt.MiddleButton) {
            // Middle click stops sharing, like muting in the volume widget.
            plasmoidItem.call("Stop");
        } else {
            plasmoidItem.expanded = !wasExpanded;
        }
    }

    Kirigami.Icon {
        anchors.fill: parent
        source: Plasmoid.icon
        active: compact.containsMouse
    }

    // A small dot while the screen is on a TV.
    Rectangle {
        visible: compact.plasmoidItem.sharing || compact.plasmoidItem.busy
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        width: Math.round(parent.width / 3)
        height: width
        radius: width / 2
        color: compact.plasmoidItem.sharing ? Kirigami.Theme.positiveTextColor : Kirigami.Theme.neutralTextColor
        border.width: 1
        border.color: Kirigami.Theme.backgroundColor
    }
}
