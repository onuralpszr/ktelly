// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QPointer>

class Backend;
class KStatusNotifierItem;
class QMenu;
class QWindow;

// The tray icon: pick a device and share in two clicks, without opening the window.
class Tray : public QObject
{
    Q_OBJECT
public:
    Tray(Backend *backend, QObject *parent = nullptr);

    void setWindow(QWindow *window);
    void showWindow();

private:
    void rebuild();
    void updateIcon();

    Backend *m_backend;
    KStatusNotifierItem *m_item;
    QMenu *m_menu;
    QPointer<QWindow> m_window;
};
