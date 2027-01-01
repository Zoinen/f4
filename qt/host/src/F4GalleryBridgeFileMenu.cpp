#include "F4GalleryBridge.h"

#include <QGuiApplication>
#include <QMouseEvent>
#include <QQuickWindow>
#include <QStyleHints>
#include <QTimer>

namespace {
// Match the terminal gesture in internal/panel/file_context_menu_hold.go.
constexpr int indicatorDelay = 150;
constexpr int holdDuration = 700;
constexpr int progressInterval = 16;
}

// Observe the same window events as native drag without taking the grab.
// Gallery owns the initial toggle and all ordinary drag selection.
void F4GalleryBridge::observeFileMenuHold(QObject *window, QEvent *event)
{
    if (!m_fileMenuTarget.isEmpty()) {
        switch (event->type()) {
        case QEvent::MouseMove: {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->buttons() != Qt::RightButton
                || (mouse->position() - m_fileMenuPress).manhattanLength()
                    >= QGuiApplication::styleHints()->startDragDistance())
                cancelFileMenuHold();
            break;
        }
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::MouseButtonRelease:
        case QEvent::WindowDeactivate:
        case QEvent::Hide:
        case QEvent::Wheel:
        case QEvent::KeyPress:
        case QEvent::DragEnter:
            cancelFileMenuHold();
            break;
        default:
            break;
        }
    }
    if (event->type() != QEvent::MouseButtonPress || m_nativeDragActive)
        return;
    const auto *mouse = static_cast<QMouseEvent *>(event);
    if (mouse->button() != Qt::RightButton || mouse->buttons() != Qt::RightButton)
        return;
    int side;
    const auto target = dragHit(window, mouse->position(), &side);
    if (target.value("entryId").toString().isEmpty() || target.value("name") == "..")
        return;

    if (!m_fileMenuTimer) {
        m_fileMenuTimer = new QTimer(this);
        m_fileMenuTimer->setSingleShot(true);
        m_fileMenuTimer->setTimerType(Qt::PreciseTimer);
        connect(m_fileMenuTimer, &QTimer::timeout, this, &F4GalleryBridge::advanceFileMenuHold);
    }
    m_fileMenuPanel = m_dragPanels[side];
    m_fileMenuTarget = target;
    m_fileMenuPress = mouse->position();
    const auto &state = m_panelSessions.catalog(side);
    m_fileMenuSelectionRevision = state.selectionRevision;
    m_fileMenuWasSelected = state.selectedEntryIds.contains(target.value("entryId").toString());
    m_fileMenuSingleItem = pointerTargetsSingleItem(m_fileMenuWasSelected, mouse->modifiers());
    m_fileMenuElapsed.start();
    m_fileMenuTimer->start(indicatorDelay);
}

void F4GalleryBridge::cancelFileMenuHold()
{
    m_fileMenuTimer->stop();
    const int side = m_fileMenuTarget.value("side").toInt();
    m_fileMenuTarget.clear();
    m_fileMenuPanel.clear();
    emit fileMenuProgress(side, {}, -1);
}

void F4GalleryBridge::advanceFileMenuHold()
{
    const int side = m_fileMenuTarget.value("side").toInt();
    const auto panel = m_fileMenuPanel;
    const auto &state = m_panelSessions.catalog(side);
    // Only Gallery's initial toggle may change the selection during a hold.
    if (!panel || !panel->window() || panel != m_dragPanels[side]
        || state.loading || state.panelId != m_fileMenuTarget.value("panelId").toString()
        || state.catalogRevision != m_fileMenuTarget.value("catalogRevision").toULongLong()
        || state.selectionRevision - m_fileMenuSelectionRevision > 1
        || !panel->isVisible() || !panel->isEnabled() || !panel->property("dropInputEnabled").toBool()) {
        cancelFileMenuHold();
        return;
    }
    const auto elapsed = m_fileMenuElapsed.elapsed();
    if (elapsed < holdDuration) {
        m_fileMenuTimer->start(qMin(progressInterval, int(holdDuration - elapsed)));
        // Start with an empty ring when the indicator first appears.
        const qreal progress = qreal(elapsed - indicatorDelay) / (holdDuration - indicatorDelay);
        emit fileMenuProgress(side, m_fileMenuPress, progress);
        return;
    }

    // Re-hit-test after scrolling, layout changes or catalog replacement.
    int hitSide;
    auto action = dragHit(panel->window(), m_fileMenuPress, &hitSide);
    if (hitSide != side || action != m_fileMenuTarget) {
        cancelFileMenuHold();
        return;
    }
    action.insert("action", "panel.fileContextMenu");
    action.insert("selectionRevision", state.selectionRevision);
    action.insert("selectedBeforePress", m_fileMenuWasSelected);
    action.insert("singleItem", m_fileMenuSingleItem);
    action.insert("sceneX", qRound(m_fileMenuPress.x()));
    action.insert("sceneY", qRound(m_fileMenuPress.y()));
    cancelFileMenuHold();
    if (!panel)
        return;
    // A desktop popup may receive the release instead of Gallery.
    QMetaObject::invokeMethod(panel.data(), "endNativeDragPointer");
    emit uiActionRequested(action);
}
