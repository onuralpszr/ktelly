// SPDX-FileCopyrightText: 2026 Telly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

pragma ComponentBehavior: Bound

import QtQuick
import org.kde.kirigami as Kirigami
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.plasmoid
import org.kde.plasma.workspace.dbus as DBus

PlasmoidItem {
    id: root

    // What the Telly app reports over D-Bus, see State() in src/dbusapi.h.
    property var info: ({
        state: "idle",
        message: "",
        warning: false,
        searching: false,
        rememberChoice: false,
        deviceName: "",
        devices: []
    })
    property bool reachable: false

    readonly property bool sharing: info.state === "casting"
    readonly property bool busy: info.state === "picking" || info.state === "connecting"
    readonly property bool inPanel: [
        PlasmaCore.Types.TopEdge,
        PlasmaCore.Types.RightEdge,
        PlasmaCore.Types.BottomEdge,
        PlasmaCore.Types.LeftEdge,
    ].includes(Plasmoid.location)

    function call(member, args, onReply) {
        DBus.SessionBus.asyncCall({
            service: "io.github.onuralpszr.telly",
            path: "/Telly",
            iface: "io.github.onuralpszr.telly.Telly",
            member: member,
            arguments: args ?? []
        }, reply => {
            root.reachable = true;
            if (onReply) {
                onReply(reply);
            }
        }, error => {
            root.reachable = false;
            console.warn("Telly:", member, error.message ?? error);
        });
    }

    function refresh() {
        call("State", [], reply => {
            const text = typeof reply === "string" ? reply : (reply.value ?? reply[0]);
            try {
                root.info = JSON.parse(text);
            } catch (e) {
                console.warn("Telly: could not read the state", e);
            }
        });
    }

    Plasmoid.icon: inPanel ? "io.github.onuralpszr.telly-symbolic" : "io.github.onuralpszr.telly"
    // Always shown, so sharing is one click away.
    Plasmoid.status: PlasmaCore.Types.ActiveStatus
    Plasmoid.title: i18n("Telly")
    toolTipMainText: i18n("Telly")
    toolTipSubText: sharing || busy ? info.message : i18n("Share your screen to a TV or another display")

    compactRepresentation: CompactRepresentation {
        plasmoidItem: root
    }

    fullRepresentation: FullRepresentation {
        plasmoidItem: root
        Plasmoid.backgroundHints: root.inPanel ? PlasmaCore.Types.NoBackground : PlasmaCore.Types.DefaultBackground
    }

    // Telly says Changed() whenever something in its state moves.
    DBus.SignalWatcher {
        busType: DBus.BusType.Session
        service: "io.github.onuralpszr.telly"
        path: "/Telly"
        iface: "io.github.onuralpszr.telly.Telly"

        // The watcher calls dbus<SignalName> for each signal.
        function dbusChanged() {
            root.refresh();
        }
    }

    DBus.DBusServiceWatcher {
        busType: DBus.BusType.Session
        watchedService: "io.github.onuralpszr.telly"
        onRegisteredChanged: root.refresh()
    }

    onExpandedChanged: {
        if (root.expanded) {
            refresh();
        }
    }

    PlasmaCore.Action {
        id: openAction
        text: i18n("Open Telly")
        icon.name: "io.github.onuralpszr.telly"
        onTriggered: root.call("Show")
    }

    // Asking for the state also starts Telly in the background through D-Bus activation.
    Component.onCompleted: {
        Plasmoid.contextualActions = [openAction];
        refresh();
    }
}
