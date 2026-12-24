#pragma once

#include <QObject>
#include <QMargins>
#include <QRect>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QVariantMap>

#include <memory>

class QSettings;
class QWindow;

enum class PersistedWindowState {
    Windowed,
    Maximized,
    FullScreen,
};

struct PersistedWindowGeometry {
    bool valid = false;
    QRect normalGeometry;
    QString screenName;
    QRect screenAvailableGeometry;
    PersistedWindowState state = PersistedWindowState::Windowed;
};

struct WindowScreenGeometry {
    QString name;
    QRect availableGeometry;
};

class WindowGeometryPersistence final : public QObject
{
    Q_OBJECT

public:
    explicit WindowGeometryPersistence(QWindow *window,
                                       const QString &settingsFile = {},
                                       QObject *parent = nullptr);
    ~WindowGeometryPersistence() override;

    bool restore();
    bool restoreDeferred();
    void showRestored();
    void save();

    Q_INVOKABLE int systemResizeBorderPixels(QWindow *window) const;
    Q_INVOKABLE QVariantMap dialogSize(const QString &key) const;
    Q_INVOKABLE bool saveDialogSize(const QString &key, qreal width, qreal height);

    static PersistedWindowGeometry read(QSettings &settings);
    static void write(QSettings &settings,
                      const PersistedWindowGeometry &geometry);
    static QRect resolvedNormalGeometry(
        const PersistedWindowGeometry &stored,
        const QList<WindowScreenGeometry> &screens,
        const QString &primaryScreenName,
        const QSize &minimumSize = QSize(320, 240),
        const QMargins &frameMargins = {});

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    bool restoreImpl(bool deferShow);
    void applyRestoredWindowState();
    void applyNormalGeometryWithCurrentFrame();
    void scheduleRestoreStabilization();
    void rememberWindowedGeometry();
    QSize minimumRestoreSize() const;
    PersistedWindowState currentPersistentState() const;

    QWindow *m_window = nullptr;
    std::unique_ptr<QSettings> m_settings;
    QRect m_normalGeometry;
    PersistedWindowState m_lastNonMinimizedState =
        PersistedWindowState::Windowed;
    bool m_restoring = false;
    QTimer m_saveTimer;
};
