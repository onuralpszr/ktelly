// SPDX-FileCopyrightText: 2026 Ktelly contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "tray.h"
#include "backend.h"

#include <KLocalizedString>
#include <KStatusNotifierItem>

#include <QApplication>
#include <QIcon>
#include <QMenu>
#include <QWindow>

Tray::Tray(Backend *backend, QObject *parent)
    : QObject(parent)
    , m_backend(backend)
    , m_item(new KStatusNotifierItem(QStringLiteral("ktelly"), this))
    , m_menu(new QMenu)
{
    m_item->setCategory(KStatusNotifierItem::ApplicationStatus);
    m_item->setStatus(KStatusNotifierItem::Active);
    m_item->setTitle(i18n("Ktelly"));
    m_item->setStandardActionsEnabled(false);
    m_item->setContextMenu(m_menu);

    connect(m_item, &KStatusNotifierItem::activateRequested, this, [this] {
        if (m_window && m_window->isVisible())
            m_window->hide();
        else
            showWindow();
    });
    // Middle click stops sharing.
    connect(m_item, &KStatusNotifierItem::secondaryActivateRequested, m_backend, &Backend::stop);

    connect(m_backend, &Backend::devicesChanged, this, &Tray::rebuild);
    connect(m_backend, &Backend::searchingChanged, this, &Tray::rebuild);
    connect(m_backend, &Backend::stateChanged, this, &Tray::rebuild);
    connect(m_backend, &Backend::rememberChoiceChanged, this, &Tray::rebuild);
    connect(m_backend, &Backend::notify, this, [this](const QString &title, const QString &text) {
        if (!m_window || !m_window->isVisible())
            m_item->showMessage(title, text, QStringLiteral("video-display"));
    });
    rebuild();
}

void Tray::setWindow(QWindow *window)
{
    m_window = window;
}

void Tray::showWindow()
{
    if (!m_window)
        return;
    m_window->show();
    m_window->raise();
    m_window->requestActivate();
}

void Tray::updateIcon()
{
    const bool casting = m_backend->state() == QLatin1String("casting");
    // The installed icon follows the panel colors; the built in copy is for running from the build folder.
    const QString trayIcon = QStringLiteral("io.github.ktelly-symbolic");
    if (QIcon::hasThemeIcon(trayIcon)) {
        m_item->setIconByName(trayIcon);
    } else {
        m_item->setIconByPixmap(QIcon(QStringLiteral(":/qt/qml/io/github/ktelly/icons/io.github.ktelly-symbolic.svg")));
    }
    m_item->setOverlayIconByName(casting ? QStringLiteral("media-playback-start") : QString());
    m_item->setToolTip(QStringLiteral("io.github.ktelly"),
                       i18n("Ktelly"),
                       casting ? m_backend->message() : i18n("Share your screen to a TV or another display"));
}

void Tray::rebuild()
{
    updateIcon();
    m_menu->clear();
    const QString state = m_backend->state();
    const bool idle = state == QLatin1String("idle");

    if (!idle) {
        QAction *status = m_menu->addAction(QIcon::fromTheme(QStringLiteral("video-display")), m_backend->message());
        status->setEnabled(false);
        m_menu->addAction(QIcon::fromTheme(QStringLiteral("media-playback-stop")), i18n("Stop sharing"), m_backend, &Backend::stop);
        m_menu->addSeparator();
    }

    m_menu->addSection(i18nc("@title:menu followed by a list of devices", "Share to"));
    if (m_backend->deviceCount() == 0) {
        QAction *none = m_menu->addAction(m_backend->searching() ? i18n("Looking for devices...") : i18n("No devices found yet"));
        none->setEnabled(false);
    }
    for (int i = 0; i < m_backend->deviceCount(); ++i) {
        const Device d = m_backend->device(i);
        QString label = d.name;
        if (!m_backend->isOnline(i) && !m_backend->searching())
            label = i18nc("@action:inmenu a device that did not answer the last search", "%1 (not seen)", d.name);
        QAction *a = m_menu->addAction(QIcon::fromTheme(d.icon), label);
        a->setToolTip(d.address);
        a->setEnabled(idle);
        connect(a, &QAction::triggered, m_backend, [this, i] {
            m_backend->cast(i);
        });
    }

    m_menu->addSeparator();
    QAction *search = m_menu->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")),
                                        m_backend->searching() ? i18n("Searching...") : i18n("Search for devices"),
                                        m_backend,
                                        &Backend::search);
    search->setEnabled(!m_backend->searching());

    QAction *remember = m_menu->addAction(i18n("Remember what I share"));
    remember->setCheckable(true);
    remember->setChecked(m_backend->rememberChoice());
    remember->setToolTip(i18n("Skip the screen picker next time and share the same screen or window"));
    connect(remember, &QAction::toggled, m_backend, &Backend::setRememberChoice);

    m_menu->addSeparator();
    m_menu->addAction(QIcon::fromTheme(QStringLiteral("window")), i18n("Open Ktelly"), this, &Tray::showWindow);
    m_menu->addAction(QIcon::fromTheme(QStringLiteral("application-exit")), i18n("Quit"), qApp, [this] {
        m_backend->stop();
        qApp->quit();
    });
}
