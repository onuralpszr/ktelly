#include "tray.h"
#include "backend.h"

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
    m_item->setTitle(QStringLiteral("Ktelly"));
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
    m_item->setIconByName(QStringLiteral("video-display"));
    m_item->setOverlayIconByName(casting ? QStringLiteral("media-playback-start") : QString());
    m_item->setToolTip(QStringLiteral("video-display"), QStringLiteral("Ktelly"),
                       casting ? m_backend->message() : QStringLiteral("Share your screen to a TV or another display"));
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
        m_menu->addAction(QIcon::fromTheme(QStringLiteral("media-playback-stop")), QStringLiteral("Stop sharing"),
                          m_backend, &Backend::stop);
        m_menu->addSeparator();
    }

    m_menu->addSection(QStringLiteral("Share to"));
    if (m_backend->deviceCount() == 0) {
        QAction *none = m_menu->addAction(m_backend->searching() ? QStringLiteral("Looking for devices...")
                                                                 : QStringLiteral("No devices found yet"));
        none->setEnabled(false);
    }
    for (int i = 0; i < m_backend->deviceCount(); ++i) {
        const Device d = m_backend->device(i);
        QString label = d.name;
        if (!m_backend->isOnline(i) && !m_backend->searching())
            label += QStringLiteral(" (not seen)");
        QAction *a = m_menu->addAction(QIcon::fromTheme(d.icon), label);
        a->setToolTip(d.address);
        a->setEnabled(idle);
        connect(a, &QAction::triggered, m_backend, [this, i] { m_backend->cast(i); });
    }

    m_menu->addSeparator();
    QAction *search = m_menu->addAction(QIcon::fromTheme(QStringLiteral("view-refresh")),
                                        m_backend->searching() ? QStringLiteral("Searching...") : QStringLiteral("Search for devices"),
                                        m_backend, &Backend::search);
    search->setEnabled(!m_backend->searching());

    QAction *remember = m_menu->addAction(QStringLiteral("Remember what I share"));
    remember->setCheckable(true);
    remember->setChecked(m_backend->rememberChoice());
    remember->setToolTip(QStringLiteral("Skip the screen picker next time and share the same screen or window"));
    connect(remember, &QAction::toggled, m_backend, &Backend::setRememberChoice);

    m_menu->addSeparator();
    m_menu->addAction(QIcon::fromTheme(QStringLiteral("window")), QStringLiteral("Open Ktelly"), this, &Tray::showWindow);
    m_menu->addAction(QIcon::fromTheme(QStringLiteral("application-exit")), QStringLiteral("Quit"), qApp, [this] {
        m_backend->stop();
        qApp->quit();
    });
}
