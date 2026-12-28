#include "F4IconProvider.h"
#include "LocalPopupKey.h"
#include <QKeySequence>
#include "WindowGeometryPersistence.h"
#include <QSGRendererInterface>
#include <rhi/qshader.h>
#include "PointerRowAnchor.h"
#include "DummyQWK.h"
#include "F4PanelPreferences.h"
#include "F4TextRenderingPolicy.h"
#include "TestExtUiStateController.h"
#include "F4QuickViewPreferences.h"
#include "../../../third_party/ZoinGallery/ViewerWheelArea.h"
#include <ZoinGallery/GalleryPreferences.h>
#include <ZoinGallery/GalleryRuntime.h>
#include <ZoinGallery/GallerySession.h>
#include <ZoinGallery/PixelGrid.h>

#include <QCoreApplication>
#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QImage>
#include <QLineF>
#include <QMetaProperty>
#include <QPainter>
#include <QPdfWriter>
#include <QPointF>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickTextDocument>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextFragment>
#include <QQuickStyle>
#include <QQuickWindow>
#include "DocumentIconCheck.h"
#include <QScopeGuard>
#include <QScreen>
#include <QSet>
#include <QSettings>
#include <QStyleHints>
#include <QSurfaceFormat>
#include <QStringList>
#include <QSvgRenderer>
#include <QUrl>
#include <QUrlQuery>
#include <QVariantList>
#include <QVariantMap>
#include <QWheelEvent>
#if defined(F4_QT_HAS_MULTIMEDIA_QML)
#include <QVideoFrame>
#include <QVideoSink>
#endif
#include <QtQml>
#include <QtTest>

#include <cmath>
#include <algorithm>

namespace
{
class TestGrid : public QQuickItem
{
    Q_OBJECT
    Q_PROPERTY(QObject *controller READ controller WRITE setController)
    Q_PROPERTY(QString fontFamily READ fontFamily WRITE setFontFamily)
    Q_PROPERTY(int fontPixelSize READ fontPixelSize WRITE setFontPixelSize)
    Q_PROPERTY(qreal cellWidth READ cellWidth CONSTANT)
    Q_PROPERTY(qreal cellHeight READ cellHeight CONSTANT)
    Q_PROPERTY(bool pointerInputEnabled READ pointerInputEnabled
               WRITE setPointerInputEnabled)
    Q_PROPERTY(bool inputMethodForwardingEnabled READ inputMethodForwardingEnabled
               WRITE setInputMethodForwardingEnabled)
    Q_PROPERTY(bool terminalInputEnabled READ terminalInputEnabled
               WRITE setTerminalInputEnabled)
    Q_PROPERTY(bool renderingEnabled READ renderingEnabled
               WRITE setRenderingEnabled)
    Q_PROPERTY(bool panelClipboardPasteEnabled MEMBER m_panelClipboardPasteEnabled)

public:
    Q_INVOKABLE QPoint pointerScreenPosition() const { return QCursor::pos(); }
    Q_INVOKABLE bool pointerEventIsCurrent(QQuickItem *item, qreal x, qreal y) {
        return F4PointerRowAnchor::eventIsCurrent(item, x, y);
    }
    Q_INVOKABLE bool preservePointerRowOffset(QQuickItem *row, qreal previousSceneY) {
        return F4PointerRowAnchor::preserve(window(), row, previousSceneY);
    }

    using QQuickItem::QQuickItem;

    QObject *controller() const { return m_controller; }
    void setController(QObject *controller) { m_controller = controller; }
    QString fontFamily() const { return m_fontFamily; }
    void setFontFamily(const QString &family) { m_fontFamily = family; }
    int fontPixelSize() const { return m_fontPixelSize; }
    void setFontPixelSize(int size) { m_fontPixelSize = size; }
    qreal cellWidth() const { return 8.0; }
    qreal cellHeight() const { return 20.0; }
    bool pointerInputEnabled() const { return m_pointerInputEnabled; }
    void setPointerInputEnabled(bool enabled) { m_pointerInputEnabled = enabled; }
    bool inputMethodForwardingEnabled() const
    {
        return m_inputMethodForwardingEnabled;
    }
    void setInputMethodForwardingEnabled(bool enabled)
    {
        m_inputMethodForwardingEnabled = enabled;
    }
    bool terminalInputEnabled() const { return m_terminalInputEnabled; }
    void setTerminalInputEnabled(bool enabled) { m_terminalInputEnabled = enabled; }
    bool renderingEnabled() const { return m_renderingEnabled; }
    void setRenderingEnabled(bool enabled) { m_renderingEnabled = enabled; }

    Q_INVOKABLE void sendQtKey(int, const QString &, bool, int) {}
    Q_SIGNAL void sendQtKeyEvent(int key, const QString &text, bool down, int modifiers,
                                 quint32 scanCode, bool autoRepeat);
    Q_INVOKABLE void sendClipboardPaste() {}
    Q_INVOKABLE void sendQtText(const QString &) {}
    QList<int> receivedKeys;

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        receivedKeys.append(event->key());
        event->accept();
    }

signals:
    void keyboardActivity();

private:
    QObject *m_controller = nullptr;
    QString m_fontFamily;
    int m_fontPixelSize = 13;
    bool m_pointerInputEnabled = false;
    bool m_inputMethodForwardingEnabled = false;
    bool m_terminalInputEnabled = true;
    bool m_renderingEnabled = true;
    bool m_panelClipboardPasteEnabled = false;
};

class TestShell final : public TestExtUiStateController
{
    Q_OBJECT
    Q_PROPERTY(int initialCols READ initialCols CONSTANT)
    Q_PROPERTY(int initialRows READ initialRows CONSTANT)

public:
    int initialCols() const { return 110; }
    int initialRows() const { return 34; }

    void setScene(const QVariantMap &scene)
    {
        applyScene(scene);
    }
    void setCommandLine(const QVariantMap &commandLine)
    {
        applyCommandLine(commandLine);
    }
    void clearActions()
    {
        actions.clear();
        standaloneViewportActions.clear();
    }
    void clearKeyEvents() { keyEvents.clear(); }
    void activatePanel(int side, qulonglong revision)
    {
        emit panelActivationChanged(side, revision);
    }
    void deliverMessage(const QVariantMap &message)
    {
        emit messageReceived(message);
    }
    void deliverCompactPresentation(const QVariantMap &patch)
    {
        emit compactPresentationChanged(patch);
    }
    void deliverCommandMenuStates(const QVariantList &states)
    {
        emit commandMenuStatesChanged(states);
    }
    void setCommandMenus(const QVariantList &menus)
    {
        if (menus == overlayState()->commandMenus())
            return;
        applyCommandMenus(menus);
    }

    Q_INVOKABLE void sendUiAction(const QVariantMap &action)
    {
        // Standalone document geometry is negotiated as soon as the persistent
        // document surface has been measured, even while these tests are
        // showing panels or Quick View.  Keep that session protocol traffic
        // observable without mixing it into assertions about the one user
        // interaction each Quick View test sends.
        if (action.value(QStringLiteral("target")).toString()
                    == QStringLiteral("app")
            && action.value(QStringLiteral("action")).toString()
                    == QStringLiteral("document.viewport")
            && action.value(QStringLiteral("scope")).toString()
                    == QStringLiteral("standalone")) {
            standaloneViewportActions.append(action);
            emit uiActionSent(action);
            return;
        }
        actions.append(action);
        emit uiActionSent(action);
    }
    int quitRequests = 0;
    Q_INVOKABLE void sendQuit() { ++quitRequests; }
    Q_INVOKABLE void sendLocalPopupKey(QObject *window, int key, int modifiers)
    {
        dispatchLocalPopupKey(window, key, modifiers);
    }
    Q_INVOKABLE void sendKey(int vk, int ch, bool down, int mods)
    {
        keyEvents.append({
            {QStringLiteral("vk"), vk},
            {QStringLiteral("char"), ch},
            {QStringLiteral("down"), down},
            {QStringLiteral("mods"), mods},
        });
    }

    QVector<QVariantMap> actions;
    QVector<QVariantMap> standaloneViewportActions;
    QVector<QVariantMap> keyEvents;

signals:
    void uiActionSent(const QVariantMap &action);

};

class TestGallery final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QObject *settings MEMBER preferences CONSTANT)
    Q_PROPERTY(bool videoPlaybackAvailable READ videoPlaybackAvailable
               NOTIFY viewerChanged)
    Q_PROPERTY(QObject *panelPreferences READ panelPreferences CONSTANT)
    Q_PROPERTY(QObject *viewerSession READ viewerSession NOTIFY viewerChanged)
    Q_PROPERTY(bool viewerVisible READ viewerVisible NOTIFY viewerChanged)
    Q_PROPERTY(bool viewerMounted READ viewerMounted NOTIFY viewerChanged)
    Q_PROPERTY(int viewerState MEMBER presentationState NOTIFY viewerChanged)
    Q_PROPERTY(int quickViewSide MEMBER destinationSide NOTIFY viewerChanged)
    Q_PROPERTY(QVariantMap quickView MEMBER quickView NOTIFY viewerChanged)
    Q_PROPERTY(int viewerSide READ viewerSide NOTIFY viewerChanged)
    Q_PROPERTY(QUrl panelComponentUrl READ panelComponentUrl NOTIFY viewerChanged)
    Q_PROPERTY(QUrl viewerComponentUrl READ viewerComponentUrl NOTIFY viewerChanged)

public:
    explicit TestGallery(bool available = false) : m_available(available) {}
    QObject *preferences = nullptr;

    bool available() const { return m_available; }
    bool videoPlaybackAvailable() const { return videoAvailable; }
    bool videoAvailable = false;
    void setVideoPlaybackAvailable(bool value)
    {
        if (videoAvailable == value)
            return;
        videoAvailable = value;
        emit viewerChanged();
    }
    QObject *panelPreferences() { return &m_panelPreferences; }
    QObject *viewerSession() const { return m_viewerSession; }
    bool viewerVisible() const { return m_viewerUrl.isValid() && presentationState != 1; }
    bool viewerMounted() const { return m_viewerUrl.isValid(); }
    int presentationState = 3;
    int destinationSide = -1;
    QVariantMap quickView;
    Q_INVOKABLE void expandQuickView() { presentationState = 2; emit viewerChanged(); }
    Q_INVOKABLE void collapseQuickView() { presentationState = 4; emit viewerChanged(); }
    Q_INVOKABLE void settleViewer() { presentationState = presentationState == 4 ? 1 : 3; emit viewerChanged(); }
    Q_INVOKABLE void requestActivate(int side) { quickView["active"] = side == destinationSide; emit viewerChanged(); }
    QUrl viewerComponentUrl() const { return m_viewerUrl; }
    void showViewer(const QUrl &url, QObject *session = nullptr)
    {
        m_viewerSession = session;
        m_viewerUrl = url;
        emit viewerChanged();
    }
    int viewerSide() const { return destinationSide < 0 ? 0 : 1 - destinationSide; }
    QUrl emptyUrl() const { return {}; }
    QUrl panelComponentUrl() const
    {
        if (m_panelUrl.isValid())
            return m_panelUrl;
        return m_available
            ? QUrl(QStringLiteral("qrc:/F4QtHost/tests/TestGalleryPanel.qml"))
            : QUrl{};
    }

    void showPanel(const QUrl &url, QObject *session) { m_panelUrl = url; m_panelSession = session; emit viewerChanged(); }
    Q_INVOKABLE QObject *sessionForSide(int) const { return m_panelSession; }
    Q_INVOKABLE QObject *sessionForPanel(const QString &, int) const { return m_panelSession; }
    Q_INVOKABLE void reportMetadataVisibleRange(int, int, int, qulonglong) {}
    Q_INVOKABLE void requestGalleryColumnWidths(int side, const QVariantList &columns) { emit columnWidthsRequested(side, columns); }
    Q_INVOKABLE void closeViewer() {}
    Q_INVOKABLE bool setPanelThumbnailsEnabled(int side, bool enabled)
    {
        return m_panelPreferences.setThumbnailsEnabled(side, enabled);
    }

signals:
    void viewerChanged();
    void requestOpen(int side, const QString &entryId, int index, bool isImage,
                     qulonglong catalogRevision, bool autoRepeat);
    void columnWidthsRequested(int side, const QVariantList &columns);

private:
    bool m_available = false;
    F4PanelPreferences m_panelPreferences;
    QUrl m_viewerUrl;
    QUrl m_panelUrl;
    QPointer<QObject> m_panelSession;
    QPointer<QObject> m_viewerSession;
};

#if defined(F4_QT_HAS_MULTIMEDIA_QML)
class TestVideoPlaybackController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVideoSink *videoSink READ videoSink CONSTANT)
    Q_PROPERTY(QString state MEMBER state NOTIFY changed)
    Q_PROPERTY(QString error MEMBER error NOTIFY changed)
    Q_PROPERTY(qint64 resumePosition MEMBER resumePosition NOTIFY changed)
    Q_PROPERTY(qint64 position MEMBER position NOTIFY changed)
    Q_PROPERTY(qint64 duration MEMBER duration NOTIFY changed)
    Q_PROPERTY(bool playing MEMBER playing NOTIFY changed)
    Q_PROPERTY(bool looping MEMBER looping NOTIFY changed)
    Q_PROPERTY(bool muted MEMBER muted NOTIFY changed)
    Q_PROPERTY(qreal volume MEMBER volume NOTIFY changed)
    Q_PROPERTY(QVariantList audioTracks MEMBER audioTracks NOTIFY changed)
    Q_PROPERTY(QVariantList subtitleTracks MEMBER subtitleTracks NOTIFY changed)
    Q_PROPERTY(int activeAudioTrack MEMBER activeAudioTrack NOTIFY changed)
    Q_PROPERTY(int activeSubtitleTrack MEMBER activeSubtitleTrack NOTIFY changed)
    Q_PROPERTY(QString audioLanguage MEMBER audioLanguage NOTIFY changed)
    Q_PROPERTY(QString subtitleLanguage MEMBER subtitleLanguage NOTIFY changed)
    Q_PROPERTY(QString subtitleText MEMBER subtitleText NOTIFY changed)
    Q_PROPERTY(bool arrowKeysSeek MEMBER arrowKeysSeek NOTIFY changed)
    Q_PROPERTY(int subtitleOffsetPercent MEMBER subtitleOffsetPercent NOTIFY subtitleOffsetPercentChanged)

public:
    explicit TestVideoPlaybackController(QObject *parent = nullptr)
        : QObject(parent), m_videoSink(new QVideoSink(this)) {}

    QVideoSink *videoSink() const { return m_videoSink; }
    Q_INVOKABLE void playPause() { ++playPauseCalls; emit changed(); }
    Q_INVOKABLE void resume() { position = resumePosition; resumePosition = 0; playing = true; emit changed(); }
    Q_INVOKABLE void seekTo(qint64 value) { position = value; emit changed(); }
    Q_INVOKABLE void seekBy(qint64 delta) { seekTo(qBound(qint64(0), position + delta, duration)); }
    Q_INVOKABLE void toggleLoop() { looping = !looping; emit changed(); }
    Q_INVOKABLE void toggleMute() { muted = !muted; emit changed(); }
    Q_INVOKABLE void selectAudioTrack(int index) { activeAudioTrack = index; emit changed(); }
    Q_INVOKABLE void selectSubtitleTrack(int index) {
        activeSubtitleTrack = index;
        if (index < 0)
            subtitleText.clear();
        emit changed();
    }
    Q_INVOKABLE void adjustVolume(qreal delta)
    {
        volume = qBound(qreal(0), volume + delta, qreal(1));
        emit changed();
    }

    QString state = QStringLiteral("failed");
    QString error = QStringLiteral("Unsupported video codec");
    qint64 resumePosition = 0;
    qint64 position = 6500;
    qint64 duration = 18000;
    bool playing = false;
    bool looping = false;
    bool muted = true;
    bool arrowKeysSeek = false;
    qreal volume = 0.5;
    int playPauseCalls = 0;
    QVariantList audioTracks;
    QVariantList subtitleTracks;
    int activeAudioTrack = 0;
    int activeSubtitleTrack = -1;
    QString audioLanguage;
    QString subtitleLanguage;
    QString subtitleText;
    int subtitleOffsetPercent = 0;

signals:
    void changed();
    void subtitleOffsetPercentChanged();

private:
    QVideoSink *m_videoSink = nullptr;
};
#endif

class TestIcons final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(qulonglong revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY iconSetChanged)
    Q_PROPERTY(bool system READ system NOTIFY iconSetChanged)
    Q_PROPERTY(bool fileIconsAreFullColor READ fileIconsAreFullColor
               NOTIFY iconSetChanged)

public:
    qulonglong revision() const { return m_revision; }
    QString name() const { return m_name; }
    void setName(const QString &name)
    {
        const QString normalized = F4IconSet::normalizedSetName(name);
        if (m_name == normalized)
            return;
        m_name = normalized;
        ++m_revision;
        emit iconSetChanged();
        emit revisionChanged();
    }
    bool system() const { return m_name == QStringLiteral("system"); }
    bool fileIconsAreFullColor() const { return m_name != QStringLiteral("lucide"); }

    Q_INVOKABLE QUrl iconSource(const QString &name, int, qreal) const
    {
        return QUrl(QStringLiteral("qrc:/F4QtHost/icons/lucide/%1.svg")
                        .arg(name));
    }
    Q_INVOKABLE QUrl rasterizedLucideSource(const QString &name,
                                            int logicalSize,
                                            qreal devicePixelRatio,
                                            const QColor &tint) const
    {
        QUrl source(QStringLiteral("qrc:/F4QtHost/icons/%1/%2.svg")
                        .arg(name == "android-logo" || name == "apple-logo" ? "streamline" : "lucide", name));
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("size"),
                           QString::number(logicalSize));
        query.addQueryItem(QStringLiteral("dpr"),
                           QString::number(devicePixelRatio, 'g', 12));
        query.addQueryItem(QStringLiteral("color"),
                           tint.name(QColor::HexArgb));
        source.setQuery(query);
        return source;
    }
    Q_INVOKABLE QVariantMap resolveFileStyle(QVariantMap style, const QVariantMap &context,
                                             int size, qreal dpr, qulonglong mtime, bool deferred) const
    {
        if (style.isEmpty())
            return {};
        F4IconSet icons;
        icons.setName(m_name);
        return icons.resolveFileStyle(style, context, size, dpr, mtime, deferred);
    }
    Q_INVOKABLE QUrl fileIconSource(const QString &, const QString &, bool,
                                    int, qreal, qlonglong) const
    {
        return {};
    }

signals:
    void iconSetChanged();
    void revisionChanged();

private:
    QString m_name = QStringLiteral("lucide");
    qulonglong m_revision = 1;
};

class TestThemePersistence final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString themeFilePath READ themeFilePath CONSTANT)

public:
    QString themeFilePath() const
    {
        return QStringLiteral("test-gui_theme.ini");
    }

    Q_INVOKABLE QVariantMap loadTheme() const { return m_theme; }
    Q_INVOKABLE bool saveTheme(const QVariantMap &theme)
    {
        m_theme = theme;
        return true;
    }
    Q_INVOKABLE bool resetTheme()
    {
        ++m_resetCalls;
        m_theme.clear();
        return true;
    }

    void setTheme(const QVariantMap &theme) { m_theme = theme; }
    QVariantMap theme() const { return m_theme; }
    int resetCalls() const { return m_resetCalls; }

private:
    QVariantMap m_theme;
    int m_resetCalls = 0;
};

QVariantList fileEntries(int count)
{
    QVariantList result;
    for (int index = 0; index < count; ++index) {
        result.append(QVariantMap{
            {QStringLiteral("index"), index},
            {QStringLiteral("entryId"), QStringLiteral("entry-%1").arg(index)},
            {QStringLiteral("name"), QStringLiteral("file-%1.txt").arg(index)},
            {QStringLiteral("displayBaseName"),
             QStringLiteral("file-%1").arg(index)},
            {QStringLiteral("displayExtension"), QStringLiteral("txt")},
            {QStringLiteral("sizeText"), QStringLiteral("1 KB")},
            {QStringLiteral("mode"), QStringLiteral("-rw-r--r--")},
        });
    }
    return result;
}

QVariantMap panel(int side, bool active)
{
    return {
        {QStringLiteral("id"), QStringLiteral("panel-%1").arg(side)},
        {QStringLiteral("side"), side},
        {QStringLiteral("active"), active},
        {QStringLiteral("path"), QStringLiteral("/tmp/side-%1").arg(side)},
        {QStringLiteral("title"), QStringLiteral("side-%1").arg(side)},
        {QStringLiteral("showFileInfo"), true},
        {QStringLiteral("viewModeName"), QStringLiteral("detailed")},
        {QStringLiteral("presentation"), QStringLiteral("list")},
        {QStringLiteral("sourceKind"), QStringLiteral("local")},
        {QStringLiteral("previewCapable"), true},
        {QStringLiteral("cursor"), 0},
        {QStringLiteral("top"), 0},
        {QStringLiteral("catalogRevision"), 1},
        {QStringLiteral("selectionRevision"), 1},
        {QStringLiteral("highlightRevision"), 1},
        {QStringLiteral("entries"), fileEntries(120)},
        {QStringLiteral("columns"), QVariantList{}},
    };
}

QVariantList visualRows(int firstRow, int count)
{
    QVariantList rows;
    for (int index = 0; index < count; ++index) {
        const int row = firstRow + index;
        rows.append(QVariantMap{
            {QStringLiteral("visualRow"), row},
            {QStringLiteral("text"), QStringLiteral("preview row %1").arg(row)},
        });
    }
    return rows;
}

QVariantMap quickView(int side, bool active, const QString &contentKey,
                      int firstRow, int viewportStart, int generation,
                      int contentExtent = 400)
{
    const QVariantList rows = visualRows(firstRow, 90);
    const QVariantMap surface{
        {QStringLiteral("id"), QStringLiteral("quick-view-%1").arg(side)},
        {QStringLiteral("kind"), QStringLiteral("quick_view")},
        {QStringLiteral("documentKey"), contentKey},
        {QStringLiteral("scrollAction"), QStringLiteral("quickView.scroll")},
        {QStringLiteral("scrollUnit"), QStringLiteral("rows")},
        {QStringLiteral("rows"), rows.mid(qMax(0, viewportStart - firstRow), 24)},
        {QStringLiteral("windowRows"), rows},
        {QStringLiteral("windowStart"), firstRow},
        {QStringLiteral("windowEnd"), firstRow + rows.size()},
        {QStringLiteral("viewportStart"), viewportStart},
        {QStringLiteral("viewportSpan"), 24},
        {QStringLiteral("viewportRow"), qMax(0, viewportStart - firstRow)},
        {QStringLiteral("contentExtent"), contentExtent},
        {QStringLiteral("contentExtentKnown"), true},
        {QStringLiteral("windowGeneration"), generation},
    };
    return {
        {QStringLiteral("id"), QStringLiteral("quick-view-%1").arg(side)},
        {QStringLiteral("kind"), QStringLiteral("quickViewPanel")},
        {QStringLiteral("side"), side},
        {QStringLiteral("sourceSide"), 1 - side},
        {QStringLiteral("active"), active},
        {QStringLiteral("title"), QStringLiteral("Quick View")},
        {QStringLiteral("bottomHint"), QStringLiteral("F2 Wrap")},
        {QStringLiteral("contentKey"), contentKey},
        {QStringLiteral("name"), QStringLiteral("selected.txt")},
        {QStringLiteral("sizeText"), QStringLiteral("Size: 16 KB")},
        {QStringLiteral("previewKind"), QStringLiteral("text")},
        {QStringLiteral("headerRows"), QVariantList{
             QVariantMap{{QStringLiteral("text"), QStringLiteral("selected.txt")}},
             QVariantMap{{QStringLiteral("text"), QStringLiteral("Size: 16 KB")}},
         }},
        {QStringLiteral("surface"), surface},
    };
}

QVariantMap quickTextView(const QString &key)
{
    QVariantMap preview = quickView(0, false, key, 0, 0, 1);
    preview["name"] = "settings.json";
    preview["sizeText"] = "16 KB";
    QVariantMap surface = preview["surface"].toMap();
    surface["mode"] = "text";
    QVariantList rows = surface["windowRows"].toList();
    for (int i = 0; i < rows.size(); ++i) {
        QVariantMap row = rows.at(i).toMap();
        row["offset"] = i;
        row["logicalLine"] = i / 2;
        row["text"] = QStringLiteral("    \"setting_%1\": \"alpha beta gamma\",").arg(i);
        rows[i] = row;
    }
    surface["windowRows"] = rows;
    surface["rows"] = rows.mid(0, 24);
    preview["surface"] = surface;
    return preview;
}

QVariantMap shellScene(const QVariantList &quickViews = {}, int activeSide = 1)
{
    return {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("presentation"), QStringLiteral("qml")},
        {QStringLiteral("workspaceTabs"), QVariantMap{
             {QStringLiteral("newTab"), QVariantMap{}},
             {QStringLiteral("counter"), QVariantMap{}},
         }},
        {QStringLiteral("keyBar"), QVariantMap{
             {QStringLiteral("items"), QVariantList{}},
         }},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("id"), QStringLiteral("shell")},
             {QStringLiteral("terminalActive"), false},
             {QStringLiteral("showPanels"), true},
             {QStringLiteral("showLeftPanel"), true},
             {QStringLiteral("showRightPanel"), true},
             {QStringLiteral("activePanel"), activeSide},
             {QStringLiteral("panels"), QVariantList{
                  panel(0, activeSide == 0), panel(1, activeSide == 1),
              }},
             {QStringLiteral("quickViews"), quickViews},
             {QStringLiteral("commandLine"), QVariantMap{
                  {QStringLiteral("visible"), false},
              }},
         }},
    };
}

QVariantMap titledUserMenu(const QString &title, bool populated = false)
{
    return {
        {QStringLiteral("id"), QStringLiteral("user-menu")},
        {QStringLiteral("kind"), QStringLiteral("menu")},
        {QStringLiteral("role"), QStringLiteral("vmenu")},
        {QStringLiteral("title"), title},
        {QStringLiteral("x"), 17},
        {QStringLiteral("y"), 5},
        {QStringLiteral("w"), 50},
        {QStringLiteral("h"), populated ? 4 : 2},
        {QStringLiteral("selected"), 0},
        {QStringLiteral("top"), 0},
        {QStringLiteral("bottomHint"), QStringLiteral(" Del Ins Ctrl+F4 Ctrl+Up/Down ")},
        {QStringLiteral("items"), populated ? QVariantList{
             QVariantMap{{QStringLiteral("index"), 0},
                         {QStringLiteral("text"), QStringLiteral("Build")}},
             QVariantMap{{QStringLiteral("index"), 1},
                         {QStringLiteral("text"), QStringLiteral("Test")},
                         {QStringLiteral("shortcut"), QStringLiteral("F3")}},
         } : QVariantList{}},
    };
}

void sendPixelWheel(QQuickWindow *window, const QPoint &position, int deltaY)
{
    QWheelEvent event(position, window->mapToGlobal(position),
                      QPoint(0, deltaY), {}, Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(window, &event);
}

void sendAngleWheel(QQuickWindow *window, const QPoint &position, int deltaY)
{
    QWheelEvent event(position, window->mapToGlobal(position),
                      {}, QPoint(0, deltaY), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(window, &event);
}

qreal topVisualRow(QQuickItem *surface, QQuickItem *list)
{
    const QVariantList rows = surface->property("displayedRows").toList();
    if (rows.isEmpty())
        return 0;
    const qreal rowHeight = surface->property("rowHeight").toReal();
    const qreal raw = qMax<qreal>(0, list->property("contentY").toReal())
            / rowHeight
        - surface->property("loadedSlotStart").toInt();
    const int index = qBound(0, static_cast<int>(std::floor(raw)),
                             rows.size() - 1);
    const QVariant &row = rows.at(index);
    const qreal visualRow = row.metaType().id() == QMetaType::QVariantMap
        ? row.toMap().value(QStringLiteral("visualRow")).toReal() : row.toReal();
    return visualRow + raw - std::floor(raw);
}

QQuickItem *visualItemWithText(QQuickItem *root, const QString &text)
{
    if (!root)
        return nullptr;
    if (root->property("text").isValid()
        && root->property("text").toString() == text) {
        return root;
    }
    for (QQuickItem *child : root->childItems()) {
        if (QQuickItem *match = visualItemWithText(child, text))
            return match;
    }
    return nullptr;
}

QVariantMap keyBarModel(int count, bool alternate = false)
{
    QVariantList items;
    for (int index = 0; index < count; ++index) {
        items.append(QVariantMap{
            {QStringLiteral("key"), QStringLiteral("F%1").arg(index + 1)},
            {QStringLiteral("text"), QStringLiteral("%1 %2")
                .arg(alternate ? QStringLiteral("Edit") : QStringLiteral("Open"))
                .arg(index + 1)},
            {QStringLiteral("icon"), alternate ? QStringLiteral("pencil")
                                               : QStringLiteral("circle-play")},
            {QStringLiteral("alternatives"), QVariantList{}},
        });
    }
    return {{QStringLiteral("visible"), true},
            {QStringLiteral("modifier"), QStringLiteral("normal")},
            {QStringLiteral("items"), items}};
}

QVariantMap qmlObjectProperties(const QVariant &value)
{
    if (QObject *object = value.value<QObject *>())
    {
        QVariantMap result;
        const QMetaObject *metaObject = object->metaObject();
        for (int index = QObject::staticMetaObject.propertyCount();
             index < metaObject->propertyCount(); ++index)
        {
            const QMetaProperty property = metaObject->property(index);
            if (property.isReadable())
                result.insert(QString::fromLatin1(property.name()),
                              property.read(object));
        }
        return result;
    }
    return value.toMap();
}

QQuickItem *visualItemWithObjectNamePrefix(QQuickItem *root,
                                           const QString &prefix)
{
    if (!root)
        return nullptr;
    if (root->objectName().startsWith(prefix))
        return root;
    for (QQuickItem *child : root->childItems()) {
        if (QQuickItem *match = visualItemWithObjectNamePrefix(child, prefix))
            return match;
    }
    return nullptr;
}

QQuickItem *visualItemWithObjectName(QQuickItem *root, const QString &name)
{
    if (!root)
        return nullptr;
    if (root->objectName() == name)
        return root;
    for (QQuickItem *child : root->childItems()) {
        if (QQuickItem *match = visualItemWithObjectName(child, name))
            return match;
    }
    return nullptr;
}

QQuickItem *visualItemWithSource(QQuickItem *root, const QUrl &source)
{
    if (!root)
        return nullptr;
    if (root->property("source").isValid()
        && root->property("source").toUrl() == source) {
        return root;
    }
    for (QQuickItem *child : root->childItems()) {
        if (QQuickItem *match = visualItemWithSource(child, source))
            return match;
    }
    return nullptr;
}

QImage renderSvgReference(const QUrl &source, const QSize &physicalSize,
                          const QColor &tint, const QColor &background,
                          bool preserveAspect = false)
{
    QSvgRenderer renderer(QStringLiteral(":") + source.path());
    if (!renderer.isValid() || !physicalSize.isValid())
        return {};
    if (preserveAspect)
        renderer.setAspectRatioMode(Qt::KeepAspectRatio);

    QImage icon(physicalSize, QImage::Format_ARGB32_Premultiplied);
    icon.fill(Qt::transparent);
    QPainter iconPainter(&icon);
    renderer.render(&iconPainter,
                    QRectF(QPointF{}, QSizeF(physicalSize)));
    iconPainter.end();

    if (tint.isValid() && tint.alpha() > 0) {
        QPainter tintPainter(&icon);
        tintPainter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        tintPainter.fillRect(icon.rect(), tint);
    }

    QImage result(physicalSize, QImage::Format_ARGB32_Premultiplied);
    result.fill(background);
    QPainter resultPainter(&result);
    resultPainter.drawImage(QPoint{}, icon);
    return result;
}

QString exactImageDifference(const QImage &actualImage,
                             const QImage &expectedImage)
{
    if (actualImage.size() != expectedImage.size()) {
        return QStringLiteral("size %1x%2 != %3x%4")
            .arg(actualImage.width()).arg(actualImage.height())
            .arg(expectedImage.width()).arg(expectedImage.height());
    }
    const QImage actual = actualImage.convertToFormat(
        QImage::Format_ARGB32_Premultiplied);
    const QImage expected = expectedImage.convertToFormat(
        QImage::Format_ARGB32_Premultiplied);
    qsizetype differences = 0;
    QPoint firstDifference(-1, -1);
    for (int y = 0; y < actual.height(); ++y) {
        const auto *actualLine = reinterpret_cast<const QRgb *>(
            actual.constScanLine(y));
        const auto *expectedLine = reinterpret_cast<const QRgb *>(
            expected.constScanLine(y));
        for (int x = 0; x < actual.width(); ++x) {
            if (actualLine[x] == expectedLine[x])
                continue;
            if (firstDifference.x() < 0)
                firstDifference = QPoint(x, y);
            ++differences;
        }
    }
    if (differences == 0)
        return {};
    return QStringLiteral("%1 differing pixels; first at (%2,%3)")
        .arg(differences).arg(firstDifference.x()).arg(firstDifference.y());
}

bool imageContainsColor(const QImage &image, const QColor &color)
{
    const QImage actual = image.convertToFormat(
        QImage::Format_ARGB32_Premultiplied);
    const QRgb expected = color.rgba();
    for (int y = 0; y < actual.height(); ++y) {
        const auto *line = reinterpret_cast<const QRgb *>(
            actual.constScanLine(y));
        for (int x = 0; x < actual.width(); ++x) {
            if (line[x] == expected)
                return true;
        }
    }
    return false;
}

struct QuickViewFixture
{
    TestShell shell;
    TestGallery gallery;
    TestIcons icons;
    TestThemePersistence themePersistence;
    QTemporaryDir geometryDirectory;
    WindowGeometryPersistence dialogGeometry{nullptr, geometryDirectory.filePath("geometry.ini")};
    F4TextRenderingPolicy textRenderingPolicy;
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;

    explicit QuickViewFixture(const QVariantMap &scene,
                              bool galleryAvailable = false,
                              bool usesQwk = false,
                              QString worktreeBranch = {},
                              QString guiFontFamily = QStringLiteral("Monaco"),
                              QString systemUiFontFamily =
                                  QStringLiteral("Sans Serif"),
                              QString systemMonospaceFontFamily =
                                  QStringLiteral("monospace"))
        : gallery(galleryAvailable)
    {
        shell.setScene(scene);
        engine.addImportPath(QStringLiteral(":"));
        engine.rootContext()->setContextProperty(QStringLiteral("qtShell"),
                                                  &shell);
        engine.rootContext()->setContextProperty(QStringLiteral("qtGallery"),
                                                  &gallery);
        engine.rootContext()->setContextProperty(QStringLiteral("qtIcons"),
                                                  &icons);
        engine.rootContext()->setContextProperty(QStringLiteral("qtTheme"),
                                                  &themePersistence);
        engine.rootContext()->setContextProperty(QStringLiteral("qtDialogGeometry"), &dialogGeometry);
        engine.rootContext()->setContextProperty(
            QStringLiteral("qtTextRendering"), &textRenderingPolicy);
        engine.rootContext()->setContextProperty(
            QStringLiteral("f4GuiFontFamily"), guiFontFamily);
        engine.rootContext()->setContextProperty(
            QStringLiteral("f4SystemUiFontFamily"),
            systemUiFontFamily);
        engine.rootContext()->setContextProperty(
            QStringLiteral("f4SystemMonospaceFontFamily"),
            systemMonospaceFontFamily);
        engine.rootContext()->setContextProperty(
            QStringLiteral("f4GuiFontPixelSize"), 13);
        engine.rootContext()->setContextProperty(
            QStringLiteral("f4WorktreeBranchName"), worktreeBranch);
        if (!worktreeBranch.isEmpty()) {
            engine.rootContext()->setContextProperty(
                QStringLiteral("f4WorktreeBranch"), worktreeBranch);
        }
        engine.rootContext()->setContextProperty(QStringLiteral("f4UsesQwk"),
                                                  usesQwk);
        DummyQWK::registerTypes(&engine);
        ZoinGallery::GalleryRuntime::registerTypes();
        engine.load(QUrl(QStringLiteral("qrc:/F4QtHost/qml/main.qml")));
        if (engine.rootObjects().isEmpty())
            return;
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        if (!window)
            return;
        window->resize(900, 640);
        window->show();
        window->requestActivate();
        QCoreApplication::processEvents();
    }

    template<typename T = QQuickItem>
    T *item(const QString &objectName) const
    {
        return window ? window->findChild<T *>(objectName) : nullptr;
    }

    QQuickWindow *guiSettingsWindow()
    {
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import "qrc:/F4QtHost/qml"
            ApplicationWindow {
                id: guiTestWindow
                required property var hostWindow
                width: 720
                height: 720
                color: hostWindow.dialogBg
                GuiSettingsPage {
                    anchors.fill: parent
                    hostWindow: guiTestWindow.hostWindow
                }
            }
        )", QUrl());
        auto *result = qobject_cast<QQuickWindow *>(component.createWithInitialProperties(
            {{"hostWindow", QVariant::fromValue(window)}}));
        if (result) result->setParent(window);
        return result;
    }
};
}

static void moveNativePointer(QQuickWindow *window, const QPoint &point, int delay = -1)
{
    QCursor::setPos(window->mapToGlobal(point));
    QTest::mouseMove(window, point, delay);
}

class F4QuickViewSurfaceTests final : public QObject
{
    Q_OBJECT

private slots:
    void scopedSettingsKeepOnlyOwnerPages();
    void nativeSettingsPagePreservesConfigurator();
#if defined(F4_QT_HAS_MULTIMEDIA_QML)
    void galleryVideoControlsStayOnPhysicalPixelGridAt175Percent();
    void galleryVideoSurfaceCapturesClicksAndDoubleClickCloses();
    void galleryVideoControlsReceiveMouseClicks();
    void galleryVideoPointerEventsReachEmbeddedViewer();
    void focusedVideoSeekSurvivesShellRefresh();
#endif
    void initTestCase();
    void qmlImportsWithoutInstalledQt();
    void pagedGalleryNavigationAndPhysicalPixelGrid();
    void galleryShadersContainOpenGlVariants();
    void unchangedPanelDescriptorsDoNotRepublishNativePanels();
    void compiledHostLoadsItsQmlModule();
    void expandedViewerKeepsWorkspaceChromeAccessible();
    void heldEnterCompletesGalleryTransitions();
    void cachedGalleryViewerCentersFirstNativeZoomAt175Percent();
    void viewerCheckerboardToggleUpdatesPanels();
    void keyBarF3UsesGalleryForMedia();
    void quickViewRetainsViewerAcrossPresentationChanges();
    void semanticSceneGatesOnlyGridRendering();
    void semanticHorizontalSplitStaysOnNativeSurface();
    void functionBarShowsExplicitFunctionKeysAndForwardsMouseModifiers();
    void functionBarSameCountUpdatesPreserveDelegates();
    void functionBarLeavesStaySharpAndThemeLiveAt175Percent();
    void packedPopupShortcutRowAt175Percent();
    void popupMenuMnemonicsStayOnMenuRows();
    void localPopupShortcutRowDispatchesToNestedMenu();
    void focusedFilterFieldsKeepTheirEditingKeysOffThePopupBar();
    void fileFieldFilterDialogEditsAndCancelsDraft();
    void detailsColumnsDialogEditsAndCancelsDraft();
    void menusStayBelowWindowDragArea();
    void readyUnifiedRendererLoaderIsVisible();
    void galleryContentInsetBelongsToRendererPanel();
    void panelFileInfoSettingKeepsStatusOverlayAndContentGeometry();
    void panelStatusLeavesStayOnPhysicalPixelGrid();
    void panelStatusFitsLongestRowWithoutWrapping();
    void liveSelectionStatusUsesCompactPatches();
    void sortMenuLeavesStayOnPhysicalPixelGrid();
    void rendererFileFieldChoiceLeavesStayOnPhysicalPixelGridAt175Percent();
    void fileFieldEditorsStayOnPhysicalPixelGridAt175Percent();
    void externalDetailsHeaderResizesColumnsAt175Percent();
    void detailsColumnsFollowLayoutAt175Percent();
    void activationRefreshPreservesNativeControlFocus();
    void fastFindOverlayIsIndependentFromPanelFooter();
    void nativeFontRolesUsePlatformDefaultsAt175Percent();
    void fastFindOverlayAvoidsStatusAndStaysPixelAligned();
    void galleryPanelColorsAreGroupedAndRemainLive();
    void themeConfiguratorExposesOnlyLiveColorProperties();
    void themeColorEditorUsesOklchCoordinates();
    void themeConfiguratorRestoresSavedTheme();
    void themeSelectionBordersAreLiveAndPersisted();
    void themeBooleanOptionsFollowLivePalette();
    void themeDialogFontRenderingControlIsLiveAndThemeAware();
    void themeDialogIconSetControlIsLiveAndPersisted();
    void themeColorListHoverAndPressFlashHaveExplicitLifetimes();
    void themeDialogControlsStayOnPhysicalPixelGridAt175Percent();
    void userMenuRecordDialogLeavesStaySharpAt175Percent();
    void userMenuEditorMoveKeepsLayout();
    void helpResizeReportsColumnsAtTheSameHeight();
    void far3ImportDialogLeavesStaySharpAt175Percent_data();
    void far3ImportDialogLeavesStaySharpAt175Percent();
    void largeHistoryLatencyProfile();
    void historyHeldUpKeepsRowsOnPhysicalPixels();
    void rendererChoicesUseProductOrderAndShortcuts();
    void rendererZoomControlsFollowLayoutCapability();
    void rendererZoomDragOwnsPressWhileMenuIsOpen();
    void rendererZoomDoubleClickResetsDensity();
    void rendererGroupingSubmenuMatchesParent();
    void rendererThumbnailsToggleMatchesMenuAndPersistsPerSide();
    void rendererZoomHoverClosesGroupingSubmenu();
    void panelMenusSwitchOnHover();
    void activeGroupingChoiceReversesDirection();
    void groupingMenuUsesActiveFieldAndSkipsSections();
    void startupSortDirectionMatchesPanelState();
    void coverUncoverPreservesFilePanelAndRendererObjects();
    void compactActivationPreservesPanelObjectsAndRebindsOnlyFocus();
    void pointerActivationPreviewHandsOffBothPanelCursors();
    void compactCatalogUpdatesOnlyChangedPanelPresentation();
    void compactChromeUpdatesWorkspaceTabsWithoutRebuildingPanels();
    void panelPathBarsToggleWithoutLosingContent();
    void panelExpandButtonsShareHoverAndRestore();
    void tooltipsShareThemeTintAndTypography();
    void panelSplitterCoalescesGoUpdates();
    void panelSplitterShowsPercentageWhileDragging();
    void workspaceDragHitOnlyAcceptsPanelTabs();
    void workspaceSeparatorBreaksUnderActiveTab();
    void workspaceLastTabSeparatorPrecedesNewTabButton();
    void workspaceBarVisibilityControlsTitleBar();
    void workspaceOverflowButtonsAndActiveReveal();
    void workspaceTabWheelActivatesAdjacentTabs();
    void workspaceTabMiddleClickClosesClickedTab();
    void workspaceTabsAcceptClicksAtWindowTop();
    void workspaceActivationReplacesNumberWithoutMovingContent();
    void workspaceAttentionOverlaysIconWithoutMovingContent();
    void workspaceActiveTabPressRequestsPreviousImmediately();
    void workspaceCloseButtonHasTightHitAreaAndHoverFeedback();
    void workspaceTabTextParentsStayOnPhysicalPixelGrid();
    void workspaceGroupStripes();
    void workspaceDragReordersGroups();
    void worktreeBranchAppearsCenteredInTitleBar();
    void worktreeBranchIsCenteredInTitleBar();
    void workspaceTabsTakePriorityOverBranchAt175Percent();
    void chromeIconsUseMatchingPhysicalTargetSizes();
    void panelDriveButtonUsesPathIconAndRequestsDriveMenu();
    void driveMenuIconsUseSemanticModelAndLiveTheme();
    void titledMenuSeparatorsRenderAsHeadings();
    void singleCharacterDialogFieldKeepsGlyphAndLabelVisible();
    void dialogSeparatorsRenderOnPhysicalPixels();
    void standaloneMenuTitleKeepsEmptyMenuAndActionsUsable();
    void semanticMenuWheelScrollKeepsSelection();
    void userMenuHotkeysShareAlignedColumn();
    void attachedMenusDoNotShowStandaloneTitles_data();
    void attachedMenusDoNotShowStandaloneTitles();
    void standaloneMenuTitleLeavesStaySharpAt175Percent();
    void menuScrollBarUsesNativeExtentAndCommitsMouseDrag();
    void historyLastRowFitsNativeViewport_data();
    void historyFirstVisibleFrameHasFinalPosition();
    void historyLastRowFitsNativeViewport();
    void menuBarPopupStartsUnderClickedItem();
    void f9MenuOverlaysPathRowWithoutMovingContent();
    void appIconMenuUsesSemanticCategoriesAndCommands();
    void shellSnapshotDoesNotRestorePreviousPanelDescriptor();
    void workspaceSwitchRetainsGalleryViewAt175Percent();
    void rightPanelFileIconsKeepNativeRasterAt175Percent_data();
    void rightPanelFileIconsKeepNativeRasterAt175Percent();
    void nestedMenuAnchorsHeadersTagsAndChevronsOnPhysicalPixels();
    void nestedMenuHoverUsesDelayedSubmenuAction();
    void compactMenuStructureTransfersFocusWithoutSceneRebind();
    void menuKeyboardSelectionSurvivesStationaryPointerPatch();
    void pathBreadcrumbTextStaysFixedWhenNavigatingDeeper();
    void pathBreadcrumbsCompressAndExpandOnHover();
    void fullBreadcrumbWidthsStayFixedOnHover_data();
    void fullBreadcrumbWidthsStayFixedOnHover();
    void pathEditingKeepsHoverBackground();
    void pathEditorFollowsWorkspacePanel_data();
    void pathEditorFollowsWorkspacePanel();
    void panelNavigationButtons();
    void panelHeaderDropTargets();
    void pathLeadingSpacingEntersEditMode();
    void longBreadcrumbNavigationIsStableFromFirstFrame_data();
    void longBreadcrumbNavigationIsStableFromFirstFrame();
    void uriBreadcrumbKeepsSchemeTogetherAndNavigates();
    void commandMenusKeepPanelCursorWhileBlockingInput();
    void modalDialogDoesNotDarkenBackground();
    void attributesFirstVisibleFrameUsesSavedGeometry();
    void warningDialogCentersControlsAt175Percent();
    void deleteDialogIconStaysOnPixelGridAt175Percent();
    void dialogAccentPropagatesWithoutChangingNormalColors();
    void activeMenuBarOwnsNavigationWithoutPopup();
    void columnSeparatorsDefaultOff();
    void layoutDebugZonesDefaultOffAndToggle();
    void columnPaddingPreviewAndPersistence();
    void galleryCellPaddingTitleBarControlIsLiveAndPersisted();
    void editableComboCompletesFontNames();
    void guiFontsLinkPersistAndPreview();
    void guiFontDefaultsAndResetFollowSystemSizes();
    void interfaceFontUpdatesChrome();
    void automaticColumnsFollowPanelFont();
    void quickSearchPaletteDefaultAndResetArePink();
    void deviceBreadcrumbLabelsPreserveCanonicalNavigationAt175Percent_data();
    void deviceBreadcrumbLabelsPreserveCanonicalNavigationAt175Percent();
    void typedPathRevealsFileAt175Percent();
    void pluginPathIconFollowsPanelOnPhysicalGrid();
    void quickViewRetainsFileIconColors();
    void quickTextUsesViewerGeometryAt175Percent();
    void quickTextReflowsAndSelectsWithTheViewer();
    void quickTextKeepsCommittedPageDuringByteReads();
    void quickTextRepeatedToggleKeepsOneRowModel();
    void quickTextScrollbarDragReplacesEachRowOnce();
    void embeddedWheelCoalescesAndUsesQuickViewContract();
    void contentKeyChangeDropsOldGestureAndAnchor();
    void clickActivatesCoveredSideAndFocusStaysOutOfHiddenPanel();
    void previewKindsSelectExactlyOneNativeBody();
    void commandLineUsesOriginalSemanticRendererAndCursor();
    void commandLineCursorTracksFirstTextPatch();
    void commandLineAutoHideRevealsUpward();
    void commandLinePanelToggleIsImmediate();
    void dialogOnlyWorkspaceRetainsCommandLineLayout();
    void commandLineMultilineWrapAndPixelGrid();
    void commandLineFontBaselineCaretAndCompactHeight();
    void commandLineEmptyBaseline();
    void commandLineFontBaselineCaretAndCompactHeight_data();
    void commandLineHeightChangesOncePerEdit();
    void commandLineGraphicalCaretIsOptionalAndPersisted();
    void commandLineClickTransfersFocus();
    void commandLineClickPositionsCaret();
    void commandLineMultilineScrollAndSelection();
    void commandLineAltDragUsesRectangularSelection();
    void commandLineArrowsNavigateVisualLinesBeforeHistory();
    void commandLineArrowsNavigateVisualLinesBeforeHistory_data();
    void commandLineArrowsUseWrappedGeometry();
    void commandLineDropOutlineMatchesPanels();
    void panelCursorBlinkSettlesAndBlockingMenuStopsIt();
    void autocompleteReturnTargetsShellCommandHandler();
    void dialogAutocompleteAnchorsToSearchInput();
    void autocompleteSelectionPreviewsAndRestoresQuery();
    void autocompleteOutsideClickDismissesWithoutChangingText();
    void autocompleteHoverFollowsPopupResize();
    void autocompleteMultilineRowsDoNotOverlap();
    void autocompleteMultilinePreviewAndDrag();
    void commandLineSelectionReusesMultilineText();
    void widePanelDoesNotRevealTerminalBackdrop();
    void shortenedPanelsRevealTerminalRows();
    void infoPanelUsageMeters();
    void infoPanelKeepsScrollOnRefresh();
    void mediaInfoReportShowsAndScrollsAt175Percent();
    void semanticTableDialog();
    void terminalScrollBarStaysInsideTheExposedPanelSide();
    void terminalDoubleClickDragExpandsWholeWords();
    void shortTerminalHistoryStaysAtBottom();
    void terminalCommandSeparatorAndSettingStayOnPhysicalPixelGrid();
    void terminalTailAndLoadedScrollBarDrag();
    void terminalWheelKeepsItsDestinationAcrossReplies();
    void terminalHistoryKeyboardShortcuts();
    void terminalHistorySearchShortcutAndMatch();
    void terminalScrollBarKeepsLatestUnloadedDestination();
};

void F4QuickViewSurfaceTests::galleryShadersContainOpenGlVariants()
{
    ZoinGallery::GalleryRuntime::registerTypes();
    for (const auto *name : {"vector_checkerboard.frag", "shader.frag",
                             "viewer_resample.vert", "viewer_resample.frag",
                             "sphere.frag", "outline.frag"}) {
        QFile file(QStringLiteral(":/ZoinGallery/resources/%1.qsb").arg(name));
        QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.fileName()));
        const QShader shader = QShader::fromSerialized(file.readAll());
        QVERIFY(shader.isValid());
        bool desktop = false, es = false;
        for (const QShaderKey &key : shader.availableShaders()) {
            if (key.source() != QShader::GlslShader) continue;
            desktop |= key.sourceVersion().version() == 150
                && !key.sourceVersion().flags().testFlag(QShaderVersion::GlslEs);
            es |= key.sourceVersion().version() == 300
                && key.sourceVersion().flags().testFlag(QShaderVersion::GlslEs);
        }
        QVERIFY2(desktop, qPrintable(file.fileName() + " lacks GLSL 150"));
        QVERIFY2(es, qPrintable(file.fileName() + " lacks GLSL ES 300"));
    }
}

void F4QuickViewSurfaceTests::qmlImportsWithoutInstalledQt()
{
#ifndef QT_STATIC
    QSKIP("Shared Qt builds intentionally load installed QML modules");
#endif
    QQmlEngine engine;
    engine.setImportPathList({QStringLiteral("qrc:/qt-project.org/imports"),
                              QStringLiteral("qrc:/qt/qml"), QStringLiteral("qrc:/")});
    ZoinGallery::GalleryRuntime::registerTypes();
    QTemporaryDir vectorDirectory;
    QVERIFY(vectorDirectory.isValid());
    const QString vectorPath = vectorDirectory.filePath(QStringLiteral("portable.svg"));
    QFile vectorFile(vectorPath);
    QVERIFY(vectorFile.open(QIODevice::WriteOnly));
    QVERIFY(vectorFile.write("<svg xmlns='http://www.w3.org/2000/svg' width='16' height='12'>"
                             "<path d='M0 0H16V12H0Z' fill='red'/></svg>") > 0);
    vectorFile.close();
    engine.rootContext()->setContextProperty(QStringLiteral("portableVectorSource"),
                                             QUrl::fromLocalFile(vectorPath));
    QQmlComponent component(&engine);
    QByteArray source = R"(
        import QtQuick
        import QtQuick.Controls
        import QtQuick.Layouts
        import QtQuick.Shapes
        import QtQuick.VectorImage
        import QtQuick.Effects
        import ZoinGallery
        Item {
            Connections { target: null }
            Timer { interval: 100 }
            ListModel { ListElement { title: "item" } }
            RowLayout { Button { text: "OK" } ComboBox { model: ["one", "two"] } }
            Shape { }
            VectorImage { objectName: "portableVectorImage"; source: portableVectorSource }
            MultiEffect { }
            GalleryLayoutDebugZone { objectName: "portableDebugZone"; width: 16; height: 12; visible: false }
            GalleryPanel { id: portablePanel; visible: false }
            GalleryEntryDelegateBase { objectName: "portableEntry"; panelRoot: portablePanel; width: 32; height: 24; viewIndex: 0; sourceIndex: 0 }
        }
    )";
#if defined(F4_QT_HAS_MULTIMEDIA_QML)
    source.replace("import QtQuick\n", "import QtQuick\nimport QtMultimedia\n");
    source.replace("MultiEffect { }", "MultiEffect { }\n            VideoOutput { objectName: \"portableVideoOutput\" }");
#endif
    component.setData(source, QUrl(QStringLiteral("qrc:/portable-import-test.qml")));
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *debugZone = object->findChild<QQuickItem *>(QStringLiteral("portableDebugZone"));
    QVERIFY(debugZone);
    QVERIFY(!debugZone->findChild<QQuickItem *>(QStringLiteral("portableDebugZonePaint")));
    debugZone->setVisible(true);
    QTRY_VERIFY(debugZone->findChild<QQuickItem *>(QStringLiteral("portableDebugZonePaint")));
    auto *portableEntry = object->findChild<QQuickItem *>(QStringLiteral("portableEntry"));
    QVERIFY(portableEntry);
    QQuickItem *visualHost = nullptr;
    QTRY_VERIFY((visualHost = portableEntry->findChild<QQuickItem *>(QStringLiteral("galleryEntryModeHost-0"))));
    QObject *entryVisual = nullptr;
    QTRY_VERIFY((entryVisual = visualHost->property("item").value<QObject *>()));
    QCOMPARE(entryVisual->property("entry").value<QObject *>(), portableEntry);
    auto *vector = object->findChild<QQuickItem *>(QStringLiteral("portableVectorImage"));
    QVERIFY(vector);
    QTRY_COMPARE(vector->implicitWidth(), 16.0);
    QTRY_COMPARE(vector->implicitHeight(), 12.0);
    // Finish stock VectorImage's synchronous generation before starting the
    // gallery worker: Qt's internal generator shares mutable static storage.
    QQmlComponent preparedComponent(&engine);
    preparedComponent.setData(R"(
        import QtQuick
        import ZoinGallery
        GalleryVectorImage { width: 16; height: 12; source: portableVectorSource }
    )", QUrl(QStringLiteral("qrc:/portable-prepared-vector-test.qml")));
    QScopedPointer<QObject> preparedObject(preparedComponent.create());
    QVERIFY2(preparedObject, qPrintable(preparedComponent.errorString()));
    auto *prepared = qobject_cast<QQuickItem *>(preparedObject.data());
    QVERIFY(prepared);
    QQuickWindow window;
    window.resize(32, 24);
    prepared->setParentItem(window.contentItem());
    window.show();
    QTRY_COMPARE_WITH_TIMEOUT(prepared->property("sourceStatus").toInt(), 1, 5000);
}

void F4QuickViewSurfaceTests::compiledHostLoadsItsQmlModule()
{
    const QString hostPath = qEnvironmentVariable("F4_COMPILED_QT_HOST");
    if (hostPath.isEmpty()) QSKIP("Set F4_COMPILED_QT_HOST to validate the production executable");
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString tracePath = temporary.filePath(QStringLiteral("startup.jsonl"));
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QProcess host;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    environment.insert(QStringLiteral("QT_QUICK_BACKEND"), QStringLiteral("software"));
    environment.insert(QStringLiteral("F4_NAV_BENCHMARK_TRACE"), QStringLiteral("1"));
    environment.insert(QStringLiteral("F4_NAV_BENCHMARK_QT_OUTPUT"), tracePath);
    environment.remove(QStringLiteral("F4_QT_HOST_STARTUP_SMOKE_ONLY"));
    host.setProcessEnvironment(environment);
    host.setProcessChannelMode(QProcess::MergedChannels);
    const auto stopHost = qScopeGuard([&host] {
        host.kill();
        host.waitForFinished(1000);
    });
    host.start(hostPath, {QStringLiteral("--f4-ext-connect=127.0.0.1:%1").arg(server.serverPort()),
                          QStringLiteral("--f4-ext-nonce=qml-module-test")});
    QVERIFY(host.waitForStarted());
    QTRY_VERIFY_WITH_TIMEOUT(server.hasPendingConnections(), 5000);
    QScopedPointer<QTcpSocket> peer(server.nextPendingConnection());
    QVERIFY(peer);
    QJsonObject loaded;
    const auto readLoadedEvent = [&] {
        QFile trace(tracePath);
        if (!trace.open(QIODevice::ReadOnly)) return false;
        for (const auto &line : trace.readAll().split('\n')) {
            const auto start = line.indexOf('{');
            if (start < 0) continue;
            const auto event = QJsonDocument::fromJson(line.mid(start)).object();
            if (event.value(QStringLiteral("event")).toString() == QStringLiteral("qt.startup.qml.loaded")) {
                loaded = event;
                return true;
            }
        }
        return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(readLoadedEvent(), 5000);
    QCOMPARE(loaded.value(QStringLiteral("rootObjectCount")).toInt(), 1);
    QCOMPARE(host.state(), QProcess::Running);
}

void F4QuickViewSurfaceTests::scopedSettingsKeepOnlyOwnerPages()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    const auto show = [&](const QStringList &pages, bool global) {
        QVariantList rows;
        for (const auto &name : pages)
            rows.append(QVariantMap{{"cells", QStringList{name}}});
        QVariantMap navigation{{"id", "categories"}, {"kind", "table"}, {"layoutRole", "navigation"},
            {"showHeader", false}, {"columns", QVariantList{QVariantMap{{"width", 24}}}},
            {"rows", rows}, {"cursor", 0}};
        QVariantMap dialog{{"id", "settings-test"}, {"kind", "dialog"}, {"layout", "settings"},
            {"title", "Settings"}, {"w", 100}, {"h", 42}, {"modal", true},
            {"children", QVariantList{navigation, QVariantMap{{"id", "content"}, {"kind", "text"},
                {"layoutRole", "content"}, {"text", "Settings supplied by the owner"}}}}};
        if (global)
            dialog["settingsGlobal"] = true;
        auto scene = shellScene();
        scene["dialogs"] = QVariantList{dialog};
        fixture.shell.setScene(scene);
    };
    const auto find = [&](const QString &name) {
        return visualItemWithObjectName(fixture.window->contentItem(), name);
    };
    const QStringList drives{"Drive options", "Tools & Plugins", "Bookmarks", "Links"};
    show(drives, false);
    QQuickItem *body = nullptr;
    QQuickItem *rows = nullptr;
    QTRY_VERIFY((body = find("settingsDialogBody")));
    QTRY_VERIFY((rows = find("dialogWidget-categoriesTableRows")));
    QTRY_COMPARE_WITH_TIMEOUT(rows->property("count").toInt(), 4, 1000);
    const qreal dpr = fixture.window->devicePixelRatio();
    auto *root = fixture.window->contentItem();
    QImage frame;
    QTRY_VERIFY(!(frame = fixture.window->grabWindow()).isNull());
    for (int i = 0; i < drives.size(); ++i) {
        auto *label = find(QString("dialogWidget-categoriesTableCell-%1-0").arg(i));
        QVERIFY(label && label->isVisible());
        QCOMPARE(label->property("text").toString(), drives[i]);
        const auto origin = label->mapToItem(root, QPointF{});
        for (auto value : {origin.x()*dpr, origin.y()*dpr})
            QVERIFY2(qAbs(value - qRound(value)) < .001, qPrintable(QString::number(value, 'f', 6)));
        QCOMPARE(label->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(label->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1));
    }
    const auto capture = qEnvironmentVariable("F4_SCOPED_SETTINGS_CAPTURE");
    if (!capture.isEmpty())
        QVERIFY(frame.save(capture));
    auto *last = find("dialogWidget-categoriesTableCell-3-0");
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      last->mapToScene(QPointF(8, last->height()/2)).toPoint());
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("index").toInt(), 3);

    // A native page request belongs only to the general Settings window.
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "showApplicationSettings"));
    QVERIFY(body->property("selectedNativePage").toString().isEmpty());
    QVERIFY(!find("guiSettingsPage"));
    show({"Plugin settings"}, false);
    QTRY_COMPARE(rows->property("count").toInt(), 1);
    show(drives, true);
    QTRY_COMPARE(rows->property("count").toInt(), 9);
    QTRY_COMPARE(body->property("selectedNativePage").toString(), "gui");
    QPointer<QQuickItem> gui = find("guiSettingsPage");
    QVERIFY(gui);
    const auto cursor = fixture.window->property("commandLineGraphicalCursor").toBool();
    fixture.window->setProperty("commandLineGraphicalCursor", !cursor);
    show(drives, false);
    QTRY_COMPARE(rows->property("count").toInt(), 4);
    QVERIFY(body->property("selectedNativePage").toString().isEmpty());
    QTRY_VERIFY(gui.isNull());
    QCOMPARE(fixture.window->property("commandLineGraphicalCursor").toBool(), cursor);
}

void F4QuickViewSurfaceTests::nativeSettingsPagePreservesConfigurator()
{
#ifdef Q_OS_WIN
    QVERIFY(QFontDatabase::addApplicationFont("C:/Windows/Fonts/segoeui.ttf") >= 0);
#endif
    QTemporaryDir settingsDirectory;
    QVERIFY(settingsDirectory.isValid());
    const auto previousFormat = QSettings::defaultFormat();
    const auto previousOrganization = QCoreApplication::organizationName();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDirectory.path());
    QCoreApplication::setOrganizationName("F4NativeSettingsTest");
    QSettings settings;
    settings.remove(QStringLiteral("Gallery"));
    settings.remove(QStringLiteral("QuickView"));
    settings.sync();
    const auto restoreSettings = qScopeGuard([&] {
        QSettings::setDefaultFormat(previousFormat);
        QCoreApplication::setOrganizationName(previousOrganization);
    });
    auto scene = shellScene();
    scene.insert("dialogs", QVariantList{QVariantMap{{"id","test-settings"}, {"kind","dialog"},
        {"layout","settings"}, {"settingsGlobal",true}, {"title","Settings"}, {"x",2}, {"y",2}, {"w",100}, {"h",42}, {"modal",true}, {"showClose",true},
        {"children",QVariantList{QVariantMap{{"id","categories"},{"kind","table"},
            {"layoutRole","navigation"},{"showHeader",false},{"cursor",0},
            {"columns",QVariantList{QVariantMap{{"title","Categories"},{"width",24}}}},
            {"rows",QVariantList{QVariantMap{{"cells",QStringList{"Appearance"}}},
                                QVariantMap{{"cells",QStringList{"Panels"}}}}}},
            QVariantMap{{"id","core-page"},{"kind","text"},
            {"text","Core settings remain unchanged"},{"layoutRole","content"},{"w",50},{"h",1}},
            QVariantMap{{"id","category-title"},{"kind","text"},{"layoutRole","content-title"},{"text","Appearance"}},
            QVariantMap{{"id","settings-apply"},{"kind","button"},{"layoutRole","apply"},{"text","Apply"}},
            QVariantMap{{"id","settings-ok"},{"kind","button"},{"layoutRole","accept"},{"text","OK"}},
            QVariantMap{{"id","settings-cancel"},{"kind","button"},{"layoutRole","cancel"},{"text","Cancel"}}}}}});
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    QVERIFY(QMetaObject::invokeMethod(fixture.window,"showApplicationSettings"));
    fixture.shell.setScene(scene);
    fixture.window->resize(1400, 1050);
    QTest::qWait(150);
    QQuickItem *body = nullptr;
    const auto findBody = [&]() {
        return visualItemWithObjectName(fixture.window->contentItem(), "settingsDialogBody");
    };
    QTRY_VERIFY((body = findBody()));
    QTRY_COMPARE(body->property("selectedNativePage").toString(),"gui");
    auto *categories = visualItemWithObjectName(body,"dialogWidget-categoriesTableRows");
    QVERIFY(categories);
    QCOMPARE(categories->property("count").toInt(), 7);
    QCOMPARE(categories->property("currentIndex").toInt(), 2);
    auto *guiLabel = visualItemWithObjectName(body,"dialogWidget-categoriesTableCell-2-0");
    QVERIFY(guiLabel);
    QCOMPARE(guiLabel->property("text").toString(), "GUI");
    QVERIFY(QFile::exists(":/F4QtHost/icons/lucide/app-window.svg"));
    QVERIFY(!visualItemWithObjectName(body,"nativeSettingsPage-gui"));
    auto *pointer = visualItemWithObjectName(body,"dialogWidget-categoriesTablePointer");
    QVERIFY(pointer);
    fixture.shell.clearActions();
    const QPoint guiPoint = guiLabel->mapToScene(QPointF(10, guiLabel->height()/2)).toPoint();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, guiPoint);
    QTRY_COMPARE(body->property("selectedNativePage").toString(),"gui");
    QSignalSpy closeRequested(body, SIGNAL(closeRequested()));
    QTest::keyClick(fixture.window, Qt::Key_Escape);
    QCOMPARE(closeRequested.count(), 1);
    fixture.shell.clearActions();
    auto *guiContent = visualItemWithObjectName(body, "guiSettingsPage");
    QVERIFY(guiContent);
    QVERIFY(!visualItemWithObjectName(guiContent, "themeItemsList"));
    auto *caretOption = visualItemWithObjectName(guiContent, "themeCommandLineCaretCheckBox");
    QVERIFY(caretOption);
    QVERIFY(caretOption->property("checked").toBool());
    body->setProperty("selectedNativePage", "theme");
    auto *content = visualItemWithObjectName(body,"themeConfiguratorContent");
    QTRY_VERIFY((content = visualItemWithObjectName(body,"themeConfiguratorContent")));
    auto *sharedTitle = visualItemWithObjectName(body,"dialogWidget-category-titleText");
    auto *sharedApply = visualItemWithObjectName(body,"dialogWidget-settings-applyButton");
    auto *sharedOK = visualItemWithObjectName(body,"dialogWidget-settings-okButton");
    auto *sharedCancel = visualItemWithObjectName(body,"dialogWidget-settings-cancelButton");
    QVERIFY(sharedTitle && sharedApply && sharedOK && sharedCancel);
    QTRY_VERIFY_WITH_TIMEOUT(sharedTitle->isVisible(), 5000);
    QCOMPARE(sharedTitle->property("text").toString(), "Theme creator");
    QTRY_VERIFY_WITH_TIMEOUT(sharedApply->isVisible(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(sharedOK->isVisible(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(sharedCancel->isVisible(), 5000);
    QVERIFY(content->findChild<QQuickItem *>("themeItemsList"));
    QVERIFY(!content->findChild<QQuickItem *>("themeSaveButton")->isVisible());
    QVERIFY(content->findChild<QQuickItem *>("themeRestoreSavedButton"));
    QVERIFY(content->findChild<QQuickItem *>("themeColorEditor"));
    QVERIFY(!visualItemWithObjectName(content, "themeCommandLineCaretCheckBox"));
    QVERIFY(fixture.shell.actions.isEmpty()); // no GUI values or controls sent to Go
    QVERIFY(QMetaObject::invokeMethod(fixture.window,"showApplicationSettings"));
    QCOMPARE(fixture.shell.actions.last().value("action").toString(),"settings.open");
    QCOMPARE(visualItemWithObjectName(body,"themeConfiguratorContent"),content);
    body->setProperty("selectedNativePage", "theme");
    QTest::qWait(150);
    const qreal dpr=fixture.window->devicePixelRatio();
    QList<QQuickItem *> pixelGridRoots{
        content, categories, sharedTitle, sharedApply, sharedOK, sharedCancel};
    QStringList previousPixelGridSnapshot;
    QString lastPixelGridFailure;
    int stablePixelGridSamples = 0;
    const auto pixelGridIsSettled = [&]() {
        QStringList snapshot;
        QString failure;
        const auto collect = [&](auto &&self, QQuickItem *item) -> void {
            if(item->isVisible() && (item->property("renderType").isValid()
                                     || item->inherits("QQuickImage"))) {
                const QPointF origin = item->mapToItem(
                    fixture.window->contentItem(), QPointF{});
                const QPointF xAxis = item->mapToItem(
                    fixture.window->contentItem(), QPointF(1, 0)) - origin;
                const QPointF yAxis = item->mapToItem(
                    fixture.window->contentItem(), QPointF(0, 1)) - origin;
                const QPointF physical = origin * dpr;
                snapshot.append(QStringLiteral("%1:%2,%3:%4,%5:%6,%7;%8,%9")
                    .arg(item->objectName())
                    .arg(physical.x(), 0, 'f', 6).arg(physical.y(), 0, 'f', 6)
                    .arg(item->width() * dpr, 0, 'f', 6)
                    .arg(item->height() * dpr, 0, 'f', 6)
                    .arg(xAxis.x(), 0, 'f', 6).arg(xAxis.y(), 0, 'f', 6)
                    .arg(yAxis.x(), 0, 'f', 6).arg(yAxis.y(), 0, 'f', 6));
                const auto aligned = [](qreal value) {
                    return qAbs(value - qRound(value)) < 0.001;
                };
                if (failure.isEmpty()
                    && (!aligned(physical.x()) || !aligned(physical.y())
                        || qAbs(xAxis.x() - 1) >= 0.001
                        || qAbs(xAxis.y()) >= 0.001
                        || qAbs(yAxis.x()) >= 0.001
                        || qAbs(yAxis.y() - 1) >= 0.001)) {
                    failure = QStringLiteral("%1 %2 physical=(%3,%4) axes=(%5,%6;%7,%8)")
                        .arg(item->objectName(), item->metaObject()->className())
                        .arg(physical.x(), 0, 'f', 6).arg(physical.y(), 0, 'f', 6)
                        .arg(xAxis.x(), 0, 'f', 6).arg(xAxis.y(), 0, 'f', 6)
                        .arg(yAxis.x(), 0, 'f', 6).arg(yAxis.y(), 0, 'f', 6);
                }
            }
            for(auto *child : item->childItems()) self(self, child);
        };
        for (auto *root : pixelGridRoots) collect(collect, root);
        if (snapshot.size() < 20)
            return false;
        if (failure != lastPixelGridFailure) {
            if (!failure.isEmpty())
                qInfo().noquote() << "Waiting for settled settings pixel grid:" << failure;
            lastPixelGridFailure = failure;
        }
        stablePixelGridSamples = snapshot == previousPixelGridSnapshot
            ? stablePixelGridSamples + 1 : 1;
        previousPixelGridSnapshot = snapshot;
        return failure.isEmpty() && stablePixelGridSamples >= 4;
    };
    const auto resetPixelGridSettlement = [&]() {
        previousPixelGridSnapshot.clear();
        lastPixelGridFailure.clear();
        stablePixelGridSamples = 0;
    };
    QTRY_VERIFY_WITH_TIMEOUT(pixelGridIsSettled(), 5000);
    int leaves=0;
    const auto inspect=[&](auto &&self,QQuickItem *item)->void {
        if(item->isVisible() && (item->property("renderType").isValid() || item->inherits("QQuickImage"))) {
            ++leaves;
            const auto origin=item->mapToItem(fixture.window->contentItem(),QPointF{});
            const QString detail=QString("%1 %2 physical=(%3,%4)").arg(item->objectName(),item->metaObject()->className())
                .arg(origin.x()*dpr,0,'f',6).arg(origin.y()*dpr,0,'f',6);
            QVERIFY2(!item->objectName().isEmpty(),qPrintable(detail));
            QVERIFY2(qAbs(origin.x()*dpr-qRound(origin.x()*dpr))<0.001,qPrintable(detail));
            QVERIFY2(qAbs(origin.y()*dpr-qRound(origin.y()*dpr))<0.001,qPrintable(detail));
            QCOMPARE(item->mapToItem(fixture.window->contentItem(),QPointF(1,0))-origin,QPointF(1,0));
            QCOMPARE(item->mapToItem(fixture.window->contentItem(),QPointF(0,1))-origin,QPointF(0,1));
        }
        for(auto *child:item->childItems())self(self,child);
    };
    inspect(inspect,content);
    inspect(inspect,categories);
    for (auto *shared : {sharedTitle, sharedApply, sharedOK, sharedCancel}) inspect(inspect, shared);
    QVERIFY(leaves>20);
    ZoinGallery::RuntimeOptions galleryOptions;
    galleryOptions.maxDecodeThreads = 4;
    auto *galleryRuntime = ZoinGallery::GalleryRuntime::install(&fixture.engine, galleryOptions);
    fixture.gallery.preferences = galleryRuntime->preferences();
    fixture.gallery.setVideoPlaybackAvailable(true);
    body->setProperty("selectedNativePage", "gallery");
    QQuickItem *galleryPage = nullptr;
    QTRY_VERIFY((galleryPage = visualItemWithObjectName(body, "gallerySettingsPage")));
    QTest::qWait(200);
    auto *galleryPreferences = qobject_cast<ZoinGallery::GalleryPreferences *>(fixture.gallery.preferences);
    QVERIFY(galleryPreferences);
    QTRY_VERIFY(!galleryPreferences->busy());
    constexpr qint64 bytesPerMiB = 1024 * 1024;
    QCOMPARE(galleryRuntime->thumbnailCacheByteBudget(), 256 * bytesPerMiB);
    QCOMPARE(galleryPreferences->values().value("videoPlaybackMode").toString(),
             QStringLiteral("autoplay-muted"));
    auto *fullVideoMode = visualItemWithObjectName(
        galleryPage, "galleryFullVideoPlaybackMode");
    auto *quickVideoMode = visualItemWithObjectName(
        galleryPage, "galleryQuickVideoPlaybackMode");
    QVERIFY(fullVideoMode && quickVideoMode);
    QCOMPARE(fullVideoMode->property("count").toInt(), 3);
    QCOMPARE(quickVideoMode->property("count").toInt(), 3);
    QCOMPARE(fullVideoMode->property("currentIndex").toInt(), 0);
    QCOMPARE(quickVideoMode->property("currentIndex").toInt(), 0);
    auto *clearCache = visualItemWithObjectName(galleryPage, "galleryCacheClear");
    auto *clearLabel = visualItemWithObjectName(galleryPage, "galleryCacheClearText");
    QVERIFY(clearCache);
    QVERIFY(clearLabel);
    const QString clearText = clearLabel->property("text").toString();
    const QPointF clearOrigin = clearCache->mapToScene({});
    galleryPreferences->refresh();
    QCOMPARE(clearLabel->property("text").toString(), clearText);
    QVERIFY(clearCache->isEnabled());
    QCOMPARE(clearCache->mapToScene({}), clearOrigin);
    auto *imageMode = visualItemWithObjectName(galleryPage, "galleryImageMode");
    auto *folderMode = visualItemWithObjectName(galleryPage, "galleryFolderMode");
    auto *conversion = visualItemWithObjectName(galleryPage, "galleryColorConversion");
    auto *animation = visualItemWithObjectName(galleryPage, "galleryAnimateResizing");
    QVERIFY(imageMode);
    QVERIFY(folderMode);
    QVERIFY(conversion);
    QVERIFY(animation);
    auto *checkerboard = visualItemWithObjectName(galleryPage, "galleryShowCheckerboard");
    QVERIFY(checkerboard);
    checkerboard->forceActiveFocus();
    const bool checkerboardBefore = checkerboard->property("checked").toBool();
    QTest::keyClick(fixture.window, Qt::Key_Space);
    QCOMPARE(checkerboard->property("checked").toBool(), !checkerboardBefore);
    QCOMPARE(galleryPage->property("draft").value<QJSValue>().toVariant().toMap().value("showCheckerboard").toBool(), !checkerboardBefore);
    QTest::keyClick(fixture.window, Qt::Key_Space);
    QCOMPARE(imageMode->property("count").toInt(), 3);
    QCOMPARE(folderMode->property("count").toInt(), 3);
    QVERIFY(conversion->property("checkState").isValid());
    QVERIFY(animation->property("checkState").isValid());
    QVERIFY(visualItemWithObjectName(galleryPage, "galleryCacheLimitInputTextInput"));
    QVERIFY(visualItemWithObjectName(galleryPage, "galleryCacheLocationInputTextInput"));
    for (auto *combo : {imageMode, folderMode}) {
        auto *popup = combo->property("popup").value<QObject *>();
        QVERIFY(popup);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("visible").toBool());
        const QStringList expectedChoices{"Off", "On", "Cache only"};
        for (int i = 0; i < expectedChoices.size(); ++i) {
            QQuickItem *choice = nullptr;
            const auto name = combo->objectName() + "PopupItemText-" + QString::number(i);
            QTRY_VERIFY((choice = visualItemWithObjectName(fixture.window->contentItem(), name)));
            QCOMPARE(choice->property("text").toString(), expectedChoices[i]);
            inspect(inspect, choice);
        }
        auto *popupContent = popup->property("contentItem").value<QQuickItem *>();
        QVERIFY(popupContent);
        inspect(inspect, popupContent);
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
    }
    const auto draftValues = [&]() {
        return galleryPage->property("draft").value<QJSValue>().toVariant().toMap();
    };
    auto *memoryLimitInput = visualItemWithObjectName(
        galleryPage, "galleryThumbnailMemoryLimitInputTextInput");
    QVERIFY(memoryLimitInput);
    QCOMPARE(memoryLimitInput->property("text").toString(), QStringLiteral("256"));
    memoryLimitInput->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(fixture.window, Qt::Key_Delete);
    QCOMPARE(memoryLimitInput->property("text").toString(), QString());
    QVariant validDraft;
    QVERIFY(QMetaObject::invokeMethod(galleryPage, "validateDraft", Q_RETURN_ARG(QVariant, validDraft)));
    QVERIFY(!validDraft.toBool());
    QCOMPARE(galleryRuntime->thumbnailCacheByteBudget(), 256 * bytesPerMiB);
    QVERIFY(QMetaObject::invokeMethod(galleryPage, "resetDraft"));
    QCOMPARE(memoryLimitInput->property("text").toString(), QStringLiteral("256"));
    imageMode->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_End);
    QCOMPARE(imageMode->property("currentIndex").toInt(), 2);
    QCOMPARE(draftValues().value("imageMode").toInt(), 2);
    const bool wasChecked = conversion->property("checked").toBool();
    conversion->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_Space);
    QCOMPARE(conversion->property("checked").toBool(), !wasChecked);
    QCOMPARE(draftValues().value("convertColors").toBool(), !wasChecked);
    QTest::keyClick(fixture.window, Qt::Key_Space);
    auto *limitInput = visualItemWithObjectName(galleryPage, "galleryCacheLimitInputTextInput");
    limitInput->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_A, Qt::ControlModifier);
    for (auto key : {Qt::Key_2, Qt::Key_0, Qt::Key_4, Qt::Key_8})
        QTest::keyClick(fixture.window, key);
    QCOMPARE(draftValues().value("diskLimitMiB").toInt(), 2048);
    QVERIFY(QMetaObject::invokeMethod(galleryPage, "change",
        Q_ARG(QVariant, QStringLiteral("videoPlaybackMode")),
        Q_ARG(QVariant, QStringLiteral("manual"))));
    QCOMPARE(draftValues().value("videoPlaybackMode").toString(),
             QStringLiteral("manual"));
    // The next usage update must preserve edits that have not been applied.
    QSignalSpy usageRefreshed(galleryPreferences, &ZoinGallery::GalleryPreferences::changed);
    galleryPreferences->refresh();
    QTRY_VERIFY_WITH_TIMEOUT(!usageRefreshed.isEmpty(), 10000);
    QCOMPARE(draftValues().value("diskLimitMiB").toInt(), 2048);
    QCOMPARE(clearLabel->property("text").toString(), clearText);
    QVERIFY(clearCache->isEnabled());
    auto *galleryViewport = visualItemWithObjectName(body, "nativeSettingsViewport");
    QVERIFY(galleryViewport);
    auto *fullVideoModeText = visualItemWithObjectName(
        galleryPage, "galleryFullVideoPlaybackModeText");
    auto *quickVideoTitle = visualItemWithObjectName(
        galleryPage, "galleryQuickVideoPlaybackTitle");
    auto *quickVideoModeText = visualItemWithObjectName(
        galleryPage, "galleryQuickVideoPlaybackModeText");
    QVERIFY(fullVideoModeText && quickVideoTitle && quickVideoModeText);
    QTest::qWait(150);
    leaves = 0;
    inspect(inspect, galleryPage);
    QVERIFY(leaves > 40);
    QVERIFY(visualItemWithObjectName(galleryPage, "galleryCacheLimitInput"));
    QVERIFY(visualItemWithObjectName(galleryPage, "galleryDecoderFormats-0"));
    const auto galleryCapture = qEnvironmentVariable("F4_GALLERY_SETTINGS_CAPTURE");
    if (!galleryCapture.isEmpty()) {
        const auto captureAndVerifyLabels = [&](const QString &capturePath,
                                                const QStringList &names) {
            const QImage capture = fixture.window->grabWindow();
            QVERIFY(!capture.isNull());
            QVERIFY(capture.save(capturePath));
            for (const QString &name : names) {
                QQuickItem *item = visualItemWithObjectName(galleryPage, name);
                QVERIFY(item && item->isVisible());
                const QRectF viewportRect = item->mapRectToItem(
                    galleryViewport, item->boundingRect());
                QVERIFY2(viewportRect.top() >= 0
                             && viewportRect.bottom() <= galleryViewport->height(),
                         qPrintable(QStringLiteral("%1 clipped by native settings viewport: %2..%3 of %4")
                                        .arg(name)
                                        .arg(viewportRect.top())
                                        .arg(viewportRect.bottom())
                                        .arg(galleryViewport->height())));
                const QPointF origin = item->mapToItem(
                    fixture.window->contentItem(), QPointF{});
                const QRect rect(qRound(origin.x() * dpr), qRound(origin.y() * dpr),
                                 qRound(item->width() * dpr),
                                 qRound(item->height() * dpr));
                QVERIFY2(capture.rect().contains(rect), qPrintable(name));
                const QImage leaf = capture.copy(rect);
                QSet<QRgb> colors;
                for (int y = 0; y < leaf.height(); ++y) {
                    for (int x = 0; x < leaf.width(); ++x)
                        colors.insert(leaf.pixel(x, y));
                }
                QVERIFY2(colors.size() > 1,
                         qPrintable(name + QStringLiteral(" rendered no visible glyphs")));
            }
        };
        const auto scrollLabelIntoView = [&](QQuickItem *anchor) {
            const QRectF anchorRect = anchor->mapRectToItem(
                galleryViewport, anchor->boundingRect());
            const qreal desiredTop = qMax(
                0.0, (galleryViewport->height() - anchorRect.height()) / 2.0);
            const qreal targetContentY = galleryViewport->property("contentY").toReal()
                + anchorRect.top() - desiredTop;
            galleryViewport->setProperty("contentY", qMax(0.0, targetContentY));
            QTRY_VERIFY(anchor->mapRectToItem(
                            galleryViewport, anchor->boundingRect()).top() >= 0);
            QTRY_VERIFY(anchor->mapRectToItem(
                            galleryViewport, anchor->boundingRect()).bottom()
                        <= galleryViewport->height());
            QTest::qWait(150);
        };
        auto *memoryLimitTitle = visualItemWithObjectName(
            galleryPage, "galleryThumbnailMemoryLimitTitle");
        QVERIFY(memoryLimitTitle);
        scrollLabelIntoView(memoryLimitTitle);
        inspect(inspect, memoryLimitTitle);
        inspect(inspect, memoryLimitInput);
        captureAndVerifyLabels(
            galleryCapture + QStringLiteral("-thumbnail-memory.png"),
            {QStringLiteral("galleryThumbnailMemoryLimitTitle"),
             QStringLiteral("galleryThumbnailMemoryLimitInputTextInput"),
             QStringLiteral("galleryThumbnailMemoryLimitHelp")});
        scrollLabelIntoView(fullVideoModeText);
        captureAndVerifyLabels(
            galleryCapture,
            {QStringLiteral("galleryFullVideoPlaybackTitle"),
             QStringLiteral("galleryFullVideoPlaybackModeText")});

        scrollLabelIntoView(quickVideoModeText);
        captureAndVerifyLabels(
            galleryCapture + QStringLiteral("-quick-video.png"),
            {QStringLiteral("galleryQuickVideoPlaybackTitle"),
             QStringLiteral("galleryQuickVideoPlaybackModeText")});
    }
    auto *quickHeading = visualItemWithObjectName(galleryPage, "galleryQuickViewTitle");
    auto *builtin = visualItemWithObjectName(galleryPage, "galleryBuiltinQuickView");
    auto *hover = visualItemWithObjectName(galleryPage, "galleryHoverQuickView");
    QVERIFY(quickHeading && builtin && hover);
    QVERIFY(!builtin->property("checked").toBool());
    QVERIFY(hover->property("checked").toBool());
    const auto retainedGalleryDraft = draftValues();
    F4QuickViewPreferences quickPreferences;
    QCOMPARE(quickPreferences.values().value("videoPlaybackMode").toString(),
             QStringLiteral("autoplay-muted"));
    galleryPage->setProperty("quickViewPreferences",
                             QVariant::fromValue<QObject *>(&quickPreferences));
    QVERIFY(QMetaObject::invokeMethod(galleryPage, "resetDraft"));
    QVERIFY(!galleryPage->property("dirty").toBool());
    QVERIFY(QMetaObject::invokeMethod(galleryPage, "change",
        Q_ARG(QVariant, QStringLiteral("videoPlaybackMode")),
        Q_ARG(QVariant, QStringLiteral("manual"))));
    const QVariantMap editedQuickView{{"useBuiltinF4Viewer", true},
        {"previewOnHover", false},
        {"videoPlaybackMode", QStringLiteral("autoplay-sound")}};
    galleryPage->setProperty("quickViewDraft", editedQuickView);
    QVERIFY(galleryPage->property("dirty").toBool());
    QVERIFY(QMetaObject::invokeMethod(galleryPage, "resetDraft"));
    QVERIFY(!galleryPage->property("dirty").toBool());
    QVERIFY(!builtin->property("checked").toBool());
    QVERIFY(QMetaObject::invokeMethod(galleryPage, "change",
        Q_ARG(QVariant, QStringLiteral("videoPlaybackMode")),
        Q_ARG(QVariant, QStringLiteral("manual"))));
    galleryPage->setProperty("quickViewDraft", editedQuickView);
    memoryLimitInput->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_A, Qt::ControlModifier);
    for (auto key : {Qt::Key_1, Qt::Key_0, Qt::Key_2, Qt::Key_4})
        QTest::keyClick(fixture.window, key);
    QCOMPARE(draftValues().value("thumbnailMemoryLimitMiB").toInt(), 1024);
    QCOMPARE(galleryRuntime->thumbnailCacheByteBudget(), 256 * bytesPerMiB);
    QSignalSpy memoryBudgetChanged(galleryRuntime,
        &ZoinGallery::GalleryRuntime::thumbnailCacheByteBudgetChanged);
    QVERIFY(QMetaObject::invokeMethod(galleryPage, "applyDraft"));
    QVERIFY(!galleryPage->property("dirty").toBool());
    QCOMPARE(memoryBudgetChanged.count(), 1);
    QCOMPARE(galleryRuntime->thumbnailCacheByteBudget(), 1024 * bytesPerMiB);
    QCOMPARE(settings.value("Cache/thumbnailMemoryLimitMiB").toInt(), 1024);
    QCOMPARE(galleryPreferences->values().value("videoPlaybackMode").toString(),
             QStringLiteral("manual"));
    QCOMPARE(quickPreferences.values().value("videoPlaybackMode").toString(),
             QStringLiteral("autoplay-sound"));
    QCOMPARE(settings.value(QStringLiteral("Gallery/videoPlaybackMode")).toString(),
             QStringLiteral("manual"));
    QCOMPARE(settings.value(QStringLiteral("QuickView/videoPlaybackMode")).toString(),
             QStringLiteral("autoplay-sound"));
    F4QuickViewPreferences restartedQuickPreferences;
    QCOMPARE(restartedQuickPreferences.values().value("videoPlaybackMode").toString(),
             QStringLiteral("autoplay-sound"));
    QQmlEngine restartedGalleryEngine;
    galleryOptions.persistentCache = true;
    auto *restartedGalleryRuntime = ZoinGallery::GalleryRuntime::install(
        &restartedGalleryEngine, galleryOptions);
    auto *restartedGalleryPreferences = qobject_cast<
        ZoinGallery::GalleryPreferences *>(restartedGalleryRuntime->preferences());
    QVERIFY(restartedGalleryPreferences);
    QCOMPARE(restartedGalleryRuntime->thumbnailCacheByteBudget(), 1024 * bytesPerMiB);
    QCOMPARE(restartedGalleryPreferences->values()
                 .value("videoPlaybackMode").toString(),
             QStringLiteral("manual"));
    QVERIFY(builtin->property("checked").toBool());
    QVERIFY(!hover->property("checked").toBool());
    for (auto it = retainedGalleryDraft.cbegin(); it != retainedGalleryDraft.cend(); ++it) {
        if (it.key() == QStringLiteral("thumbnailMemoryLimitMiB")) continue;
        QVERIFY(QMetaObject::invokeMethod(galleryPage, "change",
            Q_ARG(QVariant, it.key()), Q_ARG(QVariant, it.value())));
    }
    galleryViewport->setProperty("contentY", qMax(0.0, quickHeading->y() - 120));
    QTest::qWait(150);
    inspect(inspect, galleryPage);
    if (!galleryCapture.isEmpty()) QVERIFY(fixture.window->grabWindow().save(galleryCapture + "-quickview.png"));
    auto *contentBar = visualItemWithObjectName(body, "nativeSettingsVerticalScrollBar");
    QVERIFY(contentBar && contentBar->isVisible());
    const qreal viewportRight = galleryViewport->mapToScene(QPointF(galleryViewport->width(), 0)).x();
    const qreal barLeft = contentBar->mapToScene({}).x();
    qInfo() << "Settings scrollbar physical edges:" << viewportRight * dpr << barLeft * dpr;
    QVERIFY2(barLeft >= viewportRight + 3.5, "Settings scrollbar overlaps content instead of occupying the right gutter");
    auto *outerDialog = visualItemWithObjectName(fixture.window->contentItem(), "semanticDialog-test-settings");
    QVERIFY(outerDialog);
    QVERIFY(qAbs(outerDialog->width() - outerDialog->property("availableWidth").toReal() * 0.8) <= 1.0 / dpr);
    QVERIFY(qAbs(outerDialog->height() - outerDialog->property("availableHeight").toReal() * 0.8) <= 1.0 / dpr);
    const qreal dialogRight = outerDialog->mapToScene(QPointF(outerDialog->width(), 0)).x();
    const qreal barRight = contentBar->mapToScene(QPointF(contentBar->width(), 0)).x();
    QVERIFY(qAbs((dialogRight - barRight) * dpr - qRound(4 * dpr)) < 0.001);
    for (auto *part : {contentBar, visualItemWithObjectName(contentBar, "nativeSettingsVerticalScrollBarHandle")}) {
        QVERIFY(part);
        const QPointF origin = part->mapToScene({}) * dpr;
        for (const qreal coordinate : {origin.x(), origin.y(), part->width() * dpr, part->height() * dpr})
            QVERIFY2(qAbs(coordinate - qRound(coordinate)) < 0.001,
                     qPrintable(QString("%1 physical=%2").arg(part->objectName()).arg(coordinate, 0, 'f', 6)));
    }
    galleryViewport->setProperty("contentY", galleryViewport->property("contentHeight").toReal() - galleryViewport->height());
    QTest::qWait(150);
    inspect(inspect, galleryPage);
    if (!galleryCapture.isEmpty()) QVERIFY(fixture.window->grabWindow().save(galleryCapture + "-decoders.png"));
    body->setProperty("selectedNativePage", "theme");
    QTest::qWait(100);
    content = visualItemWithObjectName(body,"themeConfiguratorContent");
    QVERIFY(content);
    const auto capture=qgetenv("F4_NATIVE_SETTINGS_CAPTURE");
    if(!capture.isEmpty()) QVERIFY(fixture.window->grabWindow().save(QString::fromLocal8Bit(capture)));
    auto *list = content->findChild<QQuickItem *>("themeItemsList");
    QVERIFY(QMetaObject::invokeMethod(list,"positionViewAtEnd"));
    auto *viewport = visualItemWithObjectName(body,"nativeSettingsViewport");
    QVERIFY(viewport);
    viewport->setProperty("contentY", viewport->property("contentHeight").toReal()-viewport->height());
    QTest::qWait(150);
    inspect(inspect,content);
    if(!capture.isEmpty()) QVERIFY(fixture.window->grabWindow().save(QString::fromLocal8Bit(capture)+"-scrolled.png"));
    // Native and core categories share pointer and keyboard navigation. Only
    // genuine core indices may be dispatched over the semantic boundary.
    body->setProperty("selectedNativePage", "gui");
    pointer->forceActiveFocus();
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Up);
    QTRY_VERIFY(!content->isVisible());
    auto *settingsDialog = visualItemWithObjectName(fixture.window->contentItem(), "semanticDialog-test-settings");
    QVERIFY(settingsDialog);
    const QSizeF settingsSize(settingsDialog->width(), settingsDialog->height());
    body->setProperty("selectedNativePage", "gui");
    QTest::qWait(100);
    QCOMPARE(QSizeF(settingsDialog->width(), settingsDialog->height()), settingsSize);
    body->setProperty("selectedNativePage", "");
    QCOMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.last().value("target").toString(), "categories");
    QCOMPARE(fixture.shell.actions.last().value("index").toInt(), 1);
    fixture.shell.clearActions();
    pointer->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_End);
    QTRY_COMPARE(body->property("selectedNativePage").toString(), "terminal-colors");
    QQuickItem *terminalPage = nullptr;
    QTRY_VERIFY((terminalPage = visualItemWithObjectName(body,"terminalColorsPage")));
    pixelGridRoots.append(terminalPage);
    QTest::qWait(150);
    resetPixelGridSettlement();
    QTRY_VERIFY_WITH_TIMEOUT(pixelGridIsSettled(), 5000);
    QCOMPARE(QSizeF(settingsDialog->width(), settingsDialog->height()), settingsSize);
    auto *terminalDescription = visualItemWithObjectName(
        terminalPage, "terminalColorsDescription");
    QVERIFY(terminalDescription && sharedTitle);
    const qreal titleBottom = sharedTitle->mapToItem(
        body, QPointF(0, sharedTitle->height())).y();
    const qreal descriptionTop = terminalDescription->mapToItem(body, QPointF{}).y();
    const qreal titleGap = body->property("gap").toReal();
    const QString titleOverlapDetail = QStringLiteral(
        "settings title bottom=%1 description top=%2 required gap=%3 logical")
        .arg(titleBottom, 0, 'f', 6)
        .arg(descriptionTop, 0, 'f', 6)
        .arg(titleGap, 0, 'f', 6);
    QVERIFY2(descriptionTop + 0.5 / dpr >= titleBottom + titleGap,
             qPrintable(titleOverlapDetail));
    inspect(inspect,terminalPage);
    auto *presetCombo = visualItemWithObjectName(terminalPage,"terminalColorsPreset");
    auto *wheel = visualItemWithObjectName(terminalPage,"terminalColorWheel");
    QVERIFY(presetCombo);
    QVERIFY(wheel);
    QCOMPARE(presetCombo->property("count").toInt(), 3);
    terminalPage->setProperty("selectedIndex", 12);
    QVERIFY(QMetaObject::invokeMethod(wheel,"selectPoint",Q_ARG(QVariant,wheel->width()*0.7),Q_ARG(QVariant,wheel->height()*0.4)));
    QCOMPARE(terminalPage->property("draftPreset").toString(), "custom");
    QVERIFY(QMetaObject::invokeMethod(terminalPage,"resetDraft"));
    for (const QSize size : {QSize(700,850), QSize(1400,1050)}) {
        fixture.window->resize(size);
        QTest::qWait(150);
        resetPixelGridSettlement();
        QTRY_VERIFY_WITH_TIMEOUT(pixelGridIsSettled(), 5000);
        inspect(inspect,terminalPage);
        auto *loader = visualItemWithObjectName(body,"nativeSettingsContent");
        QCOMPARE(terminalPage->width(), loader->width());
        QVERIFY(terminalPage->width() <= viewport->width());
        QVERIFY(!visualItemWithObjectName(body,"nativeSettingsHorizontalScrollBar")->isVisible());
        QVERIFY(viewport->property("contentHeight").toReal() >= viewport->height());
        QVERIFY(qAbs(viewport->property("contentWidth").toReal() - viewport->width()) < 0.001);
        for (int i = 0; i < 8; ++i) {
            auto *normal = visualItemWithObjectName(terminalPage, "terminalColorRow" + QString::number(i));
            auto *bright = visualItemWithObjectName(terminalPage, "terminalColorRow" + QString::number(i + 8));
            QVERIFY(normal && bright);
            QCOMPARE(normal->mapToScene({}).y(), bright->mapToScene({}).y());
            QVERIFY(normal->mapToScene({}).x() < bright->mapToScene({}).x());
            for (auto *frame : {normal, bright,
                    visualItemWithObjectName(terminalPage, "terminalColorSwatch" + QString::number(i)),
                    visualItemWithObjectName(terminalPage, "terminalColorSwatch" + QString::number(i + 8))}) {
                QVERIFY(frame);
                const QPointF origin = frame->mapToScene({}) * dpr;
                for (const auto value : {origin.x(), origin.y(), frame->width() * dpr, frame->height() * dpr})
                    QVERIFY2(qAbs(value - qRound(value)) < 0.001,
                             qPrintable(QString("%1 physical coordinate=%2").arg(frame->objectName()).arg(value, 0, 'f', 6)));
            }
            normal = visualItemWithObjectName(terminalPage, "terminalColorPreview" + QString::number(i));
            bright = visualItemWithObjectName(terminalPage, "terminalColorPreview" + QString::number(i + 8));
            QVERIFY(normal && bright);
            QCOMPARE(normal->mapToScene({}).x(), bright->mapToScene({}).x());
            QVERIFY(normal->mapToScene({}).y() < bright->mapToScene({}).y());
        }
        for (auto *shared : {sharedTitle, sharedApply, sharedOK, sharedCancel}) inspect(inspect, shared);
        viewport->setProperty("contentY", viewport->property("contentHeight").toReal() - viewport->height());
        QTest::qWait(50);
        resetPixelGridSettlement();
        QTRY_VERIFY_WITH_TIMEOUT(pixelGridIsSettled(), 5000);
        inspect(inspect, terminalPage);
        viewport->setProperty("contentY", 0);
        resetPixelGridSettlement();
        QTRY_VERIFY_WITH_TIMEOUT(pixelGridIsSettled(), 5000);
        inspect(inspect, terminalPage);
        QVERIFY2(wheel->mapToItem(terminalPage,QPointF(wheel->width(),0)).x() <= terminalPage->width() + 0.001,
            qPrintable(QString("Wheel right=%1 page width=%2").arg(wheel->mapToItem(terminalPage,QPointF(wheel->width(),0)).x(), 0, 'f', 6).arg(terminalPage->width(), 0, 'f', 6)));
        if (size.width() == 700) QVERIFY(fixture.window->grabWindow().save(".diagnostics/terminal-colors-narrow-175.png"));
    }
    auto *overrides = visualItemWithObjectName(terminalPage, "terminalColorsEnabled");
    QVERIFY(overrides && overrides->property("checkState").isValid());
    const bool overridesBefore = overrides->property("checked").toBool();
    overrides->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_Space);
    QCOMPARE(overrides->property("checked").toBool(), !overridesBefore);
    QVERIFY(QMetaObject::invokeMethod(terminalPage, "resetDraft"));
    QVERIFY(visualItemWithObjectName(terminalPage,"terminalColorName15"));
    QVERIFY(visualItemWithObjectName(terminalPage,"terminalColorPreview15"));
    auto *palette = fixture.window->property("terminalPalette").value<QObject *>();
    QVERIFY(palette);
    QCOMPARE(palette->property("preset").toString(), "modern");
    QVERIFY(QMetaObject::invokeMethod(terminalPage,"choosePreset",Q_ARG(QVariant,"classic")));
    QCOMPARE(palette->property("preset").toString(), "modern");
    QVERIFY(QMetaObject::invokeMethod(terminalPage,"resetDraft"));
    QCOMPARE(terminalPage->property("draftPreset").toString(), "modern");
    QVERIFY(QMetaObject::invokeMethod(terminalPage,"choosePreset",Q_ARG(QVariant,"classic")));
    QVERIFY(QMetaObject::invokeMethod(terminalPage,"applyDraft"));
    QCOMPARE(palette->property("preset").toString(), "classic");
    QCOMPARE(fixture.themePersistence.theme().value("terminalPreset").toString(), "classic");
    QVERIFY(QMetaObject::invokeMethod(palette,"load"));
    QCOMPARE(palette->property("preset").toString(), "classic");
    QVERIFY(QMetaObject::invokeMethod(terminalPage,"setColor",Q_ARG(QVariant,12),Q_ARG(QVariant,"invalid")));
    QVERIFY(QMetaObject::invokeMethod(terminalPage,"applyDraft"));
    QCOMPARE(palette->property("preset").toString(), "classic");
    QVERIFY(QMetaObject::invokeMethod(terminalPage,"setColor",Q_ARG(QVariant,12),Q_ARG(QVariant,"#123456")));
    QVERIFY(QMetaObject::invokeMethod(terminalPage,"applyDraft"));
    QCOMPARE(palette->property("preset").toString(), "custom");
    QVERIFY(fixture.themePersistence.theme().value("terminalColors").toString().contains("#123456"));
    QVERIFY(QMetaObject::invokeMethod(terminalPage,"choosePreset",Q_ARG(QVariant,"modern")));
    QVERIFY(fixture.window->grabWindow().save(".diagnostics/terminal-colors-settings-175.png"));
    QVERIFY(fixture.shell.actions.isEmpty());
    auto *coreLabel = visualItemWithObjectName(body,"dialogWidget-categoriesTableCell-0-0");
    QVERIFY(coreLabel);
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                     coreLabel->mapToScene(QPointF(10, coreLabel->height()/2)).toPoint());
    QTRY_COMPARE(body->property("selectedNativePage").toString(), "");
    QCOMPARE(fixture.shell.actions.last().value("index").toInt(), 0);
    // Pending native drafts survive category changes and use the core footer.
    QCOMPARE(draftValues().value("diskLimitMiB").toInt(), 2048);
    fixture.shell.clearActions();
    QVERIFY(QMetaObject::invokeMethod(sharedApply, "clicked"));
    QCOMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.last().value("target").toString(), "settings-apply");
    QCOMPARE(galleryPreferences->values().value("diskLimitMiB").toInt(), 2048);
    QCOMPARE(palette->property("preset").toString(), "modern");
    QTRY_VERIFY(!galleryPreferences->busy());
    const auto baselineColor = fixture.window->property("textColor");
    fixture.window->setProperty("textColor", QColor("#aabbcc"));
    QVERIFY(QMetaObject::invokeMethod(terminalPage, "setColor", Q_ARG(QVariant, 12), Q_ARG(QVariant, "invalid")));
    fixture.shell.clearActions();
    QVERIFY(QMetaObject::invokeMethod(sharedOK, "clicked"));
    QVERIFY(fixture.shell.actions.isEmpty());
    QCOMPARE(body->property("selectedNativePage").toString(), "terminal-colors");
    QVERIFY(QMetaObject::invokeMethod(sharedCancel, "clicked"));
    QCOMPARE(fixture.shell.actions.last().value("target").toString(), "settings-cancel");
    QCOMPARE(fixture.window->property("textColor"), baselineColor);
    QCOMPARE(terminalPage->property("draftPreset").toString(), "modern");
    fixture.shell.clearActions();
    QVERIFY(QMetaObject::invokeMethod(sharedOK, "clicked"));
    QCOMPARE(fixture.shell.actions.last().value("target").toString(), "settings-ok");
    fixture.window->setProperty("textColor", QColor("#abcdef"));
    fixture.shell.setScene(shellScene());
    QTRY_COMPARE(fixture.window->property("textColor"), baselineColor);
}

void F4QuickViewSurfaceTests::pagedGalleryNavigationAndPhysicalPixelGrid()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const QString gifPath = files.filePath(QStringLiteral("animation.gif"));
    QFile gif(gifPath);
    QVERIFY(gif.open(QIODevice::WriteOnly));
    const auto frames = QByteArray::fromHex(
        "47494638396108000700810000db332500000000000000000021ff0b4e45545343415045322e300301010000"
        "21f90400640000002c000000000800070000080f0001081c48b0a0c18308132a04101000"
        "21f90401b40001002c00000000080007008114b932000000000000000000080f0001081c48b0a0c18308132a04101000"
        "21f904018c0001002c000000000800070081333ec7000000000000000000080f0001081c48b0a0c18308132a041010003b");
    QCOMPARE(gif.write(frames), frames.size());
    gif.close();

    const QString pdfPath = files.filePath(QStringLiteral("manual.pdf"));
    {
        QPdfWriter writer(pdfPath);
        writer.setResolution(72);
        QPainter painter(&writer);
        QVERIFY(painter.isActive());
        painter.fillRect(QRect(35, 35, 145, 85), QColor(Qt::red));
        painter.setFont(QFont(QStringLiteral("Sans Serif"), 8));
        painter.drawText(35, 136, QStringLiteral("Small text on the first page"));
        QImage scannedText(QSize(140, 38), QImage::Format_RGB32);
        scannedText.fill(Qt::white);
        {
            QPainter rasterPainter(&scannedText);
            rasterPainter.setFont(QFont(QStringLiteral("Sans Serif"), 8));
            rasterPainter.drawText(scannedText.rect(), Qt::AlignCenter,
                                   QStringLiteral("Scanned text at 200%"));
        }
        painter.drawImage(QPoint(writer.width() / 2 - scannedText.width() / 2,
                                 writer.height() / 2 - scannedText.height() / 2),
                          scannedText);
        QVERIFY(writer.setPageOrientation(QPageLayout::Landscape));
        QVERIFY(writer.newPage());
        painter.fillRect(QRect(35, 35, 145, 85), QColor(Qt::blue));
        painter.drawText(35, 136, QStringLiteral("Small text on the second page"));
    }
    const QString warmPdfPath = files.filePath(QStringLiteral("warm.pdf"));
    const QString coldPdfPath = files.filePath(QStringLiteral("cold.pdf"));
    const QString neighborPdfPath = files.filePath(QStringLiteral("neighbor.pdf"));
    QVERIFY(QFile::copy(pdfPath, warmPdfPath));
    QVERIFY(QFile::copy(pdfPath, neighborPdfPath));
    {
        QPdfWriter writer(coldPdfPath);
        writer.setResolution(72);
        QPainter painter(&writer);
        QVERIFY(painter.isActive());
        painter.fillRect(QRect(0, 0, writer.width(), writer.height()), Qt::green);
    }

    const QString lockedPath = files.filePath(QStringLiteral("locked.pdf"));
    QFile locked(lockedPath);
    QVERIFY(locked.open(QIODevice::WriteOnly));
    // A blank 72-by-96-point page encrypted with password "gallery-test".
    const auto lockedPdf = QByteArray::fromBase64(
        "JVBERi0xLjMKJeLjz9MKMSAwIG9iago8PAovUHJvZHVjZXIgPGE1NTBlODgxMmQ+Cj4+CmVuZG9"
        "iagoyIDAgb2JqCjw8Ci9UeXBlIC9QYWdlcwovQ291bnQgMQovS2lkcyBbIDQgMCBSIF0KPj4KZW"
        "5kb2JqCjMgMCBvYmoKPDwKL1R5cGUgL0NhdGFsb2cKL1BhZ2VzIDIgMCBSCj4+CmVuZG9iago0I"
        "DAgb2JqCjw8Ci9UeXBlIC9QYWdlCi9SZXNvdXJjZXMgPDwKPj4KL01lZGlhQm94IFsgMC4wIDAu"
        "MCA3MiA5NiBdCi9QYXJlbnQgMiAwIFIKPj4KZW5kb2JqCjUgMCBvYmoKPDwKL1YgMQovUiAyCi9"
        "MZW5ndGggNDAKL1AgNDI5NDk2NzI5MgovRmlsdGVyIC9TdGFuZGFyZAovTyA8YWQ4ZWExMDE2ZT"
        "MzYzAzYTY1MjQ1ZTJjNDM5MjNlYjcxZGZhZWE3OGRlMDI4M2NkNThjNjUyY2Q3NTQwM2Q5MD4KL"
        "1UgPDQ0ZTVhODhiZGY2ZDFkZGE4ZDdiNzU0ODc3ZGNkMTJiYWM4OWIwOTEwMzM4M2JiM2I4NTQ5"
        "MzE0ODg4MjQwZDM+Cj4+CmVuZG9iagp4cmVmCjAgNgowMDAwMDAwMDAwIDY1NTM1IGYgCjAwMDA"
        "wMDAwMTUgMDAwMDAgbiAKMDAwMDAwMDA1OSAwMDAwMCBuIAowMDAwMDAwMTE4IDAwMDAwIG4gCj"
        "AwMDAwMDAxNjcgMDAwMDAgbiAKMDAwMDAwMDI1OSAwMDAwMCBuIAp0cmFpbGVyCjw8Ci9TaXplI"
        "DYKL1Jvb3QgMyAwIFIKL0luZm8gMSAwIFIKL0lEIFsgPGU0OThmZjExNjQ4MGE3YWMyZThmOWRk"
        "Y2NkMTY5Njc0PiA8ZTQ5OGZmMTE2NDgwYTdhYzJlOGY5ZGRjY2QxNjk2NzQ+IF0KL0VuY3J5cHQ"
        "gNSAwIFIKPj4Kc3RhcnR4cmVmCjQ3MwolJUVPRgo=");
    QCOMPARE(locked.write(lockedPdf), lockedPdf.size());
    locked.close();

    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":"));
    auto *runtime = ZoinGallery::GalleryRuntime::install(&engine);
    QVERIFY(runtime);
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    auto *session = runtime->createExternalSession("paged-gallery-test");
    QVERIFY(session);
    const auto addRow = [](QString entryId, int index, const QString &path) {
        return QVariantMap{{"entryId", entryId}, {"index", index}, {"name", QFileInfo(path).fileName()},
                           {"localPath", path}, {"isDir", false}, {"isImage", true}};
    };
    const bool hasPdf = ZoinGallery::GallerySession::supportedImageExtensions().contains("pdf");
    QVERIFY(session->applyExternalCatalog(
        {addRow("gif", 0, gifPath), addRow("pdf", 1, pdfPath), addRow("spacer1", 2, gifPath),
         addRow("warm", 3, warmPdfPath), addRow("spacer2", 4, gifPath), addRow("cold", 5, coldPdfPath),
         addRow("neighbor", 6, neighborPdfPath), addRow("locked", 7, lockedPath)}, 1));
    QVERIFY(session->applyExternalState("gif", 0, {}, 1));
    session->setViewerOpen(true);
    engine.rootContext()->setContextProperty("pagedTestSession", session);
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import ZoinGallery 1.0
        GalleryViewer {
            id: testViewer
            objectName: "pagedGalleryTestViewer"
            anchors.fill: parent
            focus: true
            managedPresentation: true
            devicePixelRatio: Window.window ? Window.window.devicePixelRatio : 1
            session: pagedTestSession
            pageLabels: ({ password: "Требуется пароль" })
            theme: GalleryThemePalette { panelBackground: "transparent" }
            property bool observePdfFrame: false
            property url firstDetailSource
            property bool observedPdfFrame: false
            Connections {
                target: pagedTestSession.pageController
                function onChanged() {
                    if (testViewer.observePdfFrame && !testViewer.observedPdfFrame
                            && target.source.toString() !== "") {
                        testViewer.firstDetailSource = target.detailSource
                        testViewer.observedPdfFrame = true
                    }
                }
            }
        }
    )", QUrl(QStringLiteral("qrc:/gallery-paged-test.qml")));
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *viewer = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(viewer);
    QQuickWindow window;
    window.resize(779, 421);
    viewer->setParentItem(window.contentItem());
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QCOMPARE(window.devicePixelRatio(), qreal(1.75));
    viewer->forceActiveFocus();

    const auto iconReady = [&window](const char *name, const QString &source) {
        auto *icon = visualItemWithObjectName(window.contentItem(), QString::fromLatin1(name));
        return icon && icon->isVisible() && icon->property("status").toInt() == 1
            && icon->property("source").toUrl() == QUrl(source);
    };
    const auto iconBrightness = [&window](const QImage &capture, const char *name) {
        auto *icon = visualItemWithObjectName(window.contentItem(), QString::fromLatin1(name));
        if (!icon)
            return 0;
        const qreal dpr = window.devicePixelRatio();
        const QPointF origin = icon->mapToItem(window.contentItem(), QPointF{});
        const QRect bounds((origin * dpr).toPoint(), QSize(qRound(icon->width() * dpr),
                                                          qRound(icon->height() * dpr)));
        if (!capture.rect().contains(bounds))
            return 0;
        int brightest = 0;
        for (int y = bounds.top(); y <= bounds.bottom(); ++y) {
            for (int x = bounds.left(); x <= bounds.right(); ++x)
                brightest = qMax(brightest, qGray(capture.pixel(x, y)));
        }
        return brightest;
    };
    const QString galleryIcons = QStringLiteral("qrc:/ZoinGallery/resources/lucide/");
    const QString hostIcons = QStringLiteral("qrc:/F4QtHost/icons/lucide/");
    const auto checkLeaves = [&window](std::initializer_list<const char *> names) {
        const qreal dpr = window.devicePixelRatio();
        QTest::qWait(80);
        for (const char *name : names) {
            auto *leaf = visualItemWithObjectName(window.contentItem(), QString::fromLatin1(name));
            QVERIFY2(leaf && leaf->isVisible(), name);
            const QPointF origin = leaf->mapToItem(window.contentItem(), QPointF{});
            const QPointF pixels = origin * dpr;
            const auto detail = QStringLiteral("%1 origin in device pixels: %2,%3")
                .arg(QString::fromLatin1(name)).arg(pixels.x(), 0, 'f', 6).arg(pixels.y(), 0, 'f', 6);
            QVERIFY2(qAbs(pixels.x() - qRound(pixels.x())) < 0.001, qPrintable(detail));
            QVERIFY2(qAbs(pixels.y() - qRound(pixels.y())) < 0.001, qPrintable(detail));
            QCOMPARE(leaf->mapToItem(window.contentItem(), QPointF(1, 0)) - origin, QPointF(1, 0));
            QCOMPARE(leaf->mapToItem(window.contentItem(), QPointF(0, 1)) - origin, QPointF(0, 1));
            if (QString::fromLatin1(name).endsWith(QStringLiteral("Icon"))) {
                QCOMPARE(leaf->width() * dpr, qreal(28));
                QCOMPARE(leaf->height() * dpr, qreal(28));
            }
        }
    };

    QObject *pages = session->pageController();
    QTRY_COMPARE(pages->property("count").toInt(), 3);
    QTRY_VERIFY(pages->property("playing").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(iconReady("galleryPagePlaybackIcon", galleryIcons + "pause.svg"), 1000);
    checkLeaves({"galleryPagePlaybackIcon"});
    QTRY_VERIFY_WITH_TIMEOUT(iconBrightness(window.grabWindow(), "galleryPagePlaybackIcon") > 185, 1000);
    QTest::keyClick(&window, Qt::Key_Space, Qt::AltModifier);
    QTRY_COMPARE(pages->property("index").toInt(), 1);
    QVERIFY(!pages->property("playing").toBool());
    QTest::keyClick(&window, Qt::Key_PageDown, Qt::AltModifier);
    QTRY_COMPARE(pages->property("index").toInt(), 2);
    QTest::keyClick(&window, Qt::Key_PageUp, Qt::AltModifier);
    QTRY_COMPARE(pages->property("index").toInt(), 1);
    QTest::keyClick(&window, Qt::Key_Backspace, Qt::AltModifier);
    QTRY_COMPARE(pages->property("index").toInt(), 0);
    QCOMPARE(session->currentIndex(), 0);

    QTRY_VERIFY(iconReady("galleryPreviousPageIcon", galleryIcons + "chevron-left.svg"));
    QTRY_VERIFY(iconReady("galleryNextPageIcon", galleryIcons + "chevron-right.svg"));
    QTRY_VERIFY(iconReady("galleryPagePlaybackIcon", galleryIcons + "play.svg"));
    QVERIFY(viewer->setProperty("pageIconPrefix", hostIcons.chopped(1)));
    QTRY_VERIFY(iconReady("galleryPreviousPageIcon", hostIcons + "chevron-left.svg"));
    QTRY_VERIFY(iconReady("galleryNextPageIcon", hostIcons + "chevron-right.svg"));
    QTRY_VERIFY(iconReady("galleryPagePlaybackIcon", hostIcons + "play.svg"));
    checkLeaves({"galleryPreviousPageIcon", "galleryPageCount", "galleryNextPageIcon",
                 "galleryPagePlaybackIcon"});
    const QImage animationCapture = window.grabWindow();
    const int previousBrightness = iconBrightness(animationCapture, "galleryPreviousPageIcon");
    QVERIFY(previousBrightness > 60 && previousBrightness < 185);
    QVERIFY(iconBrightness(animationCapture, "galleryNextPageIcon") > 185);
    QVERIFY(iconBrightness(animationCapture, "galleryPagePlaybackIcon") > 185);
    QDir().mkpath(QStringLiteral(".diagnostics"));
    QVERIFY(animationCapture.save(QStringLiteral(".diagnostics/gallery-paged-animation.png")));

    auto *viewport = viewer->property("flickableArea").value<QObject *>();
    QVERIFY(viewport);
    const qreal dpr = window.devicePixelRatio();
    QCOMPARE((viewport->property("originalSize").toSizeF() * dpr).toSize(), QSize(8, 7));

    if (hasPdf) {
        QVERIFY(session->applyExternalState("pdf", 1, {}, 2));
        QTRY_COMPARE(pages->property("count").toInt(), 2);
        const auto first = pages->property("size").toSizeF();
        QVERIFY(first.height() > first.width());
        QTest::keyClick(&window, Qt::Key_PageDown, Qt::AltModifier);
        QTRY_COMPARE(pages->property("index").toInt(), 1);
        QVERIFY(pages->property("size").toSizeF().width() > pages->property("size").toSizeF().height());
        QTRY_COMPARE(viewer->property("currentSourceValue").toUrl(), pages->property("source").toUrl());
        auto *pageImage = visualItemWithObjectName(window.contentItem(), "galleryViewerBaseImage");
        QVERIFY(pageImage);
        QTRY_COMPARE(pageImage->property("source").toUrl(), pages->property("source").toUrl());
        QTRY_VERIFY(pageImage->isVisible() && pageImage->width() > 0 && pageImage->height() > 0);
        QTRY_COMPARE(pageImage->property("status").toInt(), 1);
        QImage capture;
        const auto hasPageColor = [&](QColor expected) {
            capture = window.grabWindow().convertToFormat(QImage::Format_RGB32);
            for (int y = 0; y < capture.height(); y += 5) {
                for (int x = 0; x < capture.width(); x += 5) {
                    const QRgb pixel = capture.pixel(x, y);
                    if (qAbs(qRed(pixel) - expected.red()) < 55
                            && qAbs(qGreen(pixel) - expected.green()) < 55
                            && qAbs(qBlue(pixel) - expected.blue()) < 55)
                        return true;
                }
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(hasPageColor(Qt::blue), 2000);
        QVERIFY(!capture.isNull());
        auto *bar = visualItemWithObjectName(window.contentItem(), "galleryPageBar");
        QVERIFY(bar);
        const QPointF swatch = bar->mapToItem(window.contentItem(), QPointF(4, bar->height() / 2))
                               * window.devicePixelRatio();
        QVERIFY(qGray(capture.pixel(swatch.toPoint())) < 70);
        QVERIFY(capture.save(QStringLiteral(".diagnostics/gallery-paged-PDF.png")));
        checkLeaves({"galleryPreviousPageIcon", "galleryPageCount", "galleryNextPageIcon",
                     "galleryViewerBaseImage"});

        auto *detail = visualItemWithObjectName(window.contentItem(), "galleryPageDetailImage");
        QVERIFY(detail);
        QVERIFY(window.screen());
        const QSizeF sheetPoints = pages->property("size").toSizeF();
        const qreal logicalDpi = window.screen()->logicalDotsPerInch();
        const qreal pixelsPerPoint = logicalDpi * dpr / 72.0;
        qInfo() << "Checking PDF canvas at logical DPI" << logicalDpi << "and DPR" << dpr;
        for (const qreal zoom : {1.0, 2.0}) {
            const QUrl previousDetail = pages->property("detailSource").toUrl();
            QVERIFY(QMetaObject::invokeMethod(viewport, "zoomToScale",
                                              Q_ARG(QVariant, QVariant(zoom)),
                                              Q_ARG(QVariant, QVariant(false))));
            QTRY_COMPARE(viewport->property("zoomScale").toReal(), zoom);
            QTRY_VERIFY(!viewport->property("viewportAnimationRunning").toBool());

            const QSize expectedPixels = (sheetPoints * (pixelsPerPoint * zoom)).toSize();
            const QRectF pageRect = pageImage->mapRectToItem(window.contentItem(),
                QRectF(0, 0, pageImage->width(), pageImage->height()));
            QCOMPARE(pageRect.size() * dpr, QSizeF(expectedPixels));
            checkLeaves({"galleryViewerBaseImage"});

            QTRY_VERIFY(!pages->property("detailSource").toUrl().isEmpty()
                        && pages->property("detailSource").toUrl() != previousDetail);
            QTRY_VERIFY(detail->isVisible());
            QTRY_COMPARE(detail->property("source").toUrl(), pages->property("detailSource").toUrl());
            const QRectF detailRect = pages->property("detailRect").toRectF();
            QVERIFY(detailRect.width() < 1 && detailRect.height() < 1);
            const QSize detailPixels(qRound(expectedPixels.width() * detailRect.width()),
                                     qRound(expectedPixels.height() * detailRect.height()));
            QCOMPARE(detail->property("sourceSize").toSize(), detailPixels);
            checkLeaves({"galleryPageDetailImage"});
            if (zoom == 1.0)
                QVERIFY(window.grabWindow().save(QStringLiteral(".diagnostics/gallery-paged-PDF-100.png")));
        }

        QVERIFY(QMetaObject::invokeMethod(viewport, "zoomToFit", Q_ARG(QVariant, QVariant(true))));
        QTRY_VERIFY(pages->property("detailSource").toUrl().isEmpty());
        session->requestOsdThumbnailAt(3, 128, 128);
        QTRY_VERIFY(!session->viewerSourceAt(3).isEmpty());
        const QUrl thumbnail = session->viewerSourceAt(3);
        const QUrl outgoingPage = pageImage->property("source").toUrl();

        // A cached grid thumbnail must never become the viewer's PDF frame.
        QVERIFY(viewer->setProperty("playbackPresentationVisible", false));
        QVERIFY(session->applyExternalState("warm", 3, {}, 3));
        QTRY_COMPARE(viewer->property("presentedIndex").toInt(), 3);
        QTRY_VERIFY(pages->property("source").toUrl().isEmpty());
        QTest::qWait(100);
        QCOMPARE(pageImage->property("source").toUrl(), outgoingPage);
        QTRY_VERIFY_WITH_TIMEOUT(hasPageColor(Qt::blue), 2000);
        checkLeaves({"galleryViewerBaseImage"});

        QVERIFY(viewer->setProperty("playbackPresentationVisible", true));
        QTRY_VERIFY(!pages->property("source").toUrl().isEmpty());
        QTRY_COMPARE(pageImage->property("source").toUrl(), pages->property("source").toUrl());
        const QUrl warmPage = pages->property("source").toUrl();
        QVERIFY(warmPage != thumbnail);
        QTRY_VERIFY_WITH_TIMEOUT(hasPageColor(Qt::red), 2000);
        const QRectF previewRect = pageImage->mapRectToItem(window.contentItem(),
            QRectF(0, 0, pageImage->width(), pageImage->height()));
        const QSize displayPixels = (previewRect.size() * dpr).toSize();
        const QSize rasterPixels = pageImage->property("sourceSize").toSize();
        QVERIFY(rasterPixels.width() >= displayPixels.width() - 1);
        QVERIFY(rasterPixels.height() >= displayPixels.height() - 1);
        checkLeaves({"galleryViewerBaseImage"});
        QVERIFY(capture.save(QStringLiteral(".diagnostics/gallery-paged-PDF-full-frame.png")));
        QCOMPARE(viewport->property("originalSize").toSizeF(),
                 pages->property("size").toSizeF() * (logicalDpi / 72.0));

        QVERIFY(viewer->setProperty("playbackPresentationVisible", false));
        QVERIFY(session->viewerSourceAt(5).isEmpty());
        QVERIFY(session->applyExternalState("cold", 5, {}, 4));
        QTRY_COMPARE(viewer->property("presentedIndex").toInt(), 5);
        QTRY_VERIFY(pages->property("source").toUrl().isEmpty());
        QCOMPARE(pageImage->property("source").toUrl(), warmPage);
        QTRY_VERIFY_WITH_TIMEOUT(hasPageColor(Qt::red), 2000);

        QVERIFY(viewer->setProperty("playbackPresentationVisible", true));
        QTRY_VERIFY(!pages->property("source").toUrl().isEmpty());
        QVERIFY(pages->property("source").toUrl() != warmPage);
        QTRY_COMPARE(pageImage->property("source").toUrl(), pages->property("source").toUrl());

        QTRY_VERIFY_WITH_TIMEOUT(hasPageColor(Qt::green), 2000);

        // The one-page PDF's next job warms the adjacent file. Suspend
        // foreground rendering to prove the neighbor and both revisits are ready.
        QVERIFY(viewer->setProperty("playbackPresentationVisible", false));
        QVERIFY(session->applyExternalState("neighbor", 6, {}, 5));
        QTRY_VERIFY(!pages->property("source").toUrl().isEmpty());
        QTRY_COMPARE(pageImage->property("source").toUrl(), pages->property("source").toUrl());
        QTRY_VERIFY_WITH_TIMEOUT(hasPageColor(Qt::red), 2000);
        QVERIFY(session->applyExternalState("cold", 5, {}, 6));
        QTRY_VERIFY(!pages->property("source").toUrl().isEmpty());
        QTRY_COMPARE(pageImage->property("source").toUrl(), pages->property("source").toUrl());
        QTRY_VERIFY_WITH_TIMEOUT(hasPageColor(Qt::green), 2000);
        QVERIFY(session->applyExternalState("neighbor", 6, {}, 7));
        QTRY_VERIFY(!pages->property("source").toUrl().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(hasPageColor(Qt::red), 2000);

        QVERIFY(viewer->setProperty("playbackPresentationVisible", true));
        QVERIFY(QMetaObject::invokeMethod(viewport, "zoomToScale",
                                          Q_ARG(QVariant, QVariant(2.0)),
                                          Q_ARG(QVariant, QVariant(false))));
        QTRY_COMPARE(viewport->property("zoomScale").toReal(), 2.0);
        QTRY_VERIFY(!viewport->property("viewportAnimationRunning").toBool());
        QTRY_VERIFY(detail->isVisible());
        const QUrl outgoingDetail = detail->property("source").toUrl();
        const QUrl outgoingBase = pageImage->property("source").toUrl();
        QVERIFY(viewer->setProperty("playbackPresentationVisible", false));
        QVERIFY(session->applyExternalState("warm", 3, {}, 8));
        QTRY_VERIFY(pages->property("source").toUrl().isEmpty());
        QCOMPARE(pageImage->property("source").toUrl(), outgoingBase);
        QCOMPARE(detail->property("source").toUrl(), outgoingDetail);
        QVERIFY(viewer->setProperty("observePdfFrame", true));
        QVERIFY(viewer->setProperty("playbackPresentationVisible", true));
        QTRY_VERIFY(viewer->property("observedPdfFrame").toBool());
        const QUrl firstDetail = viewer->property("firstDetailSource").toUrl();
        QVERIFY(!firstDetail.isEmpty() && firstDetail != outgoingDetail);
        QTRY_COMPARE(pageImage->property("source").toUrl(), pages->property("source").toUrl());
        QTRY_VERIFY(detail->isVisible());
        const QSize zoomedPixels = (pages->property("size").toSizeF() * (pixelsPerPoint * 2)).toSize();
        const QRectF zoomedClip = pages->property("detailRect").toRectF();
        QCOMPARE(detail->property("sourceSize").toSize(),
                 QSize(qRound(zoomedPixels.width() * zoomedClip.width()),
                       qRound(zoomedPixels.height() * zoomedClip.height())));
        checkLeaves({"galleryViewerBaseImage", "galleryPageDetailImage"});
        const QImage zoomedCapture = window.grabWindow().convertToFormat(QImage::Format_RGB32);
        const QRect textRegion(zoomedCapture.width() / 4, zoomedCapture.height() / 4,
                               zoomedCapture.width() / 2, zoomedCapture.height() / 2);
        int darkPixels = 0;
        for (int y = textRegion.top(); y <= textRegion.bottom(); ++y)
            for (int x = textRegion.left(); x <= textRegion.right(); ++x)
                darkPixels += qGray(zoomedCapture.pixel(x, y)) < 64;
        QVERIFY(darkPixels > 100);
        QVERIFY(zoomedCapture.save(QStringLiteral(".diagnostics/gallery-paged-PDF-switch-zoomed.png")));

        QVERIFY(QMetaObject::invokeMethod(viewport, "zoomToFit", Q_ARG(QVariant, QVariant(true))));
        QTRY_VERIFY(pages->property("detailSource").toUrl().isEmpty());
        QVERIFY(session->applyExternalState("locked", 7, {}, 9));
        auto *error = visualItemWithObjectName(window.contentItem(), "galleryPageError");
        QVERIFY(error);
        QTRY_COMPARE(pages->property("error").toString(), QStringLiteral("password"));
        QTRY_COMPARE(error->property("text").toString(), QStringLiteral("Требуется пароль"));
        QTRY_VERIFY(pageImage->property("source").toUrl().isEmpty());
        checkLeaves({"galleryPageError"});
    }
}

#if defined(F4_QT_HAS_MULTIMEDIA_QML)
void F4QuickViewSurfaceTests::galleryVideoControlsStayOnPhysicalPixelGridAt175Percent()
{
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":"));
    ZoinGallery::RuntimeOptions options;
    options.enableVideoPlayback = true;
    auto *runtime = ZoinGallery::GalleryRuntime::install(&engine, options);
    QVERIFY(runtime);
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    auto *session = runtime->createExternalSession("video-flight-pixel-grid");
    QVERIFY(session);
    QTRY_VERIFY_WITH_TIMEOUT(session->videoPlaybackAvailable(), 5000);
    QVERIFY(session->applyExternalCatalog({QVariantMap{
        {"entryId", "video"}, {"index", 0}, {"name", "video.mp4"},
        {"localPath", "Z:/missing/video.mp4"}, {"isDir", false},
        {"isImage", true}, {"thumbnailKind", "video"}
    }}, 1));
    QVERIFY(session->applyExternalState("video", 0, {}, 1));
    session->setViewerOpen(true);
    engine.rootContext()->setContextProperty("testVideoSession", session);
    TestVideoPlaybackController controller;
    F4IconSet icons(QStringLiteral("test-icons"));
    engine.addImageProvider(QStringLiteral("test-icons"), new F4IconProvider());
    engine.rootContext()->setContextProperty(QStringLiteral("testPlayback"),
                                              &controller);
    engine.rootContext()->setContextProperty(QStringLiteral("testIcons"),
                                              &icons);
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import ZoinGallery 1.0
        Item {
            id: fixture
            objectName: "videoPixelGridTestRoot"
            width: 780
            height: 420
            property Item subtitleLeaf
            property bool showReference: false
            Binding {
                target: fixture.subtitleLeaf
                when: fixture.showReference
                property: "text"
                value: "- It's nine o'clock.<br>- <i>And?</i>"
            }
            Binding {
                target: fixture.subtitleLeaf
                when: fixture.showReference
                property: "textFormat"
                value: Text.StyledText
            }
            GalleryViewer {
                objectName: "videoPixelGridViewer"
                anchors.fill: parent
                devicePixelRatio: 1.75
                session: testVideoSession
                managedPresentation: true
                videoPlaybackMode: "manual"
                videoIconSources: ({
                    keyboard: testIcons.rasterizedLucideSource("keyboard", 18, 1.75, "white"),
                    audio: testIcons.rasterizedLucideSource("audio-lines", 18, 1.75, "white"),
                    captions: testIcons.rasterizedLucideSource("captions", 18, 1.75, "white"),
                    play: testIcons.rasterizedLucideSource(
                        "play", 18, 1.75, Qt.rgba(0.95, 0.96, 0.97, 1)),
                    pause: testIcons.rasterizedLucideSource(
                        "pause", 18, 1.75, Qt.rgba(0.95, 0.96, 0.97, 1)),
                    loop: testIcons.rasterizedLucideSource(
                        "repeat", 18, 1.75, Qt.rgba(0.95, 0.96, 0.97, 1)),
                    muted: testIcons.rasterizedLucideSource(
                        "volume-x", 18, 1.75, Qt.rgba(0.95, 0.96, 0.97, 1)),
                    sound: testIcons.rasterizedLucideSource(
                        "volume-2", 18, 1.75, Qt.rgba(0.95, 0.96, 0.97, 1))
                })
            }
        }
    )", QUrl(QStringLiteral("qrc:/gallery-video-pixel-grid-test.qml")));
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *root = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(root);

    QQuickWindow window;
    window.setColor(Qt::black);
    window.resize(780, 420);
    root->setParentItem(window.contentItem());
    const auto destroyViewer = qScopeGuard([&] { object.reset(); });
    window.show();
    QTRY_VERIFY(window.isExposed());
    if (qAbs(window.devicePixelRatio() - qreal(1.75)) >= 0.001)
        QSKIP("Run this regression with QT_SCALE_FACTOR=1.75");
    auto *viewer = root->findChild<QQuickItem *>("videoPixelGridViewer");
    QVERIFY(viewer);
    auto *viewport = viewer->property("flickableArea").value<QQuickItem *>();
    QVERIFY(viewport);
    QQuickItem *videoSurface = nullptr;
    QTRY_VERIFY((videoSurface = root->findChild<QQuickItem *>("galleryVideoPlaybackSurface")));
    // Inject deterministic status/time into the actual viewer overlay, not a
    // standalone control tree that would miss inherited flight transforms.
    videoSurface->setProperty("controller", QVariant::fromValue<QObject *>(&controller));
    QTest::qWait(100); // Let the video source controller settle its empty poster state.
    viewport->setProperty("originalSize", QSizeF(1200 / 1.75, 800 / 1.75));
    QVERIFY(QMetaObject::invokeMethod(viewport, "zoomToFit", Q_ARG(QVariant, true)));
    auto *viewerImage = viewport->property("image").value<QQuickItem *>();
    QVERIFY(viewerImage);
    QTRY_VERIFY_WITH_TIMEOUT(viewerImage->width() > 1 && viewerImage->height() > 1, 3000);

    QQuickItem *playIcon = visualItemWithObjectName(
        window.contentItem(), QStringLiteral("galleryVideoPlayButtonIcon"));
    QQuickItem *muteIcon = visualItemWithObjectName(
        window.contentItem(), QStringLiteral("galleryVideoMuteButtonIcon"));
    QVERIFY(playIcon && muteIcon);
    const QColor tint = QColor::fromRgbF(0.95, 0.96, 0.97, 1);
    const auto iconSource = [&](const QString &name) {
        return icons.rasterizedLucideSource(name, 18, 1.75, tint);
    };
    QTRY_COMPARE(playIcon->property("source").toUrl(),
                 iconSource(QStringLiteral("play")));
    QTRY_COMPARE(muteIcon->property("source").toUrl(),
                 iconSource(QStringLiteral("volume-x")));
    const auto videoItem = [&](const QString &name) {
        return visualItemWithObjectName(window.contentItem(), name);
    };
    auto *bar = videoItem(QStringLiteral("galleryVideoControlsBar"));
    auto *volumeProgress = videoItem(QStringLiteral("galleryVideoVolumeProgress"));
    auto *volumeHandle = videoItem(QStringLiteral("galleryVideoVolumeHandle"));
    QVERIFY(bar && volumeProgress && volumeHandle);
    QCOMPARE(volumeProgress->property("color").value<QColor>(), QColor("#a1a5aa"));
    QCOMPARE(volumeHandle->property("color").value<QColor>(), QColor("#b7bbc0"));
    const auto centerY = [&](QQuickItem *item) {
        return item->mapToItem(window.contentItem(), QPointF(0, item->height() / 2)).y();
    };
    for (const QString &name : {QStringLiteral("galleryVideoSeekTrack"),
                                QStringLiteral("galleryVideoSeekHandle"),
                                QStringLiteral("galleryVideoVolumeTrack"),
                                QStringLiteral("galleryVideoVolumeHandle")}) {
        auto *item = videoItem(name);
        QVERIFY(item);
        const qreal offsetPx = (centerY(item) - centerY(bar)) * window.devicePixelRatio();
        QVERIFY2(qAbs(offsetPx) <= 0.501,
                 qPrintable(QStringLiteral("%1 center offset is %2 physical px")
                                .arg(name).arg(offsetPx)));
    }
    auto *spinner = videoItem(QStringLiteral("galleryViewerBusyIndicator"));
    QVERIFY(spinner && !spinner->isVisible());
    controller.state = QStringLiteral("loading");
    emit controller.changed();
    QTRY_VERIFY(spinner->isVisible());
    controller.state = QStringLiteral("ready");
    controller.playing = true;
    emit controller.changed();
    QVERIFY(spinner->isVisible());
    controller.playing = false;
    emit controller.changed();
    QTRY_VERIFY(!spinner->isVisible());
    controller.state = QStringLiteral("failed");
    const auto volumePixel = [&](const QImage &image) {
        const QPointF sample = volumeProgress->mapToItem(window.contentItem(),
            QPointF(volumeProgress->width() / 2, volumeProgress->height() / 2));
        return image.pixelColor(qRound(sample.x() * window.devicePixelRatio()),
                                qRound(sample.y() * window.devicePixelRatio()));
    };
    QTest::qWait(50);
    const QImage mutedCapture = window.grabWindow();
    QVERIFY(!mutedCapture.isNull());
    QCOMPARE(volumePixel(mutedCapture), QColor("#a1a5aa"));
    controller.playing = true;
    controller.muted = false;
    emit controller.changed();
    QTRY_COMPARE(playIcon->property("source").toUrl(),
                 iconSource(QStringLiteral("pause")));
    QTRY_COMPARE(muteIcon->property("source").toUrl(),
                 iconSource(QStringLiteral("volume-2")));
    QCOMPARE(volumeProgress->property("color").value<QColor>(), QColor("#75b9ff"));
    QCOMPARE(volumeHandle->property("color").value<QColor>(), QColor("#d4e9ff"));
    QTest::qWait(100);

    QQuickItem *loopButton = visualItemWithObjectName(
        window.contentItem(), QStringLiteral("galleryVideoLoopButton"));
    QVERIFY(loopButton);
    auto *volume = visualItemWithObjectName(window.contentItem(),
        QStringLiteral("galleryVideoVolumeControl"));
    QVERIFY(volume);
    QVERIFY(loopButton->mapToItem(window.contentItem(), QPointF{}).x()
            > volume->mapToItem(window.contentItem(), QPointF(volume->width(), 0)).x());
    auto *loopIcon = visualItemWithObjectName(window.contentItem(),
        QStringLiteral("galleryVideoLoopButtonIcon"));
    QVERIFY(loopIcon);
    QTRY_COMPARE(loopIcon->property("source").toUrl(), iconSource(QStringLiteral("repeat")));
    controller.toggleLoop();
    QTRY_COMPARE(loopButton->property("color").value<QColor>(), QColor("#285e87"));

    QList<QQuickItem *> items;
    const auto collect = [&](auto &&self, QQuickItem *parent) -> void {
        for (QQuickItem *child : parent->childItems()) {
            if (child->isVisible()
                && child->objectName().startsWith(QStringLiteral("galleryVideo"))) {
                items.append(child);
            }
            self(self, child);
        }
    };
    collect(collect, window.contentItem());
    QVERIFY2(items.size() >= 18,
             qPrintable(QStringLiteral("Only %1 named video surface items were visible")
                            .arg(items.size())));
    const qreal dpr = window.devicePixelRatio();
    auto *pixelGrid = ZoinGallery::PixelGridContext::forWindow(&window);
    QVERIFY(pixelGrid);
    const auto checkGrid = [&](bool leavesOnly = false) {
      for (QQuickItem *item : items) {
        if (leavesOnly && item != playIcon && item != muteIcon
                && item->objectName() != QStringLiteral("galleryVideoTimeText")
                && item->objectName() != QStringLiteral("galleryVideoStatusText"))
            continue;
        const QPointF origin = item->mapToItem(window.contentItem(), QPointF{});
        const QString detail = QStringLiteral("%1 physical=(%2,%3) size=(%4,%5)")
            .arg(item->objectName())
            .arg(origin.x() * dpr, 0, 'f', 6)
            .arg(origin.y() * dpr, 0, 'f', 6)
            .arg(item->width() * dpr, 0, 'f', 6)
            .arg(item->height() * dpr, 0, 'f', 6);
        QString ancestry;
        for (QQuickItem *parent = item; parent; parent = parent->parentItem()) {
            ancestry += QStringLiteral("\n%1 local=(%2,%3) size=(%4,%5) dpr=%6")
                .arg(parent->objectName()).arg(parent->x()).arg(parent->y())
                .arg(parent->width()).arg(parent->height())
                .arg(parent->property("devicePixelRatio").toReal());
        }
        for (qreal coordinate : {origin.x() * dpr, origin.y() * dpr,
                                 item->width() * dpr, item->height() * dpr}) {
            QVERIFY2(qAbs(coordinate - qRound(coordinate)) < 0.001,
                     qPrintable(detail + ancestry));
        }
        QCOMPARE(item->mapToItem(window.contentItem(), QPointF(1, 0)) - origin,
                 QPointF(1, 0));
        QCOMPARE(item->mapToItem(window.contentItem(), QPointF(0, 1)) - origin,
                 QPointF(0, 1));
      }
    };
    checkGrid();

    root->setPosition(QPointF(0.3, 0.2));
    QTest::qWait(40);
    pixelGrid->flush(); // Settle the offscreen scene before measuring leaf coordinates.
    checkGrid(true);
    root->setPosition(QPointF(0, 0));
    QTest::qWait(40);
    pixelGrid->flush();
    checkGrid();

    const QImage beforeFlight = window.grabWindow();
    QVERIFY(!beforeFlight.isNull());
    QVERIFY(viewer->setProperty("transitionSourceGeometry", QRectF(36, 54, 140, 90)));
    QVERIFY(viewer->setProperty("transitionHasGeometry", true));
    QVERIFY(viewer->setProperty("externalPresentationMoving", true));
    for (qreal progress : {0.85, 0.65, 0.25, 0.65, 0.85}) {
        QVERIFY(viewer->setProperty("transitionProgress", progress));
        QTRY_VERIFY_WITH_TIMEOUT(viewport->property("geometryFlight").toBool(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(viewport->scale() < 1, 3000);
        QCOMPARE(videoSurface->width(), qreal(780));
        QCOMPARE(videoSurface->height(), qreal(420));
        checkGrid();
    }
    viewer->setProperty("transitionProgress", 1.0);
    viewer->setProperty("transitionHasGeometry", false);
    viewer->setProperty("externalPresentationMoving", false);
    QTRY_COMPARE_WITH_TIMEOUT(viewport->scale(), qreal(1), 1000);
    checkGrid();

    QTest::qWait(100);
    const QImage capture = window.grabWindow();
    QVERIFY(!capture.isNull());
    QCOMPARE(volumePixel(capture), QColor("#75b9ff"));
    auto *videoShader = videoItem(QStringLiteral("galleryViewerImageShader"));
    QVERIFY(videoShader);
    // The offscreen platform cannot request native EDR. Exercise both
    // presentation states in the actual control tree at its fractional DPR.
    QVERIFY(videoShader->setProperty("nativeVideoActive", true));
    QTest::qWait(40);
    checkGrid();
    const QImage edr = window.grabWindow();
    QVERIFY(!edr.isNull());
    QVERIFY(videoShader->setProperty("nativeVideoActive", false));
    QTest::qWait(40);
    checkGrid();
    const QString capturePath = qEnvironmentVariable(
        "F4_GALLERY_VIDEO_CONTROLS_CAPTURE");
    if (!capturePath.isEmpty()) {
        QVERIFY(beforeFlight.save(capturePath + QStringLiteral(".before.png")));
        QVERIFY(mutedCapture.save(capturePath + QStringLiteral(".muted.png")));
        QVERIFY(capture.save(capturePath));
    }
    for (const QString &name : {QStringLiteral("galleryVideoPlayButtonIcon"),
                                QStringLiteral("galleryVideoTimeText"),
                                QStringLiteral("galleryVideoLoopButtonIcon"),
                                QStringLiteral("galleryVideoMuteButtonIcon"),
                                QStringLiteral("galleryVideoStatusText")}) {
        QQuickItem *item = visualItemWithObjectName(window.contentItem(), name);
        QVERIFY(item && item->isVisible());
        const QPointF origin = item->mapToItem(window.contentItem(), QPointF{});
        const QRect rect(qRound(origin.x() * dpr), qRound(origin.y() * dpr),
                         qRound(item->width() * dpr),
                         qRound(item->height() * dpr));
        QVERIFY2(capture.rect().contains(rect), qPrintable(name));
        const QImage leaf = capture.copy(rect);
        QVERIFY2(exactImageDifference(leaf, beforeFlight.copy(rect)).isEmpty(),
                 qPrintable(name + QStringLiteral(" changed after flight reversal")));
        QVERIFY2(exactImageDifference(leaf, edr.copy(rect)).isEmpty(),
                 qPrintable(name + QStringLiteral(" changed with the video output format")));
        QSet<QRgb> colors;
        for (int y = 0; y < leaf.height(); ++y) {
            for (int x = 0; x < leaf.width(); ++x)
                colors.insert(leaf.pixel(x, y));
        }
        QVERIFY2(colors.size() > 1,
                 qPrintable(name + QStringLiteral(" rendered no visible content")));
    }

    auto *audioButton = videoItem(QStringLiteral("galleryVideoAudioTrackButton"));
    auto *subtitleButton = videoItem(QStringLiteral("galleryVideoSubtitleTrackButton"));
    QVERIFY(audioButton && subtitleButton);
    QVERIFY(!audioButton->isVisible());
    QVERIFY(!subtitleButton->isVisible());
    controller.audioTracks = {QStringLiteral("Original")};
    controller.subtitleTracks = {QStringLiteral("English")};
    emit controller.changed();
    QVERIFY(!audioButton->isVisible());
    QTRY_VERIFY(subtitleButton->isVisible());
    controller.audioTracks.append(QStringLiteral("Dub"));
    controller.subtitleTracks.append(QStringLiteral("English (SDH)"));
    controller.state = QStringLiteral("ready");
    controller.subtitleText = QStringLiteral("- It's nine o'clock.\n- {\\i1}And?{\\i0}");
    controller.activeSubtitleTrack = 0;
    emit controller.changed();
    auto *frames = videoSurface->findChild<QObject *>("galleryVideoFrameSource");
    QVERIFY(frames);
    auto *sink = frames->property("sink").value<QVideoSink *>();
    QVERIFY(sink);
    QImage video(64, 48, QImage::Format_RGBA8888);
    video.fill(QColor("#374e61"));
    sink->setVideoFrame(QVideoFrame(video));
    QTRY_VERIFY(audioButton->isVisible());
    const auto checkRenderedLeaves = [&](const QStringList &names, const QString &suffix) {
        const QImage frame = window.grabWindow();
        QVERIFY(!frame.isNull());
        if (!capturePath.isEmpty())
            QVERIFY(frame.save(capturePath + suffix));
        for (const auto &name : names) {
            auto *item = videoItem(name);
            QVERIFY2(item && item->isVisible(), qPrintable(name));
            const QPointF origin = item->mapToItem(window.contentItem(), QPointF{});
            const QPointF physical = origin * dpr;
            const QString detail = QStringLiteral("%1 is at (%2, %3) physical pixels")
                .arg(name).arg(physical.x()).arg(physical.y());
            QVERIFY2(qAbs(physical.x() - qRound(physical.x())) < 0.001
                        && qAbs(physical.y() - qRound(physical.y())) < 0.001,
                     qPrintable(detail));
            QCOMPARE(item->mapToItem(window.contentItem(), {1, 0}) - origin, QPointF(1, 0));
            QCOMPARE(item->mapToItem(window.contentItem(), {0, 1}) - origin, QPointF(0, 1));
            const QRect area(qRound(physical.x()), qRound(physical.y()),
                             qRound(item->width() * dpr), qRound(item->height() * dpr));
            QVERIFY(frame.rect().contains(area));
            int bright = 0;
            for (int y = area.top(); y <= area.bottom(); ++y)
                for (int x = area.left(); x <= area.right(); ++x)
                    bright += qGray(frame.pixel(x, y)) > 130;
            QVERIFY2(bright > 4, qPrintable(name + QStringLiteral(" rendered no text")));
        }
    };
    auto *subtitle = videoItem(QStringLiteral("galleryVideoSubtitleText"));
    QVERIFY(subtitle);
    QTRY_VERIFY(subtitle->isVisible());
    QCOMPARE(subtitle->property("lineCount").toInt(), 2);
    checkRenderedLeaves({QStringLiteral("galleryVideoAudioTrackButtonIcon"),
                         QStringLiteral("galleryVideoSubtitleTrackButtonIcon"),
                         QStringLiteral("galleryVideoSubtitleText"),
                         QStringLiteral("galleryVideoMuteButtonIcon"),
                         QStringLiteral("galleryVideoTimeText")}, QStringLiteral(".tracks.png"));
    const auto grabSubtitle = [&] {
        const QPointF origin = subtitle->mapToScene({}) * dpr;
        return window.grabWindow().copy(QRect(origin.toPoint(), (subtitle->size() * dpr).toSize()));
    };
    const QImage decodedCue = grabSubtitle();
    root->setProperty("subtitleLeaf", QVariant::fromValue(subtitle));
    root->setProperty("showReference", true);
    QCOMPARE(subtitle->property("lineCount").toInt(), 2);
    const QString subtitleDifference = exactImageDifference(decodedCue, grabSubtitle());
    QVERIFY2(subtitleDifference.isEmpty(), qPrintable(subtitleDifference));
    root->setProperty("showReference", false);
    viewer->forceActiveFocus();
    QTRY_VERIFY(viewer->hasActiveFocus());
    const auto shiftCaption = [&](Qt::Key arrow, Qt::KeyboardModifiers extra = Qt::NoModifier) {
        QTest::keyClick(&window, arrow, Qt::ControlModifier | Qt::ShiftModifier | extra);
    };
    const qreal originalY = subtitle->mapToScene({}).y() * dpr;
    shiftCaption(Qt::Key_Up);
    const qreal raisedY = subtitle->mapToScene({}).y() * dpr;
    QCOMPARE(qRound(raisedY), qRound(originalY - videoSurface->height() * dpr / 100));
    QCOMPARE(controller.subtitleOffsetPercent, -1);
    checkRenderedLeaves({"galleryVideoSubtitleText"}, ".subtitle-raised.png");
    const QString shiftedDifference = exactImageDifference(decodedCue, grabSubtitle());
    QVERIFY2(shiftedDifference.isEmpty(), qPrintable(shiftedDifference));
    shiftCaption(Qt::Key_Down, Qt::KeypadModifier);
    QCOMPARE(subtitle->mapToScene({}).y() * dpr, originalY);
    QCOMPARE(controller.subtitleOffsetPercent, 0);
    controller.subtitleText = QStringLiteral(R"({\an8}Top caption)");
    emit controller.changed();
    QCOMPARE(subtitle->property("horizontalAlignment").toInt(), int(Qt::AlignHCenter));
    QCOMPARE(subtitle->y() * dpr, qreal(qRound(12 * dpr)));
    checkRenderedLeaves({"galleryVideoSubtitleText"}, ".subtitle-top.png");
    for (int i = 0; i < 8; ++i)
        shiftCaption(Qt::Key_Up);
    QCOMPARE(subtitle->y(), 0);
    shiftCaption(Qt::Key_Down);
    QVERIFY(subtitle->y() > 0);
    const int remaining = -controller.subtitleOffsetPercent;
    for (int i = 0; i < remaining; ++i)
        shiftCaption(Qt::Key_Down);
    QCOMPARE(controller.subtitleOffsetPercent, 0);
    root->forceActiveFocus();
    QVERIFY(!viewer->hasActiveFocus());
    shiftCaption(Qt::Key_Down);
    QCOMPARE(controller.subtitleOffsetPercent, 0);
    viewer->forceActiveFocus();
    controller.subtitleText = QStringLiteral(R"({\an6}Right caption)");
    emit controller.changed();
    QCOMPARE(subtitle->property("horizontalAlignment").toInt(), int(Qt::AlignRight));
    QVERIFY(qAbs((subtitle->y() + subtitle->height() / 2 - videoSurface->height() / 2) * dpr) <= 0.501);
    checkRenderedLeaves({"galleryVideoSubtitleText"}, ".subtitle-middle.png");
    controller.setProperty("subtitleOffsetPercent", 100);
    const qreal bottom = subtitle->y();
    QCOMPARE(qRound((bottom + subtitle->height()) * dpr), qRound(videoSurface->height() * dpr));
    shiftCaption(Qt::Key_Up);
    QVERIFY(subtitle->y() < bottom);
    controller.setProperty("subtitleOffsetPercent", 0);
    const auto click = [&](QQuickItem *item) {
        QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
            item->mapToItem(window.contentItem(), {item->width() / 2, item->height() / 2}).toPoint());
    };
    auto *keyboardButton = videoItem("galleryVideoKeyboardButton");
    QVERIFY(keyboardButton && keyboardButton->isVisible());
    QVERIFY(!keyboardButton->property("checked").toBool());
    click(keyboardButton);
    QTRY_VERIFY(keyboardButton->property("checked").toBool());
    checkRenderedLeaves({"galleryVideoKeyboardButtonIcon"}, ".arrow-keys-seek.png");
    auto *keyboardBackground = keyboardButton->property("background").value<QQuickItem *>();
    QVERIFY(keyboardBackground);
    QCOMPARE(keyboardBackground->property("color").value<QColor>(), QColor("#285e87"));
    viewer->forceActiveFocus();
    const auto beforeArrowSeek = controller.position;
    QTest::keyClick(&window, Qt::Key_Right);
    QCOMPARE(controller.position, beforeArrowSeek + 5000);
    QTest::keyClick(&window, Qt::Key_Left, Qt::KeypadModifier);
    QCOMPARE(controller.position, beforeArrowSeek);
    QTest::keyClick(&window, Qt::Key_Slash);
    QTRY_VERIFY(!keyboardButton->property("checked").toBool());
    QTest::keyClick(&window, Qt::Key_Slash);
    QTRY_VERIFY(keyboardButton->property("checked").toBool());
    click(keyboardButton);
    QTRY_VERIFY(!keyboardButton->property("checked").toBool());
    viewer->forceActiveFocus();
    auto *seek = videoItem(QStringLiteral("galleryVideoSeekControl"));
    auto *handle = videoItem(QStringLiteral("galleryVideoSeekHandle"));
    auto *track = videoItem(QStringLiteral("galleryVideoSeekTrack"));
    QVERIFY(handle && track && !seek->hasActiveFocus());
    const qreal idleDiameter = handle->width();
    const auto trackSample = (track->mapToScene({track->width() - 8, track->height() / 2}) * dpr).toPoint();
    const auto idleTrackColor = window.grabWindow().pixelColor(trackSample);
    click(seek);
    QTRY_VERIFY(seek->hasActiveFocus());
    QVERIFY(handle->width() > idleDiameter);
    QCOMPARE(handle->height(), handle->width());
    const QPointF handleOrigin = handle->mapToScene({}) * dpr;
    QCOMPARE(handleOrigin, QPointF(handleOrigin.toPoint()));
    const auto focusedFrame = window.grabWindow();
    QCOMPARE(focusedFrame.pixelColor(trackSample), idleTrackColor);
    if (!capturePath.isEmpty())
        QVERIFY(focusedFrame.save(capturePath + ".seek-focus.png"));
    QVERIFY(seek->property("retainsFocusOnShellRefresh").toBool());
    const auto initialTime = controller.position;
    QTest::keyClick(&window, Qt::Key_Right);
    QCOMPARE(controller.position, initialTime + 5000);
    QTest::keyClick(&window, Qt::Key_Left);
    QCOMPARE(controller.position, initialTime);
    QTest::keyClick(&window, Qt::Key_Right, Qt::KeypadModifier);
    QCOMPARE(controller.position, initialTime + 5000);
    QCOMPARE(audioButton->width(), subtitleButton->width());
    const auto compactWidth = audioButton->width();
    controller.audioLanguage = "RU";
    controller.subtitleLanguage = "EN";
    emit controller.changed();
    QTRY_VERIFY(audioButton->width() > compactWidth);
    QCOMPARE(audioButton->width(), subtitleButton->width());
    checkRenderedLeaves({"galleryVideoAudioTrackButtonLanguage", "galleryVideoSubtitleTrackButtonLanguage",
                         "galleryVideoAudioTrackButtonIcon", "galleryVideoSubtitleTrackButtonIcon"}, ".languages.png");
    click(audioButton);
    QQuickItem *dub = nullptr;
    QTRY_VERIFY((dub = videoItem(QStringLiteral("galleryVideoTrackOption1"))) && dub->isVisible());
    checkRenderedLeaves({QStringLiteral("galleryVideoTrackCheck0"),
                         QStringLiteral("galleryVideoTrackOptionText0"),
                         QStringLiteral("galleryVideoTrackOptionText1")}, QStringLiteral(".audio-menu.png"));
    click(dub);
    QTRY_COMPARE(controller.activeAudioTrack, 1);
    click(subtitleButton);
    QQuickItem *off = nullptr;
    QTRY_VERIFY((off = videoItem(QStringLiteral("galleryVideoTrackOption0"))) && off->isVisible());
    checkRenderedLeaves({QStringLiteral("galleryVideoTrackCheck1"),
                         QStringLiteral("galleryVideoTrackOptionText0"),
                         QStringLiteral("galleryVideoTrackOptionText1"),
                         QStringLiteral("galleryVideoTrackOptionText2")}, QStringLiteral(".subtitle-menu.png"));
    click(off);
    QTRY_COMPARE(controller.activeSubtitleTrack, -1);
    QTRY_COMPARE(subtitleButton->width(), compactWidth);
    QTRY_VERIFY(!videoItem(QStringLiteral("galleryVideoSubtitleText"))->isVisible());

    auto *resume = videoItem("galleryVideoResumeButton");
    QVERIFY(resume && !resume->isVisible());
    controller.resumePosition = 7500;
    emit controller.changed();
    QTRY_VERIFY(resume->isVisible());
    QVERIFY(resume->x() >= loopButton->x() + loopButton->width());
    checkRenderedLeaves({"galleryVideoResumeButtonIcon", "galleryVideoResumeButtonLabel"}, ".resume.png");
    window.resize(180, 420);
    root->setWidth(180);
    QTRY_COMPARE(videoSurface->width(), qreal(180));
    const auto sceneRect = [&](QQuickItem *item) {
        return item->mapRectToItem(window.contentItem(), item->boundingRect());
    };
    const QList controls{resume, audioButton, subtitleButton, keyboardButton, loopButton,
        videoItem(QStringLiteral("galleryVideoPlayButton")),
        videoItem(QStringLiteral("galleryVideoMuteButton"))};
    for (qsizetype i = 0; i < controls.size(); ++i) {
        const QRectF area = sceneRect(controls[i]);
        QVERIFY2(window.contentItem()->boundingRect().contains(area),
                 qPrintable(QStringLiteral("%1 is outside the 180-point viewer at (%2, %3)")
                     .arg(controls[i]->objectName()).arg(area.x() * dpr).arg(area.y() * dpr)));
        for (qsizetype j = 0; j < i; ++j)
            QVERIFY2(!area.intersects(sceneRect(controls[j])),
                     qPrintable(controls[i]->objectName() + QStringLiteral(" overlaps ")
                         + controls[j]->objectName()));
    }
    checkRenderedLeaves({QStringLiteral("galleryVideoAudioTrackButtonIcon"),
                         QStringLiteral("galleryVideoSubtitleTrackButtonIcon"),
                         QStringLiteral("galleryVideoTimeText"),
                         QStringLiteral("galleryVideoKeyboardButtonIcon"),
                         QStringLiteral("galleryVideoPlayButtonIcon"),
                         QStringLiteral("galleryVideoLoopButtonIcon"),
                         QStringLiteral("galleryVideoMuteButtonIcon")}, QStringLiteral(".narrow.png"));
    checkRenderedLeaves({"galleryVideoResumeButtonIcon", "galleryVideoResumeButtonLabel"}, ".resume-narrow.png");
    click(resume);
    QTRY_VERIFY(!resume->isVisible());
    QCOMPARE(controller.position, 7500);
    QVERIFY(!videoItem(QStringLiteral("galleryVideoTimeText"))->property("truncated").toBool());
    click(audioButton);
    QTRY_VERIFY((dub = videoItem(QStringLiteral("galleryVideoTrackOption1"))) && dub->isVisible());
    QTest::keyClick(&window, Qt::Key_Up);
    QTest::keyClick(&window, Qt::Key_Return);
    QTRY_COMPARE(controller.activeAudioTrack, 0);
    QDir().mkpath(QStringLiteral(".diagnostics"));
}

void F4QuickViewSurfaceTests::galleryVideoSurfaceCapturesClicksAndDoubleClickCloses()
{
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":"));
    ZoinGallery::GalleryRuntime::registerTypes();
    TestVideoPlaybackController controller;
    engine.rootContext()->setContextProperty(QStringLiteral("testPlayback"),
                                              &controller);
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import ZoinGallery 1.0
        Item {
            id: root
            width: 320
            height: 240
            property int closeRequests: 0
            FlickableZoomable {
                anchors.fill: parent
                active: true
                videoMode: true
                onCloseRequested: root.closeRequests++
            }
            GalleryVideoPlaybackSurface {
                anchors.fill: parent
                controller: testPlayback
            }
        }
    )", QUrl(QStringLiteral("qrc:/gallery-video-click-test.qml")));
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *root = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(root);
    QVERIFY(root->findChild<QQuickItem *>(
        QStringLiteral("galleryViewerPointerArea")));
    auto *wheelOverlay = new ViewerWheelArea(root);
    wheelOverlay->setSize(QSizeF(320, 240));
    wheelOverlay->setZ(3);

    QQuickWindow window;
    window.resize(320, 240);
    root->setParentItem(window.contentItem());
    window.show();
    QTRY_VERIFY(window.isExposed());

    const QPoint videoPoint(160, 110);
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, videoPoint);
    QCoreApplication::processEvents();
    QCOMPARE(root->property("closeRequests").toInt(), 0);
    QCOMPARE(controller.playPauseCalls, 0);

    QTest::mouseDClick(&window, Qt::LeftButton, Qt::NoModifier, videoPoint);
    QTRY_COMPARE(root->property("closeRequests").toInt(), 1);
    QCOMPARE(controller.playPauseCalls, 0);
}

void F4QuickViewSurfaceTests::galleryVideoControlsReceiveMouseClicks()
{
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":"));
    TestVideoPlaybackController controller;
    engine.rootContext()->setContextProperty(QStringLiteral("testPlayback"),
                                              &controller);
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import ZoinGallery 1.0
        Item {
            width: 320
            height: 240
            GalleryVideoPlaybackSurface {
                anchors.fill: parent
                controller: testPlayback
            }
        }
    )", QUrl(QStringLiteral("qrc:/gallery-video-controls-click-test.qml")));
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *root = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(root);
    auto *wheelOverlay = new ViewerWheelArea(root);
    wheelOverlay->setSize(QSizeF(320, 240));
    wheelOverlay->setZ(3);

    QQuickWindow window;
    window.resize(320, 240);
    root->setParentItem(window.contentItem());
    window.show();
    QTRY_VERIFY(window.isExposed());

    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                      QPoint(28, 211));
    QTRY_COMPARE(controller.playPauseCalls, 1);

    auto *seekTrack = visualItemWithObjectName(root, "galleryVideoSeekTrack");
    auto *mute = visualItemWithObjectName(root, "galleryVideoMuteButton");
    QVERIFY(seekTrack && mute);
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                      seekTrack->mapToScene({seekTrack->width() * 0.72, 2}).toPoint());
    QVERIFY(controller.position > 12000 && controller.position < 14000);

    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                      mute->mapToScene({18, 18}).toPoint());
    QTRY_VERIFY(!controller.muted);
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(292, 211));
    QTRY_VERIFY(controller.looping);
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(292, 211));
    QTRY_VERIFY(!controller.looping);
}

void F4QuickViewSurfaceTests::focusedVideoSeekSurvivesShellRefresh()
{
    const QString path = QFINDTESTDATA("../../../third_party/ZoinGallery/tests/data/gallery-video-tracks.mkv");
    QVERIFY(!path.isEmpty());
    QuickViewFixture fixture(shellScene(), false, true);
    QVERIFY(fixture.window);
    fixture.window->requestActivate();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window->isActive(), 3000);
    ZoinGallery::RuntimeOptions options;
    options.enableVideoPlayback = true;
    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine, options);
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    auto *session = runtime->createExternalSession("video-seek-focus");
    QList<QVariant> catalog;
    for (int index = 0; index < 2; ++index)
        catalog.append(QVariantMap{{"entryId", QString::number(index)}, {"index", index},
            {"name", "video.mkv"}, {"localPath", path}, {"isImage", true}, {"thumbnailKind", "video"}});
    QVERIFY(session->applyExternalCatalog(catalog, 1));
    QVERIFY(session->applyExternalState("0", 0, {}, 1));
    session->setViewerOpen(true);
    fixture.gallery.showViewer(QUrl("qrc:/F4QtHost/qml/GalleryViewerHost.qml"), session);
    QQuickItem *surface = nullptr;
    QTRY_VERIFY((surface = fixture.item("galleryVideoPlaybackSurface")));
    TestVideoPlaybackController controller;
    surface->setProperty("controller", QVariant::fromValue<QObject *>(&controller));
    auto *seek = fixture.item("galleryVideoSeekControl");
    QVERIFY(seek);
    QTRY_VERIFY(seek->isVisible() && seek->width() > 1);
    // The 175% controls case covers pointer and arrow seeking. Keep this test
    // focused on whether a shell refresh preserves an already-focused seek
    // control; synthetic mouse activation is flaky on Intel macOS CI.
    seek->forceActiveFocus();
    QTRY_VERIFY(seek->hasActiveFocus());
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "restoreSurfaceFocus"));
    QCOMPARE(fixture.window->activeFocusItem(), seek);
    // The video surface is loaded asynchronously; settle its geometry and
    // FocusScope binding before synthesizing the shortcut that exercises it.
    QTRY_VERIFY_WITH_TIMEOUT(surface->height() > 1, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(surface->property("viewerHasFocus").toBool(), 3000);
    const auto position = controller.position;
    controller.subtitleTracks = {QStringLiteral("English")};
    controller.selectSubtitleTrack(0);
    QVERIFY(controller.subtitleText.isEmpty());
    // WindowShortcut activation also depends on the window being active and
    // the surface's complete QML enablement binding (including the track
    // popup state), not only viewer focus.
    fixture.window->requestActivate();
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window->isActive(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(surface->property("keyboardShortcutsEnabled").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window->activeFocusItem() == seek, 3000);
    QObject *subtitleOffsetShortcut = nullptr;
    for (QObject *candidate : surface->findChildren<QObject *>()) {
        if (candidate->property("portableText").toString()
            == QStringLiteral("Ctrl+Shift+Down")) {
            subtitleOffsetShortcut = candidate;
            break;
        }
    }
    QVERIFY(subtitleOffsetShortcut);
    QVERIFY(subtitleOffsetShortcut->property("enabled").toBool());
    QSignalSpy shortcutActivated(subtitleOffsetShortcut, SIGNAL(activated()));
    QSignalSpy shortcutActivatedAmbiguously(
        subtitleOffsetShortcut, SIGNAL(activatedAmbiguously()));
    QVERIFY(shortcutActivated.isValid());
    QVERIFY(shortcutActivatedAmbiguously.isValid());
    // The viewer's Binding can reapply its session controller while the
    // asynchronous video surface settles. Restore the fake controller after
    // those event-loop waits so the shortcut's effect is observed here.
    surface->setProperty("controller", QVariant::fromValue<QObject *>(&controller));
    QCOMPARE(surface->property("controller").value<QObject *>(), &controller);
    // Qt maps ControlModifier to Command on macOS; this matches QML's Ctrl shortcut.
    const auto subtitleOffsetModifiers = Qt::ControlModifier | Qt::ShiftModifier;
    QTest::keyClick(fixture.window, Qt::Key_Down, subtitleOffsetModifiers);
    QTRY_VERIFY_WITH_TIMEOUT(shortcutActivated.count()
                                 + shortcutActivatedAmbiguously.count() > 0,
                             1000);
    QCOMPARE(shortcutActivatedAmbiguously.count(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(controller.subtitleOffsetPercent, 1, 1000);
    QCOMPARE(fixture.window->activeFocusItem(), seek);
    QCOMPARE(controller.position, position);
    controller.selectSubtitleTrack(-1);
    QTest::keyClick(fixture.window, Qt::Key_Down, subtitleOffsetModifiers);
    QTRY_COMPARE_WITH_TIMEOUT(controller.subtitleOffsetPercent, 1, 1000);
    QCOMPARE(fixture.item("embeddedGalleryViewer")->property("presentedIndex").toInt(), 0);
    auto *viewer = fixture.item("embeddedGalleryViewer");
    seek->setFocus(false);
    viewer->forceActiveFocus();
    QVERIFY(viewer->hasActiveFocus());
    QVERIFY(!seek->hasActiveFocus());
    auto *viewport = viewer->property("flickableArea").value<QQuickItem *>();
    QVERIFY(viewport);
    QVERIFY(QMetaObject::invokeMethod(viewport, "zoomToFit", Q_ARG(QVariant, true)));
    QTRY_VERIFY(viewport->property("zoomFitView").toBool());
    QTest::keyClick(fixture.window, Qt::Key_Slash);
    QTRY_VERIFY(controller.arrowKeysSeek);
    QTest::keyClick(fixture.window, Qt::Key_Right);
    QCOMPARE(controller.position, position + 5000);
    QCOMPARE(viewer->property("presentedIndex").toInt(), 0);
    QTest::keyClick(fixture.window, Qt::Key_Slash);
    QTRY_VERIFY(!controller.arrowKeysSeek);
    QSignalSpy navigation(viewer, SIGNAL(navigationRequested(QString,int)));
    QVERIFY(navigation.isValid());
    QTest::keyClick(fixture.window, Qt::Key_Right);
    QCOMPARE(navigation.count(), 1);
    QCOMPARE(navigation.first().first().toString(), QStringLiteral("1"));
    QCOMPARE(controller.position, position + 5000);
}

void F4QuickViewSurfaceTests::galleryVideoPointerEventsReachEmbeddedViewer()
{
    const QString videoPath = QFINDTESTDATA(
        "../../../third_party/ZoinGallery/tests/data/gallery-video-playback.mp4");
    QVERIFY(!videoPath.isEmpty());
    QElapsedTimer clock;
    clock.start();
    QTimer heartbeat;
    heartbeat.setInterval(10);
    heartbeat.setTimerType(Qt::PreciseTimer);
    qint64 lastTick = 0;
    qint64 longestGap = 0;
    connect(&heartbeat, &QTimer::timeout, this, [&] {
        const qint64 now = clock.elapsed();
        longestGap = qMax(longestGap, now - lastTick);
        lastTick = now;
    });
    heartbeat.start();
    QQmlEngine engine;
    engine.addImportPath(QStringLiteral(":"));
    ZoinGallery::RuntimeOptions options;
    options.enableVideoPlayback = true;
    auto *runtime = ZoinGallery::GalleryRuntime::install(&engine, options);
    QVERIFY(runtime);
    auto *session = runtime->createExternalSession(
        QStringLiteral("video-pointer-events"));
    QVERIFY(session);
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    QTRY_VERIFY_WITH_TIMEOUT(session->videoPlaybackAvailable(), 5000);
    QVERIFY(session->applyExternalCatalog({QVariantMap{
        {QStringLiteral("entryId"), QStringLiteral("video")},
        {QStringLiteral("index"), 0},
        {QStringLiteral("name"), QStringLiteral("video.mp4")},
        {QStringLiteral("localPath"), videoPath},
        {QStringLiteral("isDir"), false},
        {QStringLiteral("isImage"), true},
        {QStringLiteral("thumbnailKind"), QStringLiteral("video")},
    }}, 1));
    QVERIFY(session->applyExternalState(QStringLiteral("video"), 0, {}, 1));
    engine.rootContext()->setContextProperty(QStringLiteral("testVideoSession"),
                                             session);

    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import ZoinGallery 1.0
        Item {
            id: root
            width: 640
            height: 420
            property int closeRequests: 0
            property int fullscreenRequests: 0
            GalleryViewer {
                objectName: "embeddedVideoViewer"
                anchors.fill: parent
                session: testVideoSession
                managedPresentation: true
                videoPlaybackMode: "autoplay-muted"
                onPresentationCloseRequested: root.closeRequests++
                onFullscreenToggleRequested: root.fullscreenRequests++
            }
        }
    )", QUrl(QStringLiteral("qrc:/gallery-video-embedded-pointer-test.qml")));
    QScopedPointer<QObject> object(component.create());
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *root = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(root);

    QQuickWindow window;
    window.resize(640, 420);
    root->setParentItem(window.contentItem());
    window.show();
    QTRY_VERIFY(window.isExposed());
    auto *viewer = root->findChild<QQuickItem *>(
        QStringLiteral("embeddedVideoViewer"));
    QVERIFY(viewer);
    QTRY_VERIFY_WITH_TIMEOUT(viewer->property("currentIsVideo").toBool(),
                             5000);
    QQuickItem *videoSurface = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((videoSurface = root->findChild<QQuickItem *>(
                                 QStringLiteral("galleryVideoPlaybackSurface"))), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(videoSurface->property("hasDecodedFrame").toBool(), 10000);
    heartbeat.stop();
    qInfo() << "Video first frame ms" << clock.elapsed()
            << "largest GUI timer gap ms" << longestGap;
    QVERIFY2(longestGap < 1000, "The GUI event loop stalled while opening the video");

    const QPoint viewportPoint(320, 170);
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, viewportPoint);
    QCoreApplication::processEvents();
    QCOMPARE(root->property("closeRequests").toInt(), 0);
    QCOMPARE(root->property("fullscreenRequests").toInt(), 0);

    QTest::mouseClick(&window, Qt::MiddleButton, Qt::NoModifier,
                      viewportPoint);
    QTRY_COMPARE(root->property("fullscreenRequests").toInt(), 1);

    QTest::mouseDClick(&window, Qt::LeftButton, Qt::NoModifier,
                       viewportPoint);
    QTRY_COMPARE(root->property("closeRequests").toInt(), 1);
}
#endif

void F4QuickViewSurfaceTests::initTestCase()
{
#ifdef Q_OS_LINUX
    if (qgetenv("QSG_RHI_BACKEND") == "opengl") {
        // Match the numerical GPU fixture: baked desktop shaders require
        // GLSL 150, not the offscreen platform's default OpenGL 2 context.
        QSurfaceFormat format;
        format.setVersion(3, 2);
        format.setProfile(QSurfaceFormat::CoreProfile);
        QSurfaceFormat::setDefaultFormat(format);
        QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    }
#endif
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication::styleHints()->setCursorFlashTime(0);
    qmlRegisterType<TestGrid>("F4QtHost", 1, 0, "VtuiGridItem");
}

void F4QuickViewSurfaceTests::worktreeBranchIsCenteredInTitleBar()
{
    QuickViewFixture fixture(shellScene(), false, true,
                             QStringLiteral("feature/worktree-test"));
    QVERIFY(fixture.window);

    QQuickItem *const titleBar = fixture.item(QStringLiteral("titleBar"));
    QQuickItem *const branchLabel = fixture.item(
        QStringLiteral("worktreeBranchLabel"));
    QVERIFY(titleBar);
    QVERIFY(branchLabel);
    QTRY_VERIFY_WITH_TIMEOUT(branchLabel->isVisible(), 1000);
    QCOMPARE(branchLabel->property("text").toString(),
             QStringLiteral("feature/worktree-test"));

    const QPointF titleBarOrigin = titleBar->mapToItem(
        fixture.window->contentItem(), QPointF{});
    const QPointF branchOrigin = branchLabel->mapToItem(
        fixture.window->contentItem(), QPointF{});
    const qreal titleBarCenterX = titleBarOrigin.x() + titleBar->width() / 2;
    const qreal branchCenterX = branchOrigin.x() + branchLabel->width() / 2;
    QVERIFY2(qAbs(titleBarCenterX - branchCenterX) <= 0.51,
             qPrintable(QStringLiteral("title=%1 branch=%2 labelX=%3 labelWidth=%4")
                            .arg(titleBarCenterX)
                            .arg(branchCenterX)
                            .arg(branchOrigin.x())
                            .arg(branchLabel->width())));
}

void F4QuickViewSurfaceTests::workspaceTabsTakePriorityOverBranchAt175Percent()
{
    auto scene = shellScene();
    QVariantList tabs;
    for (int i = 0; i < 3; ++i)
        tabs.append(QVariantMap{{"id", QString::number(i)},
            {"text", "A workspace with a long title"}, {"number", i + 1},
            {"active", i == 0}});
    scene.insert("workspaceTabs", QVariantMap{{"visible", true}, {"tabs", tabs}});
    QuickViewFixture fixture(scene, false, true, QStringLiteral("feature/long-worktree-branch-name"));
    QVERIFY(fixture.window);
    fixture.window->resize(1200, 700);
    const qreal dpr = fixture.window->devicePixelRatio();
    QCOMPARE(dpr, 1.75);
    auto *bar = fixture.item(QStringLiteral("workspaceBar"));
    auto *branch = fixture.item(QStringLiteral("worktreeBranchLabel"));
    auto *queue = fixture.item(QStringLiteral("operationsQueueButton"));
    QVERIFY(bar);
    QVERIFY(branch);
    QVERIFY(queue);
    QTest::qWait(150);
    qInfo() << "tabs physical right" << bar->mapToScene({bar->width(), 0}).x() * dpr
            << "branch physical left" << branch->mapToScene({}).x() * dpr;
    // The title buttons take different amounts of space on Windows and macOS.
    // The branch label must leave the entire span up to the queue for tabs.
    const auto available = queue->mapToScene({}).x() - bar->mapToScene({}).x()
        - fixture.window->property("contentSpacing").toReal();
    QVERIFY(available > 0);
    QVERIFY(qAbs(bar->property("availableWidth").toReal() - available) * dpr < .01);
    for (int count : {3, 12}) {
        while (tabs.size() < count)
            tabs.append(QVariantMap{{"id", QString::number(tabs.size())},
                {"text", "Additional workspace"}, {"number", tabs.size() + 1}});
        scene.insert("workspaceTabs", QVariantMap{{"visible", true}, {"tabs", tabs}});
        fixture.shell.setScene(scene);
        QTest::qWait(150);
        if (branch->isVisible()) {
            QVERIFY(branch->mapToScene({}).x() >= bar->mapToScene({bar->width(), 0}).x());
            QVERIFY(branch->mapToScene({branch->width(), 0}).x() <= queue->mapToScene({}).x());
        }
        for (const auto &name : {QStringLiteral("worktreeBranchLabel"),
                QStringLiteral("workspace-tab-title-0"), QStringLiteral("workspace-tab-number-0")}) {
            auto *leaf = visualItemWithObjectName(fixture.window->contentItem(), name);
            QVERIFY2(leaf, qPrintable(name));
            const auto origin = leaf->mapToScene({});
            QVERIFY(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < .01);
            QVERIFY(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < .01);
            QCOMPARE(leaf->mapToScene({1, 0}) - origin, QPointF(1, 0));
            QCOMPARE(leaf->mapToScene({0, 1}) - origin, QPointF(0, 1));
        }
        QVERIFY(fixture.window->grabWindow().save(QDir::temp().filePath(QString("f4-tabs-priority-%1.png").arg(count))));
    }
}

void F4QuickViewSurfaceTests::semanticSceneGatesOnlyGridRendering()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    auto *grid = fixture.item<TestGrid>(QStringLiteral("vtuiGrid"));
    QVERIFY(grid);

    // The compatibility grid remains present and callable as the global
    // keyboard/IME sink underneath native semantic surfaces; only its costly
    // texture rendering is disabled.
    QVERIFY(grid->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(!grid->renderingEnabled(), 3000);

    QVariantMap fallbackScene = shellScene();
    fallbackScene.insert(QStringLiteral("presentation"),
                         QStringLiteral("text"));
    fixture.shell.setScene(fallbackScene);
    QTRY_VERIFY_WITH_TIMEOUT(grid->renderingEnabled(), 3000);
    QVERIFY(grid->isVisible());
}

void F4QuickViewSurfaceTests::functionBarShowsExplicitFunctionKeysAndForwardsMouseModifiers()
{
    QVariantList items;
    for (int index = 0; index < 12; ++index) {
        items.append(QVariantMap{
            {QStringLiteral("index"), index},
            {QStringLiteral("key"), QStringLiteral("F%1").arg(index + 1)},
            {QStringLiteral("text"), QStringLiteral("Action %1").arg(index + 1)},
            {QStringLiteral("disabled"), index == 1},
            {QStringLiteral("icon"), index == 11
                 ? QStringLiteral("panels-top-left")
                 : QStringLiteral("circle-play")},
            {QStringLiteral("alternatives"), index == 11
                 ? QVariantList{
                       QVariantMap{
                           {QStringLiteral("modifier"), QStringLiteral("shift")},
                           {QStringLiteral("text"), QStringLiteral("Shift action")},
                           {QStringLiteral("icon"), QStringLiteral("pencil")},
                       },
                       QVariantMap{
                           {QStringLiteral("modifier"), QStringLiteral("ctrl")},
                           {QStringLiteral("text"), QStringLiteral("Ctrl action")},
                           {QStringLiteral("disabled"), true},
                           {QStringLiteral("icon"), QStringLiteral("copy")},
                       },
                       QVariantMap{
                           {QStringLiteral("modifier"), QStringLiteral("alt+shift")},
                           {QStringLiteral("text"), QStringLiteral("Settings")},
                           {QStringLiteral("icon"), QStringLiteral("settings")},
                       },
                   }
                 : QVariantList{}},
        });
    }
    QVariantMap scene = shellScene();
    scene.insert(QStringLiteral("keyBar"), QVariantMap{
        {QStringLiteral("visible"), true},
        {QStringLiteral("modifier"), QStringLiteral("normal")},
        {QStringLiteral("items"), items},
    });

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    QQuickItem *keyBar = fixture.item(QStringLiteral("keyBar"));
    QVERIFY(keyBar);
    const QColor themedFBarBackground(QStringLiteral("#654321"));
    const QColor themedMutedText(QStringLiteral("#708090"));
    const QColor themedAccent(QStringLiteral("#607080"));
    QVERIFY(fixture.window->setProperty("fBarBg", themedFBarBackground));
    QVERIFY(fixture.window->setProperty("mutedText", themedMutedText));
    QVERIFY(fixture.window->setProperty("dialogAccent", themedAccent));
    QTRY_COMPARE_WITH_TIMEOUT(
        keyBar->property("color").value<QColor>(),
        themedFBarBackground, 1000);
    QQuickItem *f1 = visualItemWithText(keyBar, QStringLiteral("F1"));
    QQuickItem *f12 = visualItemWithText(keyBar, QStringLiteral("F12"));
    QQuickItem *f12Label = visualItemWithText(keyBar,
                                              QStringLiteral("Action 12"));
    QVERIFY(f1);
    QVERIFY(f12);
    QVERIFY(f12Label);
    QQuickItem *f12Button = f12->parentItem();
    QVERIFY(f12Button);
    QQuickItem *f12Icon = nullptr;
    for (QQuickItem *child : f12Button->childItems()) {
        const QUrl source = child->property("source").toUrl();
        if (source.path()
            == QStringLiteral("/F4QtHost/icons/lucide/panels-top-left.svg")) {
            f12Icon = child;
            break;
        }
    }
    QVERIFY(f12Icon);
    QVERIFY(f12Icon->isVisible());
    QCOMPARE(f1->property("text").toString(), QStringLiteral("F1"));
    QCOMPARE(f12->property("text").toString(), QStringLiteral("F12"));
    QCOMPARE(f12->property("color").value<QColor>(), themedMutedText);
    QVariant mnemonic;
    QVERIFY(QMetaObject::invokeMethod(
        fixture.window, "mnemonicText", Q_RETURN_ARG(QVariant, mnemonic),
        Q_ARG(QVariant, QVariant(QStringLiteral("&File"))),
        Q_ARG(QVariant, QVariant(QString()))));
    QCOMPARE(mnemonic.toString(),
             QStringLiteral("<font color=\"%1\">F</font>ile")
                 .arg(themedAccent.name(QColor::HexRgb)));
    QCOMPARE(f12Icon->property("source").toUrl().path(),
             QStringLiteral("/F4QtHost/icons/lucide/panels-top-left.svg"));
    QVERIFY(f12Label->mapToScene(QPointF{}).x()
            >= f12Icon->mapToScene(QPointF(f12Icon->width(), 0)).x() + 6.0);
    QVERIFY(f12->mapToScene(QPointF{}).x()
            >= f12Label->mapToScene(QPointF(f12Label->width(), 0)).x() + 6.0);
    QCOMPARE(f12Button->property("functionKey").toString(),
              QStringLiteral("F12"));
    QCOMPARE(f12Button->property("functionIndex").toInt(), 11);
    QCOMPARE(f12Button->property("iconName").toString(),
             QStringLiteral("panels-top-left"));
    QVERIFY(f12->mapToScene(QPointF(f12->width(), 0)).x()
            <= f12Button->mapToScene(QPointF(f12Button->width(), 0)).x());

    fixture.shell.clearKeyEvents();
    auto *disabled = visualItemWithObjectName(keyBar, QStringLiteral("key-bar-action-2"));
    QVERIFY(disabled);
    QVERIFY(disabled->opacity() < 1);
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      disabled->mapToScene(QPointF(6, 6)).toPoint());
    QVERIFY(fixture.shell.keyEvents.isEmpty());
    QTest::mouseClick(fixture.window, Qt::RightButton, Qt::NoModifier,
                      f12Button->mapToScene(
                          QPointF(f12Button->width() / 2.0,
                                  f12Button->height() / 2.0)).toPoint());
    auto *alternativeMenu = fixture.window->findChild<QObject *>(
        QStringLiteral("keyBarAlternativeMenu"));
    QVERIFY(alternativeMenu);
    QTRY_VERIFY_WITH_TIMEOUT(alternativeMenu->property("opened").toBool(),
                             1000);
    auto *alternativeList = fixture.item(QStringLiteral(
        "keyBarAlternativeList"));
    QVERIFY(alternativeList);
    QTRY_COMPARE_WITH_TIMEOUT(alternativeList->property("count").toInt(), 3,
                              1000);
    QQuickItem *shiftRow = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (shiftRow = visualItemWithObjectNamePrefix(
             alternativeList, QStringLiteral("keyBarAlternative-shift")))
            != nullptr,
        1000);
    auto *shiftLabel = visualItemWithObjectNamePrefix(
        alternativeList, QStringLiteral("keyBarAlternativeLabel-shift"));
    auto *shiftShortcut = visualItemWithObjectNamePrefix(
        alternativeList, QStringLiteral("keyBarAlternativeShortcut-shift"));
    auto *shiftIcon = visualItemWithObjectNamePrefix(
        alternativeList, QStringLiteral("keyBarAlternativeIcon-shift"));
    QVERIFY(shiftRow);
    QVERIFY(shiftLabel);
    QVERIFY(shiftShortcut);
    QVERIFY(shiftIcon);
    const qreal barDpr = fixture.window->devicePixelRatio();
    QCOMPARE(shiftRow->property("radius").toReal(), qRound(5.0 * barDpr) / barDpr);
    QCOMPARE(shiftLabel->property("text").toString(),
             QStringLiteral("Shift action"));
    QCOMPARE(shiftShortcut->property("text").toString(),
             QStringLiteral("Shift+F12"));
    QCOMPARE(shiftIcon->property("source").toUrl().path(),
             QStringLiteral("/F4QtHost/icons/lucide/pencil.svg"));
    auto *combinedShortcut = visualItemWithObjectName(
        alternativeList, QStringLiteral("keyBarAlternativeShortcut-alt+shift"));
    QVERIFY(combinedShortcut);
    QCOMPARE(combinedShortcut->property("text").toString(), QStringLiteral("Alt+Shift+F12"));
    auto *disabledRow = visualItemWithObjectName(alternativeList, "keyBarAlternative-ctrl");
    QVERIFY(disabledRow && !disabledRow->isEnabled());
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      disabledRow->mapToScene(QPointF(6, 6)).toPoint());
    QVERIFY(fixture.shell.keyEvents.isEmpty());

    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      QPoint(50, 50));
    QTRY_VERIFY_WITH_TIMEOUT(!alternativeMenu->property("opened").toBool(),
                             1000);

    QTest::mouseClick(fixture.window, Qt::RightButton, Qt::NoModifier,
                      f12Button->mapToScene(
                          QPointF(f12Button->width() / 2.0,
                                  f12Button->height() / 2.0)).toPoint());
    QTRY_VERIFY_WITH_TIMEOUT(alternativeMenu->property("opened").toBool(),
                             1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (shiftRow = visualItemWithObjectNamePrefix(
             alternativeList, QStringLiteral("keyBarAlternative-shift")))
            != nullptr,
        1000);

    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      shiftRow->mapToScene(
                          QPointF(shiftRow->width() / 2.0,
                                  shiftRow->height() / 2.0)).toPoint());
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.keyEvents.size(), 2, 1000);
    QVERIFY(!alternativeMenu->property("opened").toBool());
    QCOMPARE(fixture.shell.keyEvents[0].value(QStringLiteral("vk")).toInt(),
             0x7b);
    QCOMPARE(fixture.shell.keyEvents[0].value(QStringLiteral("mods")).toInt(),
             0x0010);
    QCOMPARE(fixture.shell.keyEvents[1].value(QStringLiteral("down")).toBool(),
             false);

    fixture.shell.clearKeyEvents();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::ShiftModifier,
                      f12Button->mapToScene(
                          QPointF(f12Button->width() / 2.0,
                                  f12Button->height() / 2.0)).toPoint());
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.keyEvents.size(), 2, 1000);
    QCOMPARE(fixture.shell.keyEvents[0].value(QStringLiteral("vk")).toInt(),
             0x7b);
    QCOMPARE(fixture.shell.keyEvents[0].value(QStringLiteral("down")).toBool(),
             true);
    QCOMPARE(fixture.shell.keyEvents[0].value(QStringLiteral("mods")).toInt(),
             0x0010);
    QCOMPARE(fixture.shell.keyEvents[1].value(QStringLiteral("vk")).toInt(),
             0x7b);
    QCOMPARE(fixture.shell.keyEvents[1].value(QStringLiteral("down")).toBool(),
             false);
    QCOMPARE(fixture.shell.keyEvents[1].value(QStringLiteral("mods")).toInt(),
             0x0010);
}

void F4QuickViewSurfaceTests::readyUnifiedRendererLoaderIsVisible()
{
    // Exercise the production FilePanelView, not a copied Loader expression.
    // Its footer is also named `status`, so an unqualified Loader.status in
    // the visibility binding resolves to that sibling item and hides a fully
    // loaded renderer even though the semantic panel still has 120 entries.
    QuickViewFixture fixture(shellScene(), true);
    QVERIFY(fixture.window);
    auto *panel = fixture.item(QStringLiteral("filePanel-0"));
    auto *loader = fixture.item(QStringLiteral("galleryPanelContent-0"));
    auto *failure = fixture.item(QStringLiteral("panelRendererFailure-0"));
    QVERIFY(panel);
    QVERIFY(loader);
    QVERIFY(failure);
    QTRY_COMPARE_WITH_TIMEOUT(loader->property("status").toInt(), 1, 3000);
    QVERIFY(loader->property("item").value<QObject *>());
    QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(loader->isVisible(), 3000);
    QVERIFY(!failure->isVisible());
}

void F4QuickViewSurfaceTests::galleryContentInsetBelongsToRendererPanel()
{
    // FilePanelView is the production owner of the renderer Loader. The
    // horizontal content gap must remain inside that renderer so its full
    // panel surface can own separators and pointer input.
    QuickViewFixture fixture(shellScene(), true);
    QVERIFY(fixture.window);
    auto *panel = fixture.item(QStringLiteral("filePanel-0"));
    auto *loader = fixture.item(QStringLiteral("galleryPanelContent-0"));
    QVERIFY(panel && loader);
    QTRY_VERIFY_WITH_TIMEOUT(loader->property("item").value<QObject *>(),
                             3000);

    const qreal contentInset = fixture.window->property(
        "panelContentSpacing").toReal();
    auto *renderer = loader->property("item").value<QObject *>();
    QVERIFY(renderer);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(loader->x()) < 0.01, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(loader->width() - panel->width()) < 0.01,
                             3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(renderer->property("contentHorizontalInset").toReal()
             - contentInset) < 0.01,
        3000);
}

void F4QuickViewSurfaceTests::startupSortDirectionMatchesPanelState()
{
    auto scene = shellScene({}, 0);
    auto shell = scene.value(QStringLiteral("shell")).toMap();
    auto panels = shell.value(QStringLiteral("panels")).toList();
    auto left = panels.at(0).toMap();
    left.insert(QStringLiteral("sortModeName"), QStringLiteral("time"));
    left.insert(QStringLiteral("sortReverse"), true);
    left.insert(QStringLiteral("sortAscending"), false);
    panels[0] = left;
    shell.insert(QStringLiteral("panels"), panels);
    scene.insert(QStringLiteral("shell"), shell);

    QuickViewFixture fixture(scene, true);
    QVERIFY(fixture.window);
    auto *indicator = fixture.item(QStringLiteral("panelSortDirectionIcon-0"));
    QVERIFY(indicator);
    QTRY_VERIFY(indicator->property("source").toUrl().toString().contains("arrow-down"));

    left.insert(QStringLiteral("sortReverse"), false);
    left.insert(QStringLiteral("sortAscending"), true);
    left.remove(QStringLiteral("entries"));
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), left},
    });
    QTRY_VERIFY(indicator->property("source").toUrl().toString().contains("arrow-up"));
}

void F4QuickViewSurfaceTests::activeGroupingChoiceReversesDirection()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    auto *panelView = fixture.item(QStringLiteral("filePanel-0"));
    QVERIFY(panelView);
    auto *menu = fixture.window->findChild<QObject *>("panelRendererMenu-0");
    auto *submenu = fixture.window->findChild<QObject *>("panelGroupBySubmenu-0");
    QVERIFY(menu && submenu);
    QVariantMap state = panel(0, true);
    state.remove("entries");
    state.insert("groupBy", "Name");
    state.insert("groupFoldersSeparately", true);
    for (const bool reversed : {false, true}) {
        state.insert("groupReverse", reversed);
        fixture.shell.deliverCompactPresentation({
            {"type", "scene_patch"}, {"side", 0}, {"panel", state}});
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(menu, "openGroupByPopup"));
        QTRY_VERIFY(submenu->property("opened").toBool());
        QTest::qWait(100);
        auto *indicator = visualItemWithObjectName(fixture.window->contentItem(),
            QStringLiteral("panelGroupChoiceCheck-0-%1").arg(submenu->property("currentIndex").toInt()));
        QVERIFY(indicator && indicator->isVisible());
        QVERIFY(indicator->property("source").toUrl().toString().contains(
            reversed ? "arrow-down" : "arrow-up"));
        if (qEnvironmentVariableIsSet("F4_GROUP_DIRECTION_CAPTURE"))
            QVERIFY(fixture.window->grabWindow().save(
                qEnvironmentVariable("F4_GROUP_DIRECTION_CAPTURE") + QString::number(reversed) + ".png"));
        fixture.shell.clearActions();
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
            indicator->mapToScene(QPointF(4, 4)).toPoint());
        QTRY_COMPARE(fixture.shell.actions.size(), 1);
        const auto action = fixture.shell.actions.last();
        QCOMPARE(action.value("action").toString(), QString("panel.setGrouping"));
        QCOMPARE(action.value("mode").toString(), QString("Name"));
        QCOMPARE(action.value("reverse").toBool(), !reversed);
        QVERIFY(action.value("foldersSeparately").toBool());
        QCOMPARE(action.value("side").toInt(), 0);
        QCOMPARE(action.value("panelId"), state.value("id"));
        QCOMPARE(action.value("path"), state.value("path"));
    }
    const auto choices = panelView->property("groupChoices").toList();
    for (const auto &choice : choices)
        QVERIFY(choice.toMap().value("special").toString() != "reverse");
    for (const QVariantMap choice : {QVariantMap{{"mode", "Extension"}},
             QVariantMap{{"mode", "None"}}, QVariantMap{{"special", "folders"}}}) {
        fixture.shell.clearActions();
        QVERIFY(QMetaObject::invokeMethod(panelView, "chooseGrouping", Q_ARG(QVariant, choice)));
        QTRY_COMPARE(fixture.shell.actions.size(), 1);
        QVERIFY(fixture.shell.actions.last().value("reverse").toBool());
    }
}

static void verifyMenuLeaf(QQuickItem *leaf, QQuickWindow *window)
{
    const auto *root = window->contentItem();
    const QPointF origin = leaf->mapToItem(root, QPointF());
    const auto dpr = window->devicePixelRatio();
    const QString diagnostic = QString("%1 origin=(%2,%3) size=(%4,%5)")
        .arg(leaf->objectName()).arg(origin.x() * dpr).arg(origin.y() * dpr)
        .arg(leaf->width() * dpr).arg(leaf->height() * dpr);
    for (const qreal value : {origin.x(), origin.y(), leaf->width(), leaf->height()}) {
        const qreal px = value * dpr;
        QVERIFY2(qAbs(px - qRound64(px)) < .001, qPrintable(diagnostic));
    }
    QCOMPARE(leaf->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0));
    QCOMPARE(leaf->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1));
}

void F4QuickViewSurfaceTests::groupingMenuUsesActiveFieldAndSkipsSections()
{
    F4IconSet icons(QStringLiteral("group-menu-icons"));
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    fixture.engine.addImageProvider(icons.providerId(), new F4IconProvider());
    QVERIFY(fixture.window->setProperty("iconProvider", QVariant::fromValue(&icons)));
    fixture.window->resize(1000, 480);
    auto *view = fixture.item("filePanel-0");
    auto *menu = fixture.window->findChild<QObject *>("panelRendererMenu-0");
    auto *popup = fixture.window->findChild<QObject *>("panelGroupBySubmenu-0");
    auto *value = fixture.item("panelRendererGroupByValue-0");
    QVERIFY(view && menu && popup && value);
    QVariantMap state = panel(0, true);
    state.remove("entries");
    state["fileFieldDescriptors"] = QVariantList{
        QVariantMap{{"id", "audio.codec"}, {"title", "Audio codec"}},
        QVariantMap{{"id", "exif.iso"}, {"title", "ISO"}},
        QVariantMap{{"id", "media.duration"}, {"title", "Duration"}},
        QVariantMap{{"id", "exif.camera_model"}, {"title", "Camera model"}},
        QVariantMap{{"id", "video.codec"}, {"title", "Video codec"}},
        QVariantMap{{"id", "custom.rating"}, {"title", "Rating"}},
    };
    state["groupFoldersSeparately"] = true;
    state["useSortGroups"] = true;
    const auto publish = [&](const QString &mode, const QString &id, bool reversed) {
        state["groupBy"] = mode;
        state["groupFileField"] = id;
        state["groupReverse"] = reversed;
        fixture.shell.deliverCompactPresentation({
            {"type", "scene_patch"}, {"side", 0}, {"panel", state}});
    };
    publish("FileField", "exif.camera_model", true);
    QTRY_COMPARE(value->property("text").toString(), "Camera model");
    const auto choices = view->property("groupChoices").toList();
    const auto sort = view->property("sortChoices").toList();
    QStringList sortModes, sections, fields;
    for (const auto &row : sort) {
        const auto choice = row.toMap();
        QVERIFY(!choice.value("label").toString().contains("group", Qt::CaseInsensitive));
        sortModes << choice.value("mode").toString();
    }
    int camera = -1, priorities = -1;
    for (int i = 0; i < choices.size(); ++i) {
        const auto choice = choices.at(i).toMap();
        if (choice.value("separator").toBool())
            sections << choice.value("label").toString();
        if (choice.value("special") == "sortGroups")
            priorities = i;
        if (choice.value("mode") != "FileField")
            continue;
        const auto id = choice.value("fieldId").toString();
        if (id == "exif.camera_model")
            camera = i;
        QVERIFY(sortModes.contains(id));
        fields << id;
    }
    QCOMPARE(sections, QStringList({"General", "Dates", "Attributes", "Photo (EXIF)",
                                    "Media", "Video", "Audio", "Other fields", "Options"}));
    QCOMPARE(fields, QStringList({"exif.iso", "exif.camera_model", "media.duration",
                                  "video.codec", "audio.codec", "custom.rating"}));
    QVERIFY(camera > 0 && priorities > camera);
    const auto open = [&] {
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(menu, "openGroupByPopup"));
        QTRY_VERIFY(popup->property("opened").toBool());
        QTest::qWait(80);
    };
    const auto check = [&](int index) {
        return visualItemWithObjectName(fixture.window->contentItem(),
            QString("panelGroupChoiceCheck-0-%1").arg(index));
    };
    open();
    QCOMPARE(popup->property("currentIndex").toInt(), camera);
    QVERIFY(check(camera) && check(camera)->isVisible());
    QCOMPARE(check(camera)->property("source").toUrl(),
             icons.rasterizedLucideSource("arrow-down", 14,
                 fixture.window->property("iconDevicePixelRatio").toReal(),
                 fixture.window->property("dialogAccent").value<QColor>()));
    QVERIFY(check(camera - 1) && !check(camera - 1)->isVisible());
    const qreal y = check(camera)->mapToScene(QPointF()).y();
    QVERIFY(y >= popup->property("y").toReal());
    QVERIFY(y + check(camera)->height() <= popup->property("y").toReal() + popup->property("height").toReal());
    QVERIFY(!value->property("truncated").toBool());
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    if (qEnvironmentVariableIsSet("F4_GROUP_FIELDS_CAPTURE"))
        QVERIFY(capture.save(qEnvironmentVariable("F4_GROUP_FIELDS_CAPTURE")));
    for (auto *leaf : {value, check(camera)}) {
        const qreal dpr = fixture.window->devicePixelRatio();
        const auto origin = leaf->mapToScene(QPointF()) * dpr;
        const QRect rect(origin.toPoint(), QSize(qRound(leaf->width() * dpr), qRound(leaf->height() * dpr)));
        QVERIFY(capture.rect().contains(rect));
        QSet<QRgb> colors;
        for (int y = rect.top(); y <= rect.bottom(); ++y)
            for (int x = rect.left(); x <= rect.right(); ++x)
                colors.insert(capture.pixel(x, y));
        QVERIFY2(colors.size() > 1, qPrintable(leaf->objectName()));
    }
    for (auto *popupMenu : {menu, popup}) {
        const auto bottom = popupMenu->property("y").toReal() + popupMenu->property("height").toReal();
        QVERIFY2(bottom <= fixture.window->property("menuBottom").toReal() + .001,
                 qPrintable(QString("%1 bottom %2, limit %3").arg(popupMenu->objectName())
                    .arg(bottom).arg(fixture.window->property("menuBottom").toReal())));
    }
    QList<QQuickItem *> pending{fixture.window->contentItem()};
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        const auto name = item->objectName();
        if (item->isVisible() && (name.startsWith("panelGroupChoice") || name.startsWith("panelRendererGroupBy")))
            verifyMenuLeaf(item, fixture.window);
    }
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Down);
    QTRY_COMPARE(popup->property("currentIndex").toInt(), camera + 2);
    QTest::keyClick(fixture.window, Qt::Key_Return);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    const auto action = fixture.shell.actions.last();
    QCOMPARE(action.value("action").toString(), "panel.fileFields.group");
    QCOMPARE(action.value("fieldId").toString(), "media.duration");
    QVERIFY(action.value("reverse").toBool());
    QTRY_VERIFY(!menu->property("visible").toBool());
    publish("FileField", "media.duration", true);
    QTRY_COMPARE(value->property("text").toString(), "Duration");
    open();
    QCOMPARE(popup->property("currentIndex").toInt(), camera + 2);
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Return);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.last().value("fieldId").toString(), "media.duration");
    QVERIFY(!fixture.shell.actions.last().value("reverse").toBool());
    QTRY_VERIFY(!menu->property("visible").toBool());
    publish("FileField", "custom.unavailable", false);
    QTRY_COMPARE(value->property("text").toString(), "custom.unavailable");
    publish("None", "", false);
    QTRY_COMPARE(value->property("text").toString(), "Off");
    open();
    QCOMPARE(popup->property("currentIndex").toInt(), 0);
    QVERIFY(check(priorities) && check(priorities)->isVisible());
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Up);
    QTest::keyClick(fixture.window, Qt::Key_Up);
    QCOMPARE(popup->property("currentIndex").toInt(), priorities);
    QTest::keyClick(fixture.window, Qt::Key_Space);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "panel.sortGroups");
    QVERIFY(!fixture.shell.actions.last().value("enabled").toBool());
}

void F4QuickViewSurfaceTests::panelMenusSwitchOnHover()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    auto *sort = fixture.item(QStringLiteral("panelSortButton-0"));
    auto *view = fixture.item(QStringLiteral("panelRendererButton-0"));
    auto *sortMenu = fixture.window->findChild<QObject *>("panelSortMenu-0");
    auto *viewMenu = fixture.window->findChild<QObject *>("panelRendererMenu-0");
    auto *groups = fixture.window->findChild<QObject *>("panelGroupBySubmenu-0");
    QVERIFY(sort && view && sortMenu && viewMenu && groups);
    QTest::qWait(100);
    const auto hover = [&](QQuickItem *item) {
        moveNativePointer(fixture.window,
            item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
        QTest::qWait(100);
    };
    hover(sort);
    hover(view);
    QVERIFY(!sortMenu->property("visible").toBool());
    QVERIFY(!viewMenu->property("visible").toBool());
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        sort->mapToScene(QPointF(sort->width() / 2, sort->height() / 2)).toPoint());
    QTRY_VERIFY(sortMenu->property("opened").toBool());
    hover(view);
    QTRY_VERIFY(viewMenu->property("opened").toBool());
    QTRY_VERIFY(!sortMenu->property("visible").toBool());
    QVERIFY(QMetaObject::invokeMethod(viewMenu, "openGroupByPopup"));
    QTRY_VERIFY(groups->property("opened").toBool());
    hover(sort);
    QTRY_VERIFY(sortMenu->property("opened").toBool());
    QTRY_VERIFY(!viewMenu->property("visible").toBool());
    QTRY_VERIFY(!groups->property("visible").toBool());
    hover(view);
    QTRY_VERIFY(viewMenu->property("opened").toBool());
    QTest::keyClick(fixture.window, Qt::Key_Escape);
    QTRY_VERIFY(!viewMenu->property("visible").toBool());
    hover(sort);
    QVERIFY(!sortMenu->property("visible").toBool());
    // The offscreen cursor is shared with the next window. Leaving it
    // over Sort immediately switches away from a programmatically opened View.
    moveNativePointer(fixture.window, QPoint(1, 1));
}

void F4QuickViewSurfaceTests::rendererZoomHoverClosesGroupingSubmenu()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    auto *menu = fixture.window->findChild<QObject *>("panelRendererMenu-0");
    auto *submenu = fixture.window->findChild<QObject *>("panelGroupBySubmenu-0");
    auto *zoom = fixture.item(QStringLiteral("panelRendererZoomRow-0"));
    auto *slider = fixture.item(QStringLiteral("panelRendererZoomSlider-0"));
    auto *reset = fixture.item(QStringLiteral("panelRendererZoomReset-0"));
    QVERIFY(menu && submenu && zoom && slider && reset);
    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QTRY_VERIFY(menu->property("opened").toBool());
    QTest::qWait(100);
    for (auto *target : {zoom, slider, reset}) {
        moveNativePointer(fixture.window, QPoint(1, 1));
        QTest::qWait(50);
        QVERIFY(QMetaObject::invokeMethod(menu, "openGroupByPopup"));
        QTRY_VERIFY(submenu->property("opened").toBool());
        moveNativePointer(fixture.window, target->mapToScene(QPointF(4, 4)).toPoint());
        QTRY_VERIFY(!submenu->property("visible").toBool());
        QVERIFY(menu->property("opened").toBool());
        auto *highlight = fixture.item(QStringLiteral("panelRendererGroupByHighlight-0"));
        QVERIFY(highlight);
        QCOMPARE(highlight->property("color").value<QColor>().alpha(), 0);
    }
}

void F4QuickViewSurfaceTests::rendererThumbnailsToggleMatchesMenuAndPersistsPerSide()
{
    const QString previousOrganization = QCoreApplication::organizationName();
    QCoreApplication::setOrganizationName(
        QStringLiteral("f4-panel-thumbnails-ui-test"));
    QSettings settings;
    const QVariant oldLeft = settings.value(
        QStringLiteral("Panels/leftThumbnailsEnabled"));
    const QVariant oldRight = settings.value(
        QStringLiteral("Panels/rightThumbnailsEnabled"));
    settings.remove(QStringLiteral("Panels"));
    const auto restoreSettings = qScopeGuard([&] {
        if (oldLeft.isValid())
            settings.setValue(QStringLiteral("Panels/leftThumbnailsEnabled"), oldLeft);
        else
            settings.remove(QStringLiteral("Panels/leftThumbnailsEnabled"));
        if (oldRight.isValid())
            settings.setValue(QStringLiteral("Panels/rightThumbnailsEnabled"), oldRight);
        else
            settings.remove(QStringLiteral("Panels/rightThumbnailsEnabled"));
        settings.sync();
        QCoreApplication::setOrganizationName(previousOrganization);
    });

    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    auto *menu = fixture.window->findChild<QObject *>("panelRendererMenu-0");
    QVERIFY(menu);
    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QTRY_VERIFY(menu->property("opened").toBool());
    auto *thumbnails = fixture.item(QStringLiteral("panelThumbnailsRow-0"));
    auto *groupBy = fixture.item(QStringLiteral("panelRendererGroupByRow-0"));
    auto *icon = fixture.item(QStringLiteral("panelThumbnailsIcon-0"));
    auto *label = fixture.item(QStringLiteral("panelThumbnailsLabel-0"));
    auto *check = fixture.item(QStringLiteral("panelThumbnailsCheck-0"));
    QVERIFY(thumbnails && groupBy && icon && label && check);
    auto *groupByIcon = fixture.item(
        QStringLiteral("panelRendererGroupByIcon-0"));
    QVERIFY(groupByIcon);
    QCOMPARE(thumbnails->height(), groupBy->height());
    QVERIFY(thumbnails->property("checked").toBool());

    const qreal dpr = fixture.window->devicePixelRatio();
    const qreal thumbnailCheckCenterY = check->mapToItem(
        fixture.window->contentItem(), QPointF(0, check->height() / 2)).y();
    const auto findPrefix = [](auto &&self, QQuickItem *root,
                               const QString &prefix) -> QQuickItem * {
        if (!root)
            return nullptr;
        if (root->objectName().startsWith(prefix))
            return root;
        for (QQuickItem *child : root->childItems())
            if (QQuickItem *match = self(self, child, prefix))
                return match;
        return nullptr;
    };
    QQuickItem *rendererIcon = findPrefix(
        findPrefix, fixture.window->contentItem(),
        QStringLiteral("panelRendererChoiceIcon-"));
    QQuickItem *rendererCheck = rendererIcon
        ? findPrefix(findPrefix, rendererIcon->parentItem(),
                     QStringLiteral("panelRendererChoiceCheck-"))
        : nullptr;
    QVERIFY(rendererCheck && rendererIcon);
    const auto centerY = [&fixture](QQuickItem *item) {
        return item->mapToItem(fixture.window->contentItem(),
                               QPointF(0, item->height() / 2)).y();
    };
    const qreal thumbnailCheckToIcon =
        (thumbnailCheckCenterY - centerY(icon)) * dpr;
    const qreal rendererCheckToIcon =
        (centerY(rendererCheck) - centerY(rendererIcon)) * dpr;
    QVERIFY2(qAbs(thumbnailCheckToIcon - rendererCheckToIcon) < 0.01,
             qPrintable(QStringLiteral(
                 "Thumbnails check/icon center delta %1 px; View check/icon delta %2 px")
                 .arg(thumbnailCheckToIcon, 0, 'f', 3)
                 .arg(rendererCheckToIcon, 0, 'f', 3)));
    for (auto *leaf : {icon, label, check, groupByIcon,
                       rendererCheck, rendererIcon}) {
        const QPointF origin = leaf->mapToItem(
            fixture.window->contentItem(), QPointF());
        for (const qreal coordinate : {origin.x() * dpr, origin.y() * dpr}) {
            QVERIFY2(qAbs(coordinate - qRound(coordinate)) < 0.01,
                     qPrintable(leaf->objectName()
                                + QStringLiteral(" at %1 physical px")
                                      .arg(coordinate)));
        }
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1, 0))
                     - origin,
                 QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0, 1))
                     - origin,
                 QPointF(0, 1));
    }
    QTest::qWait(100);
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    for (auto *leaf : {icon, label, check}) {
        const QPointF origin = leaf->mapToItem(
            fixture.window->contentItem(), QPointF());
        const QRect rect(qRound(origin.x() * dpr), qRound(origin.y() * dpr),
                         qRound(leaf->width() * dpr),
                         qRound(leaf->height() * dpr));
        QVERIFY2(capture.rect().contains(rect),
                 qPrintable(leaf->objectName() + QStringLiteral(" outside capture")));
        const QImage renderedLeaf = capture.copy(rect);
        QSet<QRgb> colors;
        for (int y = 0; y < renderedLeaf.height(); ++y)
            for (int x = 0; x < renderedLeaf.width(); ++x)
                colors.insert(renderedLeaf.pixel(x, y));
        QVERIFY2(colors.size() > 1,
                 qPrintable(leaf->objectName()
                            + QStringLiteral(" rendered without visible pixels")));
    }

    const QString scale = qEnvironmentVariable("QT_SCALE_FACTOR");
    if (scale == QStringLiteral("1.75"))
        QVERIFY(qAbs(dpr - 1.75) < 0.001);

    auto *bridge = fixture.window->property("galleryControllerApi")
                       .value<QObject *>();
    QVERIFY(bridge);
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        thumbnails->mapToScene(QPointF(thumbnails->width() / 2,
                                        thumbnails->height() / 2)).toPoint());
    QTRY_VERIFY(!menu->property("opened").toBool());
    QTRY_VERIFY(!thumbnails->property("checked").toBool());
    QVERIFY(!settings.value(QStringLiteral("Panels/leftThumbnailsEnabled"),
                            true).toBool());

    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QTRY_VERIFY(menu->property("opened").toBool());
    const QVariantList rendererChoices = fixture.item(QStringLiteral("filePanel-0"))
        ->property("rendererChoices").toList();
    menu->setProperty("keyboardIndex", rendererChoices.size() + 1);
    QTRY_COMPARE(menu->property("keyboardIndex").toInt(),
                 rendererChoices.size() + 1);
    QTest::keyClick(fixture.window, Qt::Key_Return);
    QTRY_VERIFY(!menu->property("opened").toBool());
    QTRY_VERIFY(thumbnails->property("checked").toBool());
    QVERIFY(settings.value(QStringLiteral("Panels/leftThumbnailsEnabled"),
                           false).toBool());

    bool saved = false;
    QVERIFY(QMetaObject::invokeMethod(
        bridge, "setPanelThumbnailsEnabled", Q_RETURN_ARG(bool, saved),
        Q_ARG(int, 0), Q_ARG(bool, false)));
    QVERIFY(saved);
    QTRY_VERIFY(!thumbnails->property("checked").toBool());
}

void F4QuickViewSurfaceTests::rendererGroupingSubmenuMatchesParent()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    auto state = panel(0, true);
    state.remove("entries");
    state["fileFieldDescriptors"] = QVariantList{
        QVariantMap{{"id", "exif.iso"}, {"title", "ISO"}},
        QVariantMap{{"id", "video.resolution"}, {"title", "Video resolution"}}};
    fixture.shell.deliverCompactPresentation({
        {"type", "scene_patch"}, {"side", 0}, {"panel", state}});
    fixture.window->resize(1400, 1000);
    auto *menu = fixture.window->findChild<QObject *>("panelRendererMenu-0");
    auto *submenu = fixture.window->findChild<QObject *>("panelGroupBySubmenu-0");
    QVERIFY(menu && submenu);
    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QTRY_VERIFY(menu->property("opened").toBool());
    const qreal dpr = fixture.window->devicePixelRatio();
    auto *firstIcon = visualItemWithObjectNamePrefix(fixture.window->contentItem(),
        QStringLiteral("panelRendererChoiceIcon-"));
    auto *firstLabel = visualItemWithObjectNamePrefix(fixture.window->contentItem(),
        QStringLiteral("panelRendererChoiceLabel-0-0"));
    auto *groupRow = fixture.item(QStringLiteral("panelRendererGroupByRow-0"));
    auto *groupIcon = fixture.item(QStringLiteral("panelRendererGroupByIcon-0"));
    auto *groupLabel = fixture.item(QStringLiteral("panelRendererGroupByLabel-0"));
    QVERIFY(firstIcon && firstLabel && groupRow && groupIcon && groupLabel);
    const qreal rowHeight = firstIcon->parentItem()->parentItem()->height();
    QCOMPARE(groupRow->height(), rowHeight);
    for (auto *row : firstIcon->parentItem()->parentItem()->parentItem()->childItems()) {
        if (row->property("choiceEnabled").toBool())
            QCOMPARE(row->height(), rowHeight);
    }
    QVERIFY(qAbs(rowHeight * dpr - qRound(rowHeight * dpr)) < 0.01);
    moveNativePointer(fixture.window, QPoint(1, 1));
    moveNativePointer(fixture.window, firstIcon->mapToScene(QPointF(4, 4)).toPoint());
    moveNativePointer(fixture.window, groupRow->mapToScene(QPointF(40, 15)).toPoint());
    QTRY_VERIFY(submenu->property("opened").toBool());
    auto *firstRow = firstIcon->parentItem()->parentItem();
    QTRY_COMPARE(firstRow->property("color").value<QColor>().alpha(), 0);
    QVERIFY(qAbs(groupIcon->mapToScene(QPointF()).x()
                 - firstIcon->mapToScene(QPointF()).x()) * dpr <= 1);
    QVERIFY(qAbs(groupLabel->mapToScene(QPointF()).x()
                 - firstLabel->mapToScene(QPointF()).x()) * dpr <= 1);
    moveNativePointer(fixture.window, QPoint(1, 1));
    QTest::qWait(100);
    QVERIFY(QMetaObject::invokeMethod(submenu, "close"));
    QTRY_VERIFY(!submenu->property("visible").toBool());
    for (const qreal menuX : {20.0, 1000.0}) {
        menu->setProperty("x", menuX);
        QVERIFY(QMetaObject::invokeMethod(menu, "openGroupByPopup"));
        QTRY_VERIFY(submenu->property("opened").toBool());
        QTest::qWait(100);
        fixture.window->requestUpdate();
        const QImage settledCapture = fixture.window->grabWindow();
        QVERIFY(!settledCapture.isNull());
        QTest::qWait(100);
        auto *background = submenu->property("background").value<QQuickItem *>();
        auto *parentBackground = menu->property("background").value<QQuickItem *>();
        QVERIFY(background && parentBackground);
        QCOMPARE(background->property("color"), parentBackground->property("color"));
        QCOMPARE(background->property("radius"), parentBackground->property("radius"));
        const qreal x = submenu->property("x").toReal();
        const qreal width = submenu->property("width").toReal();
        const qreal parentWidth = menu->property("width").toReal();
        const qreal gap = menuX == 20 ? x - menuX - parentWidth : menuX - x - width;
        QVERIFY2(qAbs(gap) * dpr <= 1,
                 qPrintable(QString("submenu gap %1, x %2").arg(gap).arg(x)));
        QVERIFY(x >= 0 && x + width <= fixture.window->width());
        QVERIFY(submenu->property("y").toReal() >= 0);
        QVERIFY(submenu->property("y").toReal() + submenu->property("height").toReal()
                <= fixture.window->height());
        QList<QQuickItem *> items;
        const auto collectItems = [&](auto &&self, QQuickItem *parent) -> void {
            for (auto *child : parent->childItems()) {
                items.append(child);
                self(self, child);
            }
        };
        collectItems(collectItems, fixture.window->contentItem());
        int checked = 0;
        for (auto *item : items) {
            const QString name = item->objectName();
            if (!item->isVisible()
                || !(name.startsWith("panelGroupChoice") || name.startsWith("panelRendererGroupBy")
                     || name.startsWith("panelRendererChoice") || name.startsWith("panelRendererHeading")
                     || name.startsWith("panelRendererZoomSeparator-") || name.startsWith("panelThumbnails"))
                || name.startsWith("panelGroupChoiceRow") || name.startsWith("panelRendererGroupByRow")
                || name.startsWith("panelRendererGroupByHighlight"))
                continue;
            verifyMenuLeaf(item, fixture.window);
            ++checked;
        }
        QVERIFY(checked >= 39);
        const QImage capture = fixture.window->grabWindow();
        QVERIFY(!capture.isNull());
        if (qEnvironmentVariableIsSet("F4_GROUP_MENU_CAPTURE"))
            QVERIFY(capture.save(qEnvironmentVariable("F4_GROUP_MENU_CAPTURE")));
        auto *choiceOne = visualItemWithObjectName(fixture.window->contentItem(),
            QStringLiteral("panelGroupChoiceRow-0-0"));
        QVERIFY(choiceOne);
        moveNativePointer(fixture.window, choiceOne->mapToScene(QPointF(40, 15)).toPoint());
        QTRY_COMPARE(submenu->property("currentIndex").toInt(), 0);
        QTest::keyClick(fixture.window, Qt::Key_Down);
        QTRY_COMPARE(submenu->property("currentIndex").toInt(), 2);
        QCOMPARE(choiceOne->property("color").value<QColor>().alpha(), 0);
        moveNativePointer(fixture.window, QPoint(1, 1));
        QTest::qWait(100);
        QTest::keyClick(fixture.window, Qt::Key_Left);
        QTRY_VERIFY(!submenu->property("opened").toBool());
        QVERIFY(menu->property("opened").toBool());
    }
    fixture.window->resize(1400, 400);
    QVERIFY(QMetaObject::invokeMethod(menu, "openGroupByPopup"));
    QTRY_VERIFY(submenu->property("opened").toBool());
    const auto choices = fixture.item(QStringLiteral("filePanel-0"))->property("groupChoices").toList();
    const int lastChoice = choices.size() - 1;
    const int selectableCount = std::count_if(choices.begin(), choices.end(), [](const QVariant &choice) {
        return !choice.toMap().value("separator").toBool();
    });
    for (int i = 1; i < selectableCount; ++i)
        QTest::keyClick(fixture.window, Qt::Key_Down);
    QTRY_COMPARE(submenu->property("currentIndex").toInt(), lastChoice);
    QTest::qWait(100);
    auto *lastLabel = visualItemWithObjectNamePrefix(fixture.window->contentItem(),
        QStringLiteral("panelGroupChoiceLabel-0-%1").arg(lastChoice));
    QVERIFY(lastLabel);
    const qreal labelY = lastLabel->mapToItem(fixture.window->contentItem(), QPointF()).y();
    QVERIFY(labelY >= submenu->property("y").toReal());
    QVERIFY(labelY + lastLabel->height() <= submenu->property("y").toReal()
        + submenu->property("height").toReal());
    QTest::keyClick(fixture.window, Qt::Key_Escape);
    QTRY_VERIFY(!submenu->property("opened").toBool());
    QVERIFY(menu->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(menu, "openGroupByPopup"));
    QTRY_VERIFY(submenu->property("opened").toBool());
    QVariantMap changedPanel = panel(0, true);
    changedPanel.remove("entries");
    changedPanel.insert("path", "D:/different-directory");
    fixture.shell.deliverCompactPresentation({
        {"type", "scene_patch"}, {"side", 0}, {"panel", changedPanel}});
    QTRY_VERIFY(!menu->property("opened").toBool());
    QTRY_VERIFY(!submenu->property("opened").toBool());
}

void F4QuickViewSurfaceTests::rendererZoomDragOwnsPressWhileMenuIsOpen()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    QVERIFY(QTest::qWaitForWindowExposed(fixture.window));
    auto *left = visualItemWithObjectNamePrefix(fixture.window->contentItem(),
        QStringLiteral("testGalleryPanel-0"));
    auto *right = visualItemWithObjectNamePrefix(fixture.window->contentItem(),
        QStringLiteral("testGalleryPanel-1"));
    auto *menu = fixture.window->findChild<QObject *>("panelRendererMenu-0");
    auto *slider = fixture.item(QStringLiteral("panelRendererZoomSlider-0"));
    auto *button = fixture.item(QStringLiteral("panelRendererButton-0"));
    QVERIFY(left);
    QVERIFY(right);
    QVERIFY(menu);
    QVERIFY(slider);
    QVERIFY(button);
    QTRY_VERIFY(left->property("dropInputEnabled").toBool());
    QTRY_VERIFY(right->property("dropInputEnabled").toBool());

    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
    QTRY_VERIFY(menu->property("opened").toBool());
    QTest::qWait(100);
    // Native file drag checks these flags before Qt Quick delivers the press.
    QVERIFY(!left->property("dropInputEnabled").toBool());
    QVERIFY(!right->property("dropInputEnabled").toBool());
    const QPoint start = slider->mapToScene(
        QPointF(slider->width() / 4, slider->height() / 2)).toPoint();
    const QPoint end = slider->mapToScene(
        QPointF(slider->width() * 3 / 4, slider->height() / 2)).toPoint();
    QVERIFY2(QRect(QPoint(), fixture.window->size()).contains(start),
        qPrintable(QStringLiteral("Slider starts at (%1, %2)").arg(start.x()).arg(start.y())));
    QVERIFY(QRect(QPoint(), fixture.window->size()).contains(end));
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, start);
    QVERIFY(slider->property("pressed").toBool());
    QTest::mouseMove(fixture.window, start + (end - start) / 2);
    const qreal midpoint = slider->property("value").toReal();
    QTest::mouseMove(fixture.window, end);
    QVERIFY(slider->property("value").toReal() > midpoint);
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, end);
    QVERIFY(!slider->property("pressed").toBool());

    QVERIFY(QMetaObject::invokeMethod(menu, "close"));
    QTRY_VERIFY(left->property("dropInputEnabled").toBool());
    QTRY_VERIFY(right->property("dropInputEnabled").toBool());
}

void F4QuickViewSurfaceTests::rendererZoomDoubleClickResetsDensity()
{
    QuickViewFixture fixture(shellScene({}, 1), true);
    QVERIFY(fixture.window);
    QVERIFY(QTest::qWaitForWindowExposed(fixture.window));
    auto descriptor = panel(1, true);
    descriptor.remove("entries");
    descriptor.insert("galleryLayoutMode", "masonry");
    fixture.shell.deliverCompactPresentation({
        {"type", "scene_patch"}, {"side", 1}, {"panel", descriptor}});
    auto *menu = fixture.window->findChild<QObject *>("panelRendererMenu-1");
    auto *slider = fixture.item(QStringLiteral("panelRendererZoomSlider-1"));
    QVERIFY(menu && slider);
    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QTRY_VERIFY(menu->property("opened").toBool());
    QTest::qWait(100);
    fixture.shell.clearActions();
    const auto initial = slider->property("value").toReal();
    const QPoint position = slider->mapToScene(
        QPointF(slider->width() * 0.75, slider->height() / 2)).toPoint();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, position);
    QVERIFY(slider->property("value").toReal() > initial);
    const auto resets = [&] {
        QList<QVariantMap> result;
        for (const auto &action : fixture.shell.actions) {
            if (action.value("action").toString() == "panel.resetGalleryDensity")
                result.append(action);
        }
        return result;
    };
    QVERIFY(resets().isEmpty());

    QTest::mouseDClick(fixture.window, Qt::LeftButton, Qt::NoModifier, position);
    QTRY_COMPARE(resets().size(), 1);
    QCOMPARE(resets().first().value("side").toInt(), 1);
    QCOMPARE(resets().first().value("layoutMode").toString(), QStringLiteral("masonry"));
    QVERIFY(menu->property("opened").toBool());
}

void F4QuickViewSurfaceTests::rendererZoomControlsFollowLayoutCapability()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);

    auto *menu = fixture.window->findChild<QObject *>(
        QStringLiteral("panelRendererMenu-0"));
    auto *zoomRow = fixture.item(QStringLiteral("panelRendererZoomRow-0"));
    auto *zoomSlider = fixture.item(
        QStringLiteral("panelRendererZoomSlider-0"));
    QVERIFY(menu);
    QVERIFY(zoomRow);
    QVERIFY(zoomSlider);
    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QTRY_VERIFY_WITH_TIMEOUT(zoomRow->isVisible(), 3000);
    QVERIFY(zoomSlider->isVisible());

    QVariantMap compactPanel = panel(0, true);
    compactPanel.remove(QStringLiteral("entries"));
    compactPanel.insert(QStringLiteral("galleryLayoutMode"),
                        QStringLiteral("details"));
    compactPanel.insert(QStringLiteral("galleryDensity"), 61);
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), compactPanel},
    });
    QTRY_VERIFY_WITH_TIMEOUT(zoomRow->isVisible(), 3000);
    QVERIFY(zoomSlider->isVisible());

    compactPanel.insert(QStringLiteral("galleryLayoutMode"),
                        QStringLiteral("columns"));
    compactPanel.insert(QStringLiteral("galleryDensity"), 34);
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), compactPanel},
    });
    QTRY_VERIFY_WITH_TIMEOUT(zoomRow->isVisible(), 3000);
    QVERIFY(zoomSlider->isVisible());

    compactPanel.insert(QStringLiteral("galleryLayoutMode"),
                        QStringLiteral("icons"));
    compactPanel.insert(QStringLiteral("galleryDensity"), 64);
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), compactPanel},
    });
    QTRY_VERIFY_WITH_TIMEOUT(zoomRow->isVisible(), 3000);
    QVERIFY(zoomSlider->isVisible());
    QVERIFY(QMetaObject::invokeMethod(menu, "close"));
}

void F4QuickViewSurfaceTests::panelFileInfoSettingKeepsStatusOverlayAndContentGeometry()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    QQuickItem *const leftPanel = fixture.item(QStringLiteral("filePanel-0"));
    QQuickItem *const footer = fixture.item(QStringLiteral("panelStatus-0"));
    QQuickItem *const loader = fixture.item(QStringLiteral("galleryPanelContent-0"));
    QVERIFY(leftPanel);
    QVERIFY(footer);
    QVERIFY(loader);
    QTRY_VERIFY_WITH_TIMEOUT(loader->property("item").value<QObject *>(), 3000);
    QObject *const galleryHost = loader->property("item").value<QObject *>();
    QTRY_VERIFY_WITH_TIMEOUT(footer->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(footer->height() > 0.0, 3000);
    const qreal footerHeight = footer->height();
    const qreal contentHeightWithFooter = loader->height();

    QVariantMap projectedPanel = panel(0, true);
    projectedPanel.remove(QStringLiteral("entries"));
    projectedPanel.remove(QStringLiteral("highlightStyles"));
    projectedPanel.insert(QStringLiteral("showFileInfo"), false);
    QSignalSpy sceneChanged(&fixture.shell, &TestShell::sceneChanged);
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), projectedPanel},
    });

    QTRY_VERIFY_WITH_TIMEOUT(footer->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(footer->height() - footerHeight) < 0.01, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(loader->height() - contentHeightWithFooter) < 0.01, 3000);
    QCOMPARE(sceneChanged.size(), 0);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-0")), leftPanel);
    QCOMPARE(fixture.item(QStringLiteral("galleryPanelContent-0")), loader);
    QCOMPARE(loader->property("item").value<QObject *>(), galleryHost);

    projectedPanel.insert(QStringLiteral("showFileInfo"), true);
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), projectedPanel},
    });
    QTRY_VERIFY_WITH_TIMEOUT(footer->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(footer->height() - footerHeight) < 0.01, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(loader->height() - contentHeightWithFooter) < 1.0, 3000);
    QCOMPARE(sceneChanged.size(), 0);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-0")), leftPanel);
    QCOMPARE(loader->property("item").value<QObject *>(), galleryHost);
}

void F4QuickViewSurfaceTests::fastFindOverlayIsIndependentFromPanelFooter()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    fixture.window->resize(1900, 900);
    QQuickItem *const leftPanel = fixture.item(QStringLiteral("filePanel-0"));
    QQuickItem *const footer = fixture.item(QStringLiteral("panelStatus-0"));
    QQuickItem *const footerSelection = fixture.item(
        QStringLiteral("panelStatusFiles-0"));
    QQuickItem *const overlay = fixture.item(
        QStringLiteral("panelFastFindOverlay-0"));
    QQuickItem *const overlayText = fixture.item(
        QStringLiteral("panelFastFindText-0"));
    QQuickItem *const overlayCursor = fixture.item(
        QStringLiteral("panelFastFindCursor-0"));
    QQuickItem *const loader = fixture.item(
        QStringLiteral("galleryPanelContent-0"));
    QVERIFY(leftPanel);
    QVERIFY(footer);
    QVERIFY(footerSelection);
    QVERIFY(overlay);
    QVERIFY(!fixture.item(QStringLiteral("panelFastFindHeader-0")));
    QVERIFY(overlayText);
    QVERIFY(overlayCursor);
    QVERIFY(loader);
    QTRY_VERIFY_WITH_TIMEOUT(loader->property("item").value<QObject *>(),
                             3000);
    QObject *const galleryHost = loader->property("item").value<QObject *>();
    QVERIFY(!overlay->isVisible());

    QVariantMap projectedPanel = panel(0, true);
    projectedPanel.remove(QStringLiteral("entries"));
    projectedPanel.remove(QStringLiteral("highlightStyles"));
    projectedPanel.insert(QStringLiteral("showFileInfo"), false);
    projectedPanel.insert(QStringLiteral("fastFind"), false);
    projectedPanel.insert(QStringLiteral("fastFindText"), QString{});
    projectedPanel.insert(QStringLiteral("selectedCount"), 7);
    projectedPanel.insert(QStringLiteral("selectedFiles"), 7);
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), projectedPanel},
    });

    QTRY_VERIFY_WITH_TIMEOUT(footer->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!overlay->isVisible(), 3000);
    const qreal contentHeightWithoutFooter = loader->height();

    projectedPanel.insert(QStringLiteral("fastFind"), true);
    projectedPanel.insert(QStringLiteral("fastFindText"),
                          QStringLiteral("needle"));
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), projectedPanel},
    });

    QTRY_VERIFY_WITH_TIMEOUT(overlay->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(overlayCursor->isVisible(), 1000);
    QCOMPARE(overlayText->property("text").toString(),
             QStringLiteral("needle"));
    const QColor normalSearchColor = overlayText->property("color").value<QColor>();
    projectedPanel.insert(QStringLiteral("fastFindNoMatch"), true);
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), projectedPanel},
    });
    QTRY_VERIFY(overlayText->property("color").value<QColor>() != normalSearchColor);
    const QColor noMatchColor = overlayText->property("color").value<QColor>();
    QVERIFY(noMatchColor.red() > noMatchColor.green());
    QVERIFY(noMatchColor.green() > 0);
    QCOMPARE(overlayCursor->property("color").value<QColor>(), noMatchColor);
    projectedPanel.insert(QStringLiteral("fastFindNoMatch"), false);
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), projectedPanel},
    });
    QTRY_COMPARE(overlayText->property("color").value<QColor>(), normalSearchColor);
    qInfo() << "[FIX:quick-search-no-match] red tint and recovery verified";
    QVERIFY(overlayCursor->x() > overlayText->x());
    QVERIFY(overlayCursor->x() < overlayText->x() + overlayText->width());
    const qreal dpr = fixture.window->property("dpr").toReal();
    const qreal expectedCursorWidth = std::round(2.0 * dpr) / dpr;
    QCOMPARE(overlayCursor->width(), expectedCursorWidth);
    QVERIFY(overlayCursor->height() > 0.0);
    QCOMPARE(footerSelection->property("text").toString(),
             QStringLiteral("7"));
    QVERIFY(footer->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(overlay->x() + overlay->width() / 2.0
             - leftPanel->width() / 2.0) * dpr <= 1,
        1000);
    QVERIFY(overlay->property("radius").toReal() > 0.0);
    QVERIFY(qAbs(loader->height() - contentHeightWithoutFooter) < 0.01);
    QVERIFY(overlay->z() > loader->z());
    QVERIFY(overlay->y() >= loader->y());
    QVERIFY(overlay->y() + overlay->height()
            <= loader->y() + loader->height() + 0.01);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-0")), leftPanel);
    QCOMPARE(loader->property("item").value<QObject *>(), galleryHost);

    const QColor dialogBackground(QStringLiteral("#26384a"));
    const QColor queryTextColor(QStringLiteral("#f4d35e"));
    fixture.window->setProperty("dialogBg", dialogBackground);
    fixture.window->setProperty("textColor", queryTextColor);
    QTRY_COMPARE_WITH_TIMEOUT(overlay->property("color").value<QColor>(),
                               dialogBackground, 1000);
    QTRY_COMPARE_WITH_TIMEOUT(overlayText->property("color").value<QColor>(),
                              queryTextColor, 1000);

    projectedPanel.insert(QStringLiteral("showFileInfo"), true);
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), projectedPanel},
    });
    QTRY_VERIFY_WITH_TIMEOUT(footer->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(overlay->isVisible(), 3000);
    QVERIFY(qAbs(overlay->y() + overlay->height() - footer->y() - footer->height()) < 0.01);
    QVERIFY(qAbs(loader->height() - contentHeightWithoutFooter) < 0.01);

    projectedPanel.insert(QStringLiteral("showFileInfo"), false);
    projectedPanel.insert(QStringLiteral("fastFind"), false);
    projectedPanel.insert(QStringLiteral("fastFindText"), QString{});
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), projectedPanel},
    });
    QTRY_VERIFY_WITH_TIMEOUT(footer->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!overlay->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!overlayCursor->isVisible(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(loader->height() - contentHeightWithoutFooter) < 0.01, 3000);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-0")), leftPanel);
    QCOMPARE(loader->property("item").value<QObject *>(), galleryHost);
}

void F4QuickViewSurfaceTests::nativeFontRolesUsePlatformDefaultsAt175Percent()
{
    const QString uiFontFamily = QStringLiteral("F4 Platform UI Test");
    const QString fixedFontFamily = QStringLiteral("F4 Platform Fixed Test");

    QVariantMap scene = shellScene({}, 0);
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantList panels = shell.value(QStringLiteral("panels")).toList();
    QVariantMap leftPanel = panels.at(0).toMap();
    leftPanel.insert(QStringLiteral("fastFind"), true);
    leftPanel.insert(QStringLiteral("fastFindText"),
                     QStringLiteral("Native UI"));
    panels[0] = leftPanel;
    shell.insert(QStringLiteral("panels"), panels);
    shell.insert(QStringLiteral("commandLine"), QVariantMap{
        {QStringLiteral("visible"), true},
        {QStringLiteral("prompt"), QStringLiteral("zoin$ ")},
        {QStringLiteral("text"), QStringLiteral("echo fixed-width")},
        {QStringLiteral("cursorPosition"), 16},
    });
    scene.insert(QStringLiteral("shell"), shell);

    QuickViewFixture fixture(scene, true, true, {}, {}, uiFontFamily,
                             fixedFontFamily);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    QVERIFY2(qAbs(dpr - 1.75) < 0.001,
             "Run this regression with QT_SCALE_FACTOR=1.75");
    fixture.window->resize(1200, 700);
    QCoreApplication::processEvents();

    auto *fonts = fixture.window->property("typography").value<QObject *>();
    QVERIFY(fonts);
    fixture.engine.rootContext()->setContextProperty(
        QStringLiteral("f4GuiFontPixelSize"), 17);
    fonts->setProperty("defaultUiSize", 15);
    QCOMPARE(fixture.window->property("guiMonospaceFontPixelSize").toInt(), 15);
    QCOMPARE(fonts->property("platformMonoSize").toInt(), 15);

    QCOMPARE(fixture.window->property("uiFontFamily").toString(),
             uiFontFamily);
    QCOMPARE(fixture.window->property("guiMonospaceFontFamily").toString(),
             fixedFontFamily);

    QQuickItem *const grid = fixture.item(QStringLiteral("vtuiGrid"));
    QQuickItem *const uiLeaf = fixture.item(
        QStringLiteral("panelFastFindText-0"));
    QQuickItem *const fixedLeaf = fixture.item(
        QStringLiteral("commandLineInput"));
    QVERIFY(grid);
    QVERIFY(uiLeaf);
    QVERIFY(fixedLeaf);
    QTRY_VERIFY_WITH_TIMEOUT(uiLeaf->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(fixedLeaf->isVisible(), 3000);
    QCOMPARE(grid->property("fontFamily").toString(), fixedFontFamily);
    QCOMPARE(uiLeaf->property("font").value<QFont>().family(), uiFontFamily);
    QCOMPARE(fixedLeaf->property("font").value<QFont>().family(),
             fixedFontFamily);
    QCOMPARE(fixedLeaf->property("font").value<QFont>().pixelSize(), 15);

    QQuickItem *const content = fixture.window->contentItem();
    const auto verifyLeaf = [content, dpr](QQuickItem *leaf) {
        const QPointF origin = leaf->mapToItem(content, QPointF{});
        const QPointF physical = origin * dpr;
        const QString details = QStringLiteral(
            "%1 origin is (%2, %3) physical px")
                                    .arg(leaf->objectName())
                                    .arg(physical.x(), 0, 'f', 6)
                                    .arg(physical.y(), 0, 'f', 6);
        QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < 0.001,
                 qPrintable(details));
        QVERIFY2(qAbs(physical.y() - qRound64(physical.y())) < 0.001,
                 qPrintable(details));
        QVERIFY2(qAbs(leaf->width() * dpr - qRound64(leaf->width() * dpr)) < 0.001,
                 qPrintable(leaf->objectName()));
        QVERIFY2(qAbs(leaf->height() * dpr - qRound64(leaf->height() * dpr)) < 0.001,
                 qPrintable(leaf->objectName()));
        QCOMPARE(leaf->mapToItem(content, QPointF(1, 0)) - origin,
                 QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(content, QPointF(0, 1)) - origin,
                 QPointF(0, 1));
    };
    verifyLeaf(uiLeaf);
    verifyLeaf(fixedLeaf);

    QImage frame;
    QTRY_VERIFY_WITH_TIMEOUT(
        !(frame = fixture.window->grabWindow()).isNull(), 3000);
    QVERIFY(frame.save(QStringLiteral(
        "/tmp/f4-native-font-policy-175.png")));
    const qreal scaleX = qreal(frame.width()) / fixture.window->width();
    const qreal scaleY = qreal(frame.height()) / fixture.window->height();
    const auto verifyRenderedText = [content, &frame, scaleX, scaleY](
                                        QQuickItem *leaf) {
        const QPointF origin = leaf->mapToItem(content, QPointF{});
        const QRect cropRect(
            qFloor(origin.x() * scaleX), qFloor(origin.y() * scaleY),
            qCeil(leaf->width() * scaleX),
            qCeil(leaf->height() * scaleY));
        const QImage crop = frame.copy(cropRect.intersected(frame.rect()));
        QVERIFY2(!crop.isNull(), qPrintable(leaf->objectName()));
        const QColor foreground = leaf->property("color").value<QColor>();
        int foregroundPixels = 0;
        for (int y = 0; y < crop.height(); ++y) {
            for (int x = 0; x < crop.width(); ++x) {
                const QColor pixel = crop.pixelColor(x, y);
                const int distance = qAbs(pixel.red() - foreground.red())
                                   + qAbs(pixel.green() - foreground.green())
                                   + qAbs(pixel.blue() - foreground.blue());
                if (pixel.alpha() > 0 && distance <= 36)
                    ++foregroundPixels;
            }
        }
        QVERIFY2(foregroundPixels >= 4,
                 qPrintable(QStringLiteral(
                     "%1 rendered only %2 foreground-like pixels")
                                .arg(leaf->objectName())
                                .arg(foregroundPixels)));
    };
    verifyRenderedText(uiLeaf);
    verifyRenderedText(fixedLeaf);
}

void F4QuickViewSurfaceTests::fastFindOverlayAvoidsStatusAndStaysPixelAligned()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    const auto dpr = fixture.window->devicePixelRatio();
    if (qEnvironmentVariable("QT_SCALE_FACTOR") == "1.75") QCOMPARE(dpr, 1.75);
    int centered = 0;
    int shifted = 0;
    for (const int windowWidth : {1901, 1103, 741, 1901}) {
        fixture.window->resize(windowWidth, 900);
        for (int scenario = 0; scenario < 3; ++scenario) {
            for (int side = 0; side < 2; ++side) {
                auto state = panel(side, side == 0);
                state.remove("entries");
                state.remove("highlightStyles");
                state["fastFind"] = true;
                state["fastFindText"] = scenario == 2
                    ? "a-long-search-query-that-needs-to-be-elided-in-a-narrow-panel" : "needle";
                state["selectedCount"] = scenario == 1 ? 1358023 : 0;
                state["selectedFiles"] = 1234567;
                state["selectedDirectories"] = 123456;
                state["selectedSize"] = 999.9 * (1LL << 30);
                state["totalFiles"] = 3279;
                state["totalDirectories"] = 112;
                state["totalSize"] = 59.4 * (1LL << 30);
                state["freeSpaceKnown"] = true;
                state["freeSpace"] = 135.0 * (1LL << 30);
                state["diskTotalSpace"] = 12.7 * (1LL << 40);
                fixture.shell.deliverCompactPresentation({
                    {"type", "scene_patch"}, {"side", side}, {"panel", state}});
            }
            QTest::qWait(80);
            for (int side = 0; side < 2; ++side) {
                const QString suffix = "-" + QString::number(side);
                auto *panelItem = fixture.item("filePanel" + suffix);
                auto *overlay = fixture.item("panelFastFindOverlay" + suffix);
                auto *status = fixture.item("panelStatus" + suffix);
                QVERIFY(panelItem && overlay && status);
                QVERIFY(overlay->isVisible() && status->isVisible());
                for (const auto *prefix : {"panelFastFindText", "panelFastFindIcon",
                                           "panelFastFindCursor", "panelFastFindOverlay"}) {
                    auto *item = fixture.item(prefix + suffix);
                    QVERIFY(item);
                    const auto origin = item->mapToItem(fixture.window->contentItem(), QPointF());
                    const auto physical = origin*dpr;
                    qInfo() << item->objectName() << "physical origin" << physical;
                    QVERIFY2(qAbs(physical.x()-qRound64(physical.x())) < .01
                             && qAbs(physical.y()-qRound64(physical.y())) < .01,
                        qPrintable(QString("%1 physical %2,%3").arg(item->objectName())
                            .arg(physical.x()).arg(physical.y())));
                    QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
                    QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
                    QVERIFY(qAbs(item->width()*dpr-qRound64(item->width()*dpr)) < .01);
                    QVERIFY(qAbs(item->height()*dpr-qRound64(item->height()*dpr)) < .01);
                    const auto local = item->mapToItem(overlay, QPointF());
                    QVERIFY(local.x() >= -.01 && local.y() >= -.01);
                    QVERIFY(local.x()+item->width() <= overlay->width()+.01);
                    QVERIFY(local.y()+item->height() <= overlay->height()+.01);
                }
                const auto searchOrigin = overlay->mapToItem(panelItem, QPointF());
                const auto statusOrigin = status->mapToItem(panelItem, QPointF());
                const qreal gap = fixture.window->property("panelContentSpacing").toReal();
                QVERIFY(qAbs(searchOrigin.y()+overlay->height() - panelItem->height()+gap)*dpr <= 1);
                QVERIFY(searchOrigin.x()*dpr >= gap*dpr-1);
                QVERIFY((statusOrigin.x()-searchOrigin.x()-overlay->width())*dpr >= gap*dpr-1);
                const qreal centeredX = (panelItem->width()-overlay->width())/2;
                if (centeredX+overlay->width()+gap <= statusOrigin.x()) {
                    QVERIFY(qAbs(searchOrigin.x()-centeredX)*dpr <= 1);
                    ++centered;
                } else {
                    QVERIFY(qAbs(searchOrigin.x()+overlay->width()+gap-statusOrigin.x())*dpr <= 1);
                    ++shifted;
                }
            }
            const auto capture = fixture.window->grabWindow();
            QVERIFY(!capture.isNull());
            if (qEnvironmentVariableIsSet("F4_FAST_FIND_CAPTURE"))
                QVERIFY(capture.save(qEnvironmentVariable("F4_FAST_FIND_CAPTURE")
                    + QString("-%1-%2.png").arg(windowWidth).arg(scenario)));
        }
    }
    QVERIFY(centered > 0 && shifted > 0);
}

void F4QuickViewSurfaceTests::semanticHorizontalSplitStaysOnNativeSurface()
{
    QVariantMap scene = shellScene();
    scene.insert(QStringLiteral("width"), 100);
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    shell.insert(QStringLiteral("panelLayout"), QVariantMap{
        {QStringLiteral("columns"), 100},
        {QStringLiteral("splitColumn"), 44},
        {QStringLiteral("leftBottomInsetRows"), 0},
        {QStringLiteral("rightBottomInsetRows"), 0},
    });
    scene.insert(QStringLiteral("shell"), shell);

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *grid = fixture.item<TestGrid>(QStringLiteral("vtuiGrid"));
    auto *left = fixture.item(QStringLiteral("filePanel-0"));
    auto *right = fixture.item(QStringLiteral("filePanel-1"));
    QVERIFY(grid);
    QVERIFY(left);
    QVERIFY(right);

    QTRY_VERIFY_WITH_TIMEOUT(!grid->renderingEnabled(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.window->property("panelSplitRatio").toReal() - 0.44)
            < 0.0001,
        3000);
    const qreal expectedSplit = fixture.window->width() * 0.44;
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(left->width() - expectedSplit) < 1.0, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(right->x() - expectedSplit) < 1.0, 3000);

    QVariant fallback;
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "needsFallbackGrid",
                                      Q_RETURN_ARG(QVariant, fallback)));
    QVERIFY(!fallback.toBool());

    auto *splitter = fixture.item(QStringLiteral("mainPanelSplitter"));
    QVERIFY(splitter);
    const QPointF splitterOrigin = splitter->mapToItem(
        fixture.window->contentItem(), QPointF{});
    const QPoint splitterCenter = (splitterOrigin
                                   + QPointF(splitter->width() / 2,
                                             splitter->height() / 2))
                                      .toPoint();
    QTest::mouseDClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                       splitterCenter);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.window->property("panelSplitRatio").toReal() - 0.5)
            < 0.0001,
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(left->width() - fixture.window->width() * 0.5)
                                 < 1.0,
                             3000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(right->x() - fixture.window->width() * 0.5)
                                 < 1.0,
                             3000);
}

void F4QuickViewSurfaceTests::galleryPanelColorsAreGroupedAndRemainLive()
{
    QuickViewFixture fixture(shellScene(), true);
    QVERIFY(fixture.window);

    auto *loader = fixture.item(QStringLiteral("galleryPanelContent-0"));
    auto *path = fixture.item(QStringLiteral("panelPathTitle-0"));
    auto *panelHeader = fixture.item(QStringLiteral("panelHeader-0"));
    auto *panelHeaderPanelBackground = fixture.item(
        QStringLiteral("panelHeaderPanelBackground-0"));
    QVERIFY(loader);
    QVERIFY(path);
    QVERIFY(panelHeader);
    QVERIFY(panelHeaderPanelBackground);
    QTRY_COMPARE_WITH_TIMEOUT(loader->property("status").toInt(), 1, 3000);
    QObject *const gallery = loader->property("item").value<QObject *>();
    QVERIFY(gallery);

    const QVariantList definitions =
        fixture.window->property("themeColorDefinitions").toList();
    QStringList panelColorIds;
    for (const QVariant &definitionValue : definitions) {
        const QVariantMap definition = definitionValue.toMap();
        if (definition.value(QStringLiteral("group")).toString()
            == QStringLiteral("Panel Colors")) {
            panelColorIds.append(
                definition.value(QStringLiteral("id")).toString());
        }
    }
    for (const QString &required : {
             QStringLiteral("galleryPanelBackgroundColor"),
             QStringLiteral("galleryTextColor"),
             QStringLiteral("galleryCardCursorBorderColor"),
             QStringLiteral("galleryItemHoverColor"),
             QStringLiteral("galleryPreviewBackdropColor"),
             QStringLiteral("galleryScrollBarHandleColor"),
             QStringLiteral("galleryScrollBarTrackHoverColor"),
             QStringLiteral("galleryPathTextColor"),
         }) {
        QVERIFY2(panelColorIds.contains(required), qPrintable(required));
    }

    const QColor textColor(QStringLiteral("#123456"));
    const QColor cursorBorder(QStringLiteral("#234567"));
    const QColor cardHover(QStringLiteral("#345678"));
    const QColor scrollHandle(QStringLiteral("#456789"));
    const QColor scrollTrack(QStringLiteral("#556677"));
    const QColor pathText(QStringLiteral("#6789ab"));
    const QColor pathBackground(QStringLiteral("#223344"));
    const QColor titleBarBackground(QStringLiteral("#112233"));
    const QColor panelHeaderBackground(QStringLiteral("#80445566"));
    const QColor fileText(QStringLiteral("#aabbcc"));
    const QColor folderText(QStringLiteral("#ddeeff"));

    QVERIFY(fixture.window->setProperty("titleBarBg", titleBarBackground));
    QVERIFY(fixture.window->setProperty("panelPathBg",
                                        panelHeaderBackground));
    QVERIFY(fixture.window->setProperty("galleryTextColor", textColor));
    QVERIFY(fixture.window->setProperty("galleryFileTextColor", fileText));
    QVERIFY(fixture.window->setProperty("galleryFolderTextColor", folderText));
    QVERIFY(fixture.window->setProperty("galleryCardCursorBorderColor",
                                        cursorBorder));
    QVERIFY(fixture.window->setProperty("galleryItemHoverColor", cardHover));
    QVERIFY(fixture.window->setProperty("galleryScrollBarHandleColor",
                                        scrollHandle));
    QVERIFY(fixture.window->setProperty("galleryScrollBarTrackHoverColor",
                                        scrollTrack));
    QVERIFY(fixture.window->setProperty("galleryPathTextColor", pathText));
    QVERIFY(fixture.window->setProperty("galleryPathBackgroundColor",
                                        pathBackground));

    const auto liveTheme = [gallery] {
        return qmlObjectProperties(gallery->property("theme"));
    };
    QTRY_COMPARE_WITH_TIMEOUT(
        liveTheme().value(QStringLiteral("panelBackground")).value<QColor>()
            .alpha(),
        0, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(
        gallery->property("groupHeaderBackdropColor").value<QColor>(),
        fixture.window->property("windowBackgroundColor").value<QColor>(),
        3000);
    const QColor livePanelBackground =
        liveTheme().value(QStringLiteral("panelBackground")).value<QColor>();
    QCOMPARE(livePanelBackground.alpha(), 0);
    const QColor stickyHeaderBackdrop = gallery
        ->property("groupHeaderBackdropColor").value<QColor>();
    QCOMPARE(stickyHeaderBackdrop.alpha(), 255);
    QCOMPARE(stickyHeaderBackdrop,
             fixture.window->property("windowBackgroundColor").value<QColor>());
    QTRY_COMPARE_WITH_TIMEOUT(
        liveTheme().value(QStringLiteral("text")).value<QColor>(), textColor,
        3000);
    QCOMPARE(liveTheme().value(QStringLiteral("cardCursorBorder"))
                 .value<QColor>(),
             cursorBorder);
    QCOMPARE(liveTheme().value(QStringLiteral("itemHover")).value<QColor>(),
             cardHover);
    QCOMPARE(liveTheme().value(QStringLiteral("fileText")).value<QColor>(),
             fileText);
    QCOMPARE(liveTheme().value(QStringLiteral("folderText")).value<QColor>(),
             folderText);
    QCOMPARE(liveTheme().value(QStringLiteral("neutralFileTextColors")).toBool(),
             true);
    QCOMPARE(liveTheme().value(QStringLiteral("scrollBarHandle"))
                 .value<QColor>(),
             scrollHandle);
    QCOMPARE(liveTheme().value(QStringLiteral("scrollBarTrackHovered"))
                 .value<QColor>(),
             scrollTrack);
    QTRY_COMPARE_WITH_TIMEOUT(path->property("pathTextColor").value<QColor>(),
                              pathText, 3000);
    QCOMPARE(path->property("pathBackgroundColor").value<QColor>(),
             pathBackground);
    QCOMPARE(panelHeader->property("color").value<QColor>(),
             titleBarBackground);
    QCOMPARE(panelHeaderPanelBackground->property("color").value<QColor>(),
             panelHeaderBackground);
    QCOMPARE(loader->property("item").value<QObject *>(), gallery);
}

void F4QuickViewSurfaceTests::themeConfiguratorExposesOnlyLiveColorProperties()
{
    QuickViewFixture fixture(shellScene(), true);
    QVERIFY(fixture.window);

    const QVariantList definitions =
        fixture.window->property("themeColorDefinitions").toList();
    QStringList colorIds;
    for (const QVariant &definitionValue : definitions) {
        colorIds.append(definitionValue.toMap()
                            .value(QStringLiteral("id"))
                            .toString());
    }

    for (const QString &obsolete : {
             QStringLiteral("terminalBg"),
             QStringLiteral("markedBg"),
             QStringLiteral("markedText"),
             QStringLiteral("folderIconColor"),
             QStringLiteral("galleryFolderIconColor"),
             QStringLiteral("panelBg"),
             QStringLiteral("panelBgAlt"),
             QStringLiteral("panelHeaderBg"),
             QStringLiteral("panelBorder"),
             QStringLiteral("chromeBg"),
         }) {
        QVERIFY2(!colorIds.contains(obsolete), qPrintable(obsolete));
        QVERIFY(!fixture.window->property(obsolete.toUtf8().constData())
                     .isValid());
    }

    for (const QString &required : {
             QStringLiteral("commandLineBg"),
              QStringLiteral("titleBarBg"),
              QStringLiteral("fBarBg"),
              QStringLiteral("separatorActiveColor"),
              QStringLiteral("galleryFileTextColor"),
              QStringLiteral("galleryFolderTextColor"),
         }) {
        QVERIFY2(colorIds.contains(required), qPrintable(required));
    }

    const QVariantMap expectedDefaults{
        {QStringLiteral("windowBackgroundColor"), QStringLiteral("#191d23")},
        {QStringLiteral("titleBarBg"), QStringLiteral("#19202b")},
        {QStringLiteral("fBarBg"), QStringLiteral("#19202b")},
        {QStringLiteral("panelPathBg"), QStringLiteral("#26576478")},
        {QStringLiteral("commandLineBg"), QStringLiteral("#141921")},
        {QStringLiteral("separatorColor"), QStringLiteral("#2d3642")},
        {QStringLiteral("galleryPanelBackgroundColor"),
         QStringLiteral("#00000000")},
        {QStringLiteral("galleryViewerBackgroundColor"),
         QStringLiteral("#00000000")},
        {QStringLiteral("galleryItemBackgroundColor"),
         QStringLiteral("#00000000")},
        {QStringLiteral("galleryDirectoryBackgroundColor"),
         QStringLiteral("#00000000")},
        {QStringLiteral("galleryItemHoverColor"),
         QStringLiteral("#1a75afe5")},
        {QStringLiteral("galleryScrollBarHandleColor"),
         QStringLiteral("#434b57")},
        {QStringLiteral("galleryScrollBarBackgroundHoverColor"),
         QStringLiteral("#5f6875")},
        {QStringLiteral("galleryScrollBarHoverColor"),
         QStringLiteral("#7f8896")},
        {QStringLiteral("galleryScrollBarPressedColor"),
         QStringLiteral("#47515d")},
        {QStringLiteral("galleryPathBackgroundColor"),
         QStringLiteral("#00000000")},
        {QStringLiteral("galleryPathHoverColor"),
         QStringLiteral("#2a3745")},
    };
    QVariantMap configuredDefaults;
    for (const QVariant &definitionValue : definitions) {
        const QVariantMap definition = definitionValue.toMap();
        const QString id = definition.value(QStringLiteral("id")).toString();
        configuredDefaults.insert(
            id, definition.value(QStringLiteral("defaultColor")));
    }
    for (auto it = expectedDefaults.constBegin();
         it != expectedDefaults.constEnd(); ++it) {
        QVERIFY2(configuredDefaults.contains(it.key()),
                 qPrintable(it.key()));
        const QColor expected(it.value().toString());
        QCOMPARE(QColor(configuredDefaults.value(it.key()).toString()),
                 expected);
        QCOMPARE(fixture.window
                     ->property(it.key().toUtf8().constData())
                     .value<QColor>(), expected);
    }

    QStringList panelsGroupIds;
    QVariantMap activeAccent;
    for (const QVariant &definitionValue : definitions) {
        const QVariantMap definition = definitionValue.toMap();
        if (definition.value(QStringLiteral("group")).toString()
            == QStringLiteral("Panels"))
            panelsGroupIds.append(definition.value(QStringLiteral("id"))
                                    .toString());
        if (definition.value(QStringLiteral("id")).toString()
            == QStringLiteral("activeBorder")) {
            activeAccent = definition;
        }
    }
    QCOMPARE(panelsGroupIds, QStringList{QStringLiteral("panelPathBg")});
    QCOMPARE(activeAccent.value(QStringLiteral("group")).toString(),
             QStringLiteral("Icons & Accents"));
    QCOMPARE(activeAccent.value(QStringLiteral("name")).toString(),
             QStringLiteral("Attention / Active Label"));

    auto *loader = fixture.item(QStringLiteral("galleryPanelContent-0"));
    QVERIFY(loader);
    QTRY_COMPARE_WITH_TIMEOUT(loader->property("status").toInt(), 1, 3000);
    QObject *const gallery = loader->property("item").value<QObject *>();
    QVERIFY(gallery);
    const QVariantMap theme = qmlObjectProperties(gallery->property("theme"));
    for (const QString &unusedGalleryKey : {
             QStringLiteral("background"),
             QStringLiteral("backgroundAlternate"),
             QStringLiteral("border"),
             QStringLiteral("activeBorder"),
             QStringLiteral("marked"),
             QStringLiteral("chrome"),
             QStringLiteral("chromeText"),
         }) {
        QVERIFY2(!theme.contains(unusedGalleryKey),
                 qPrintable(unusedGalleryKey));
    }
}

void F4QuickViewSurfaceTests::themeDialogFontRenderingControlIsLiveAndThemeAware()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);

    auto *dialog = fixture.guiSettingsWindow();
    QVERIFY(dialog);
    auto *combo = dialog->findChild<QQuickItem *>(
        QStringLiteral("themeFontRenderTypeCombo"));
    QVERIFY(combo);
    auto *wheelCombo = dialog->findChild<QQuickItem *>(
        QStringLiteral("themeMouseWheelCombo"));
    QVERIFY(wheelCombo);
    QObject *const comboBackground = combo->findChild<QObject *>(
        QStringLiteral("themeFontRenderTypeComboBackground"));
    QVERIFY(comboBackground);

    QCOMPARE(fixture.textRenderingPolicy.options().size(), 3);
    QCOMPARE(fixture.window->property("fontRenderType").toInt(),
             int(QQuickWindow::NativeTextRendering));
    QCOMPARE(combo->property("currentText").toString(),
             QStringLiteral("NativeRendering"));
    QCOMPARE(fixture.window->property("mouseWheelMode").toString(),
             QStringLiteral("gui"));
    QCOMPARE(wheelCombo->property("currentText").toString(),
             QStringLiteral("GUI scrolling"));
    QCOMPARE(fixture.window->property("mouseWheelModeOptions")
                 .toList().size(), 2);

    const QColor dialogBackground(QStringLiteral("#102030"));
    const QColor controlBackground(QStringLiteral("#304050"));
    const QColor controlBorder(QStringLiteral("#405060"));
    const QColor accent(QStringLiteral("#607080"));
    const QColor selected(QStringLiteral("#708090"));
    for (const auto &entry : {
             qMakePair("dialogBg", dialogBackground),
             qMakePair("controlBg", controlBackground),
             qMakePair("controlBorder", controlBorder),
             qMakePair("dialogAccent", accent),
             qMakePair("selectedBg", selected),
         }) {
        QVERIFY(fixture.window->setProperty(entry.first, entry.second));
    }
    dialog->resize(720, 560);
    dialog->show();
    dialog->requestActivate();
    QCoreApplication::processEvents();

    QImage normalFrame;
    QTRY_VERIFY_WITH_TIMEOUT(
        !(normalFrame = dialog->grabWindow()).isNull(), 3000);
    QVERIFY(imageContainsColor(normalFrame, dialogBackground));
    QCOMPARE(comboBackground->property("color").value<QColor>(),
             controlBackground);
    QCOMPARE(comboBackground->property("testBorderColor").value<QColor>(),
             controlBorder);

    QVERIFY(QMetaObject::invokeMethod(combo, "forceActiveFocus"));
    QCoreApplication::processEvents();
    QCOMPARE(comboBackground->property("testBorderColor").value<QColor>(),
             accent);

    QObject *const popup = combo->property("popup").value<QObject *>();
    QVERIFY(popup);
    QVERIFY(QMetaObject::invokeMethod(popup, "open"));
    QTRY_VERIFY_WITH_TIMEOUT(popup->property("visible").toBool(), 1000);
    QImage selectedFrame;
    QTRY_VERIFY_WITH_TIMEOUT(
        !(selectedFrame = dialog->grabWindow()).isNull(), 3000);
    QVERIFY(imageContainsColor(selectedFrame, selected));
    QVERIFY(QMetaObject::invokeMethod(popup, "close"));
    QTRY_VERIFY_WITH_TIMEOUT(!popup->property("visible").toBool(), 1000);

    const QColor changedDialogBackground(QStringLiteral("#a0b0c0"));
    const QColor changedControlBackground(QStringLiteral("#b0c0d0"));
    QVERIFY(fixture.window->setProperty("dialogBg", changedDialogBackground));
    QVERIFY(fixture.window->setProperty("controlBg", changedControlBackground));
    QTRY_COMPARE_WITH_TIMEOUT(
        comboBackground->property("color").value<QColor>(),
        changedControlBackground, 3000);
    QImage changedFrame;
    QTRY_VERIFY_WITH_TIMEOUT(
        !(changedFrame = dialog->grabWindow()).isNull()
            && imageContainsColor(changedFrame, changedDialogBackground),
        3000);

    fixture.textRenderingPolicy.setRenderType(
        int(QQuickWindow::QtTextRendering));
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.window->property("fontRenderType").toInt(),
        int(QQuickWindow::QtTextRendering), 1000);
    QTRY_COMPARE_WITH_TIMEOUT(combo->property("currentText").toString(),
                              QStringLiteral("QtRendering"), 1000);
    QVERIFY(fixture.window->setProperty("mouseWheelMode",
                                        QStringLiteral("console")));
    QTRY_COMPARE_WITH_TIMEOUT(
        wheelCombo->property("currentText").toString(),
        QStringLiteral("F4 console"), 1000);
    QCOMPARE(fixture.window->property("mouseWheelMode").toString(),
             QStringLiteral("console"));
    QVERIFY(fixture.window->setProperty("mouseWheelMode",
                                        QStringLiteral("gui")));
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    fixture.textRenderingPolicy.setRenderType(
        int(QQuickWindow::CurveTextRendering));
    QTRY_COMPARE_WITH_TIMEOUT(
        combo->property("currentText").toString(),
        QStringLiteral("CurveRendering"), 1000);
#endif

    QMetaObject::invokeMethod(popup, "close");
    dialog->hide();
}

void F4QuickViewSurfaceTests::themeDialogIconSetControlIsLiveAndPersisted()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);

    auto *dialog = fixture.guiSettingsWindow();
    QVERIFY(dialog);
    auto *combo = dialog->findChild<QQuickItem *>(
        QStringLiteral("themeIconSetCombo"));
    QVERIFY(combo);

    QCOMPARE(fixture.window->property("iconSetName").toString(),
             QStringLiteral("lucide"));
    QCOMPARE(combo->property("currentText").toString(),
             QStringLiteral("Lucide"));
    const QVariantList options =
        fixture.window->property("iconSetOptions").toList();
    QCOMPARE(options.size(), 3);
    QCOMPARE(options.at(0).toMap().value(QStringLiteral("value")).toString(),
             QStringLiteral("lucide"));
    QCOMPARE(options.at(1).toMap().value(QStringLiteral("value")).toString(),
             QStringLiteral("system"));
    QCOMPARE(options.at(2).toMap().value(QStringLiteral("value")).toString(),
             QStringLiteral("zoin"));

    QVERIFY(QMetaObject::invokeMethod(
        fixture.window, "setIconSet", Q_ARG(QVariant, QStringLiteral("system"))));
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.window->property("iconSetName").toString(),
        QStringLiteral("system"), 1000);
    QTRY_COMPARE_WITH_TIMEOUT(combo->property("currentText").toString(),
                              QStringLiteral("Native"), 1000);
    QCOMPARE(fixture.icons.name(), QStringLiteral("system"));

    QVERIFY(QMetaObject::invokeMethod(fixture.window, "saveThemeToPersistence"));
    QCOMPARE(fixture.themePersistence.theme()
                 .value(QStringLiteral("iconSet"))
                 .toString(),
             QStringLiteral("system"));

    QVERIFY(QMetaObject::invokeMethod(
        fixture.window, "setIconSet", Q_ARG(QVariant, QStringLiteral("lucide"))));
    fixture.themePersistence.setTheme(
        {{QStringLiteral("iconSet"), QStringLiteral("system")}});
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.window->property("iconSetName").toString(),
        QStringLiteral("system"), 1000);
    QCOMPARE(fixture.icons.name(), QStringLiteral("system"));
    QVERIFY(fixture.shell.actions.isEmpty());

    QVERIFY(QMetaObject::invokeMethod(
        fixture.window, "setIconSet", Q_ARG(QVariant, QStringLiteral("zoin"))));
    QTRY_COMPARE(combo->property("currentText").toString(), QStringLiteral("Zoin"));
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "saveThemeToPersistence"));
    QCOMPARE(fixture.themePersistence.theme().value(QStringLiteral("iconSet")).toString(),
             QStringLiteral("zoin"));
    fixture.icons.setName("lucide");
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
    QTRY_COMPARE(fixture.icons.name(), QStringLiteral("zoin"));

    dialog->hide();
}

void F4QuickViewSurfaceTests::themeColorEditorUsesOklchCoordinates()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);

    auto *dialog = fixture.window->findChild<QQuickWindow *>(
        QStringLiteral("themeColorConfigurator"));
    QVERIFY(dialog);
    auto *hueSlider = dialog->findChild<QQuickItem *>(
        QStringLiteral("themeHueSlider"));
    auto *chromaSlider = dialog->findChild<QQuickItem *>(
        QStringLiteral("themeChromaSlider"));
    auto *chromaInput = dialog->findChild<QQuickItem *>(
        QStringLiteral("themeChromaInputBox"));
    QVERIFY(hueSlider);
    QVERIFY(chromaSlider);
    QVERIFY(chromaInput);

    const QColor red(QStringLiteral("#ff0000"));
    QVERIFY(QMetaObject::invokeMethod(
        dialog, "setFromColor", Qt::DirectConnection,
        Q_ARG(QVariant, QVariant(red))));

    // sRGB red is approximately OKLCH(0.628, 0.258, 29.2deg).
    const qreal hueDegrees = dialog->property("selectedHue").toReal() * 360;
    const qreal chroma = dialog->property("selectedChroma").toReal();
    const qreal lightness = dialog->property("selectedLightness").toReal();
    QVERIFY(qAbs(hueDegrees - 29.2) < 0.2);
    QVERIFY(qAbs(chroma - 0.258) < 0.002);
    QVERIFY(qAbs(lightness - 0.628) < 0.002);
    QCOMPARE(chromaSlider->property("from").toReal(), 0.0);
    QCOMPARE(chromaSlider->property("to").toReal(), 0.4);
    const qreal dialogDpr = dialog->devicePixelRatio();
    QCOMPARE(chromaInput->property("implicitWidth").toReal(),
             qRound(38.0 * dialogDpr) / dialogDpr);

    dialog->show();
    QTRY_VERIFY_WITH_TIMEOUT(dialog->isVisible(), 1000);
    constexpr qreal requestedChroma = 0.35;
    constexpr qreal initialHue = 0.20;
    constexpr qreal highLightness = 0.95;
    QVERIFY(dialog->setProperty("selectedChroma", requestedChroma));
    QVERIFY(dialog->setProperty("selectedHue", initialHue));
    QVERIFY(dialog->setProperty("selectedLightness", highLightness));
    QVERIFY(QMetaObject::invokeMethod(dialog, "applyCurrentColor",
                                      Qt::DirectConnection));
    QCOMPARE(dialog->property("selectedChroma").toReal(), requestedChroma);
    QCOMPARE(dialog->property("selectedHue").toReal(), initialHue);

    // L and H may require a different sRGB gamut mapping, but they must not
    // feed that mapped chroma back into the independent editor coordinate.
    constexpr qreal lowerLightness = 0.55;
    QVERIFY(dialog->setProperty("selectedLightness", lowerLightness));
    QVERIFY(QMetaObject::invokeMethod(dialog, "applyCurrentColor",
                                      Qt::DirectConnection));
    QCOMPARE(dialog->property("selectedChroma").toReal(), requestedChroma);
    QCOMPARE(dialog->property("selectedHue").toReal(), initialHue);

    constexpr qreal changedHue = 0.75;
    QVERIFY(dialog->setProperty("selectedHue", changedHue));
    QVERIFY(QMetaObject::invokeMethod(dialog, "applyCurrentColor",
                                      Qt::DirectConnection));
    QCOMPARE(dialog->property("selectedChroma").toReal(), requestedChroma);
    QCOMPARE(dialog->property("selectedLightness").toReal(),
             lowerLightness);
    dialog->hide();
}

void F4QuickViewSurfaceTests::themeConfiguratorRestoresSavedTheme()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);

    auto *dialog = fixture.window->findChild<QQuickWindow *>(
        QStringLiteral("themeColorConfigurator"));
    auto *footer = dialog ? dialog->findChild<QQuickItem *>(
        QStringLiteral("themeColorFooter")) : nullptr;
    auto *resetElementButton = dialog ? dialog->findChild<QQuickItem *>(
        QStringLiteral("themeResetElementButton")) : nullptr;
    auto *resetAllButton = dialog ? dialog->findChild<QQuickItem *>(
        QStringLiteral("themeResetAllButton")) : nullptr;
    auto *restoreSavedButton = dialog ? dialog->findChild<QQuickItem *>(
        QStringLiteral("themeRestoreSavedButton")) : nullptr;
    auto *saveButton = dialog ? dialog->findChild<QQuickItem *>(
        QStringLiteral("themeSaveButton")) : nullptr;
    auto *closeButton = dialog ? dialog->findChild<QQuickItem *>(
        QStringLiteral("themeCloseButton")) : nullptr;
    QVERIFY(dialog);
    QVERIFY(footer);
    QVERIFY(resetElementButton);
    QVERIFY(resetAllButton);
    QVERIFY(restoreSavedButton);
    QVERIFY(saveButton);
    QVERIFY(closeButton);

    dialog->resize(580, 560);
    dialog->show();
    QTRY_VERIFY_WITH_TIMEOUT(dialog->isVisible(), 1000);
    QCoreApplication::processEvents();
    const auto verifyFooterLayout = [&]() {
        qreal previousRight = 0;
        QStringList footerButtonGeometry;
        for (QQuickItem *button : {resetElementButton, resetAllButton,
                                   restoreSavedButton, saveButton,
                                   closeButton}) {
            const QPointF origin = button->mapToItem(footer, QPointF{});
            footerButtonGeometry.append(QStringLiteral("%1:%2+%3")
                                            .arg(button->objectName())
                                            .arg(origin.x())
                                            .arg(button->width()));
            QVERIFY(origin.x() >= previousRight);
            previousRight = origin.x() + button->width();
        }
        const QByteArray footerLayoutDetails = QStringLiteral(
            "footer buttons end at %1 but footer width is %2 (%3)")
                                                   .arg(previousRight)
                                                   .arg(footer->width())
                                                   .arg(
                                                       footerButtonGeometry.join(
                                                           QStringLiteral(", ")))
                                                   .toUtf8();
        QVERIFY2(previousRight <= footer->width(),
                 footerLayoutDetails.constData());
    };
    verifyFooterLayout();
    dialog->resize(720, 560);
    QCoreApplication::processEvents();
    verifyFooterLayout();

    const QColor savedWindowBackground(QStringLiteral("#112233"));
    const QColor savedLegacyChrome(QStringLiteral("#445566"));
    const QVariantMap savedTheme{
        {QStringLiteral("windowBackgroundColor"),
         savedWindowBackground.name(QColor::HexRgb)},
        {QStringLiteral("chromeBg"),
         savedLegacyChrome.name(QColor::HexRgb)},
        // This was the shipped value before brick hover became visible.
        {QStringLiteral("galleryItemHoverColor"),
         QStringLiteral("#00000000")},
        {QStringLiteral("fontRenderType"), QStringLiteral("QtRendering")},
        {QStringLiteral("mouseWheelMode"), QStringLiteral("console")},
        {QStringLiteral("neutralFileTextColors"), false},
    };
    fixture.themePersistence.setTheme(savedTheme);

    QVERIFY(fixture.window->setProperty("windowBackgroundColor",
                                        QColor(QStringLiteral("#abcdef"))));
    QVERIFY(fixture.window->setProperty("titleBarBg",
                                        QColor(QStringLiteral("#102030"))));
    QVERIFY(fixture.window->setProperty("fBarBg",
                                        QColor(QStringLiteral("#203040"))));
    fixture.textRenderingPolicy.setRenderType(
        int(QQuickWindow::NativeTextRendering));
    QVERIFY(fixture.window->setProperty("mouseWheelMode",
                                        QStringLiteral("gui")));
    QVERIFY(fixture.window->setProperty("galleryNeutralFileTextColors", true));

    // Reset All is an editor operation. It must not erase the saved snapshot,
    // otherwise Restore Saved could not undo the previewed defaults.
    QVERIFY(QMetaObject::invokeMethod(resetAllButton, "clicked",
                                      Qt::DirectConnection));
    QCOMPARE(fixture.themePersistence.resetCalls(), 0);
    QCOMPARE(fixture.themePersistence.theme(), savedTheme);
    QCoreApplication::processEvents();
    verifyFooterLayout();
    QVERIFY(fixture.window->setProperty("galleryItemHoverColor",
                                        QColor(QStringLiteral("#abcdef"))));

    QVERIFY(QMetaObject::invokeMethod(restoreSavedButton, "clicked",
                                      Qt::DirectConnection));
    QCOMPARE(fixture.window->property("windowBackgroundColor")
                 .value<QColor>(), savedWindowBackground);
    QCOMPARE(fixture.window->property("titleBarBg").value<QColor>(),
             savedLegacyChrome);
    QCOMPARE(fixture.window->property("fBarBg").value<QColor>(),
             savedLegacyChrome);
    QCOMPARE(fixture.window->property("galleryItemHoverColor")
                 .value<QColor>(),
             QColor(QStringLiteral("#1a75afe5")));
    QCOMPARE(fixture.textRenderingPolicy.renderTypeName(),
             QStringLiteral("NativeRendering"));
    QCOMPARE(fixture.window->property("mouseWheelMode").toString(),
             QStringLiteral("gui"));
    QCOMPARE(fixture.window->property("galleryNeutralFileTextColors").toBool(),
             true);
    QCOMPARE(dialog->property("statusToast").toString(),
             QStringLiteral("Restored saved theme"));
    QCoreApplication::processEvents();
    verifyFooterLayout();
    dialog->hide();
}

void F4QuickViewSurfaceTests::themeSelectionBordersAreLiveAndPersisted()
{
    QuickViewFixture fixture(shellScene(), true);
    QVERIFY(fixture.window);
    auto *dialog = fixture.guiSettingsWindow();
    QVERIFY(dialog);
    auto *checkBox = dialog->findChild<QQuickItem *>(
        QStringLiteral("themeSelectionBorderCheckBox"));
    QVERIFY(checkBox);
    const auto liveBorderSetting = [&] {
        return qmlObjectProperties(fixture.window->property("galleryThemePalette"))
            .value(QStringLiteral("showSelectionBorders")).toBool();
    };
    QVERIFY(fixture.window->property("galleryShowSelectionBorders").toBool());
    QVERIFY(checkBox->property("checked").toBool());
    QVERIFY(liveBorderSetting());
    dialog->show();
    QTRY_VERIFY(dialog->isVisible());
    const int initialActions = fixture.shell.actions.size();
    QTest::mouseClick(dialog, Qt::LeftButton, Qt::NoModifier,
        checkBox->mapToScene(QPointF(checkBox->width() / 2, checkBox->height() / 2)).toPoint());
    QVERIFY(!fixture.window->property("galleryShowSelectionBorders").toBool());
    QVERIFY(!checkBox->property("checked").toBool());
    QVERIFY(!liveBorderSetting());
    QCOMPARE(fixture.shell.actions.size(), initialActions);

    auto *guiPage = dialog->findChild<QQuickItem *>("guiSettingsPage");
    QVERIFY(guiPage);
    QVERIFY(QMetaObject::invokeMethod(guiPage, "applyDraft"));
    QVERIFY(fixture.themePersistence.theme().contains(QStringLiteral("showSelectionBorders")));
    QCOMPARE(fixture.themePersistence.theme().value(QStringLiteral("showSelectionBorders")).toBool(), false);
    QVERIFY(fixture.window->setProperty("galleryShowSelectionBorders", true));
    QVERIFY(checkBox->property("checked").toBool());
    QVERIFY(liveBorderSetting());
    QVERIFY(QMetaObject::invokeMethod(guiPage, "resetDraft"));
    QVERIFY(!checkBox->property("checked").toBool());
    QVERIFY(!liveBorderSetting());

    // QSettings returns strings, and old themes have no selection-border key.
    for (const QString &saved : {QStringLiteral("true"), QStringLiteral("false")}) {
        fixture.themePersistence.setTheme({{QStringLiteral("showSelectionBorders"), saved}});
        QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
        QCOMPARE(liveBorderSetting(), saved == QStringLiteral("true"));
        QCOMPARE(checkBox->property("checked").toBool(), liveBorderSetting());
    }
    fixture.themePersistence.setTheme({{QStringLiteral("windowBackgroundColor"), QStringLiteral("#123456")}});
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
    QVERIFY(liveBorderSetting());
    QVERIFY(checkBox->property("checked").toBool());
    dialog->hide();
}

void F4QuickViewSurfaceTests::functionBarSameCountUpdatesPreserveDelegates()
{
    QVariantMap scene = shellScene();
    scene.insert(QStringLiteral("keyBar"), keyBarModel(12));
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    const auto itemNamed = [&fixture](const QString &name) {
        return visualItemWithObjectName(fixture.window->contentItem(), name);
    };
    QVector<QPointer<QQuickItem>> delegates;
    for (int index = 1; index <= 12; ++index) {
        auto *item = itemNamed(QStringLiteral("key-bar-action-%1").arg(index));
        QVERIFY(item);
        delegates.append(item);
    }

    QVector<qint64> timings;
    for (int iteration = 0; iteration < 100; ++iteration) {
        QElapsedTimer timer;
        timer.start();
        fixture.shell.chromeState()->applyState(
            {{QStringLiteral("keyBar"), keyBarModel(12, iteration % 2 == 0)}},
            iteration + 2);
        timings.append(timer.nsecsElapsed());
        QCoreApplication::processEvents();
    }
    std::sort(timings.begin(), timings.end());
    qInfo("KEYBAR_UPDATE n=100 synchronous_ms p50=%.6f p95=%.6f max=%.6f",
          timings[49] / 1e6, timings[94] / 1e6, timings[99] / 1e6);
    for (int index = 1; index <= delegates.size(); ++index) {
        QVERIFY2(delegates[index - 1],
                 "same-count keybar update destroyed an existing F-key delegate");
        QCOMPARE(itemNamed(QStringLiteral("key-bar-action-%1").arg(index)),
                 delegates[index - 1].data());
        QCOMPARE(itemNamed(QStringLiteral("key-bar-label-%1").arg(index))
                     ->property("text").toString(),
                 QStringLiteral("Open %1").arg(index));
    }

    // The actual item count remains authoritative, including empty or
    // nonstandard keybars. There is no fixed-size replacement model.
    for (int count : {5, 14, 0, 7}) {
        fixture.shell.chromeState()->applyState(
            {{QStringLiteral("keyBar"), keyBarModel(count, true)}}, 200 + count);
        QCoreApplication::processEvents();
        for (int index = 1; index <= count; ++index) {
            auto *item = itemNamed(QStringLiteral("key-bar-action-%1").arg(index));
            QVERIFY(item);
            QCOMPARE(item->property("functionIndex").toInt(), index - 1);
            QCOMPARE(itemNamed(QStringLiteral("key-bar-label-%1").arg(index))
                         ->property("text").toString(),
                     QStringLiteral("Edit %1").arg(index));
        }
        QVERIFY(!itemNamed(QStringLiteral("key-bar-action-%1").arg(count + 1)));
    }
}

void F4QuickViewSurfaceTests::packedPopupShortcutRowAt175Percent()
{
    QVariantMap bar{{"visible", true}, {"popup", true}, {"items", QVariantList{
        QVariantMap{{"index", 0}, {"key", "Esc"}, {"label", "Close"}, {"icon", "x"}, {"vk", 27}, {"shortcutHint", "Ctrl+W, F3"}},
        QVariantMap{{"index", 1}, {"key", "F3"}, {"label", "Find"}, {"icon", "search"}, {"vk", 0x72}},
        QVariantMap{{"index", 2}, {"key", "CtrlF3"}, {"shortcut", "Ctrl+F3"}, {"label", "Find previous"},
                    {"icon", "arrow-left"}, {"vk", 0x72}, {"mods", 8}}
    }}};
    auto scene = shellScene();
    scene["keyBar"] = bar;
    scene["menus"] = QVariantList{QVariantMap{
        {"id", "popup-shortcut-test"}, {"kind", "menu"}, {"role", "vmenu"},
        {"title", "History"}, {"w", 32}, {"h", 4},
        {"bottomHint", "Esc F3"}, {"items", QVariantList{QVariantMap{{"text", "Documents"}}}}
    }};
    F4IconSet icons(QStringLiteral("popup-icons"));
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    fixture.engine.addImageProvider(icons.providerId(), new F4IconProvider());
    QVERIFY(fixture.window->setProperty("iconProvider", QVariant::fromValue(&icons)));
    auto *root = fixture.window->contentItem();
    const qreal dpr = fixture.window->devicePixelRatio();
    if (qAbs(dpr - 1.75) > .001)
        QSKIP("175% DPR invocation required");
    auto find = [root](const QString &name) { return visualItemWithObjectName(root, name); };
    fixture.window->resize(1441, 640);
    QTRY_VERIFY(find("popup-key-label-0"));
    QTRY_VERIFY(find("semanticMenuPopup-popup-shortcut-test"));
    QVERIFY(!find("semanticMenuBottomHint-popup-shortcut-test")->isVisible());
    auto *hint = find("popup-key-action-0");
    auto *slot = find("popup-key-action-1");
    auto *modified = find("popup-key-action-2");
    QVERIFY(hint && slot && modified);
    QVERIFY(!find("popup-key-action-3"));
    QVERIFY(!find("key-bar-action-2"));
    auto *viewport = find("popup-key-row");
    QVERIFY(viewport);
    QTRY_VERIFY(viewport->width() >= 1400);
    const qreal barWidthPx = viewport->width() * dpr;
    QVERIFY(hint->property("naturalWidth").toReal() * dpr < barWidthPx / 12);
    int index = 0;
    for (auto *button : {hint, slot, modified}) {
        const int slotPx = qRound((index + 1) * barWidthPx / 12) - qRound(index * barWidthPx / 12);
        const int contentPx = qRound(button->property("naturalWidth").toReal() * dpr);
        QCOMPARE(qRound(button->width() * dpr), qMax(slotPx, contentPx));
        ++index;
    }
    QTRY_COMPARE(slot->x(), hint->x() + hint->width());
    QCOMPARE(modified->x(), slot->x() + slot->width());
    QCOMPARE(hint->mapToScene({}).y(), slot->mapToScene({}).y());
    QCOMPARE(hint->mapToScene({}).y(), modified->mapToScene({}).y());
    QCOMPARE(find("popup-key-shortcut-2")->property("text").toString(), QString("Ctrl+F3"));
    for (int i = 0; i < 3; ++i)
        QTRY_COMPARE(find(QStringLiteral("popup-key-icon-%1").arg(i))->property("status").toInt(), 1);
    const auto path = qEnvironmentVariable("F4_POPUP_KEYBAR_CAPTURE");
    QImage capture;
    QTRY_VERIFY(!(capture = fixture.window->grabWindow()).isNull());
    if (!path.isEmpty())
        QVERIFY(capture.save(path));
    for (const QString &name : {"popup-key-label-0", "popup-key-shortcut-0", "popup-key-icon-0",
                                "popup-key-label-1", "popup-key-shortcut-1", "popup-key-icon-1",
                                "popup-key-label-2", "popup-key-shortcut-2", "popup-key-icon-2"}) {
        const auto *leaf = find(name);
        QVERIFY2(leaf && leaf->isVisible(), qPrintable(name));
        const auto origin = leaf->mapToItem(root, QPointF{});
        for (auto v : {origin.x()*dpr, origin.y()*dpr})
            QVERIFY2(qAbs(v - qRound(v)) < .001, qPrintable(name + " " + QString::number(v)));
        QVERIFY(QLineF(leaf->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0)).length() < .001);
        QVERIFY(QLineF(leaf->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1)).length() < .001);
        const auto rect = QRectF(origin*dpr, QSizeF(leaf->width()*dpr, leaf->height()*dpr)).toAlignedRect();
        QVERIFY2(capture.rect().contains(rect), qPrintable(name));
        const auto pixels = capture.copy(rect);
        if (name.contains("icon")) {
            const QColor tint = fixture.window->property("chromeText").value<QColor>();
            int closest = 765;
            for (int y = 0; y < pixels.height(); ++y) {
                for (int x = 0; x < pixels.width(); ++x) {
                    const QColor pixel = pixels.pixelColor(x, y);
                    closest = std::min(closest, qAbs(pixel.red()-tint.red()) +
                        qAbs(pixel.green()-tint.green()) + qAbs(pixel.blue()-tint.blue()));
                }
            }
            QVERIFY2(closest < 60, qPrintable(name + " tint difference " +
                     QString::number(closest) + " from " + leaf->property("source").toUrl().toString()));
        }
        const QRgb corner = pixels.pixel(0, 0);
        bool hasInk = false;
        for (int y = 0; y < pixels.height() && !hasInk; ++y)
            for (int x = 0; x < pixels.width() && !hasInk; ++x)
                hasInk = pixels.pixel(x, y) != corner;
        QVERIFY2(hasInk, qPrintable(name));
    }
    for (const auto &button : {std::pair{hint, 27}, std::pair{slot, 0x72}, std::pair{modified, 0x72}}) {
        fixture.shell.clearKeyEvents();
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                          button.first->mapToScene(button.first->boundingRect().center()).toPoint());
        QTRY_COMPARE(fixture.shell.keyEvents.size(), 2);
        QCOMPARE(fixture.shell.keyEvents[0].value("vk").toInt(), button.second);
        QCOMPARE(fixture.shell.keyEvents[0].value("mods").toInt(), button.first == modified ? 8 : 0);
        QCOMPARE(fixture.shell.keyEvents[0].value("down").toBool(), true);
        QCOMPARE(fixture.shell.keyEvents[1].value("down").toBool(), false);
    }
    QTest::mouseMove(fixture.window, hint->mapToScene(hint->boundingRect().center()).toPoint());
    QTRY_VERIFY(find("popup-shortcut-tip-text-0") && find("popup-shortcut-tip-text-0")->isVisible());
    auto *tip = find("popup-shortcut-tip-text-0");
    QCOMPARE(tip->property("text").toString(), QStringLiteral("Ctrl+W, F3"));
    // The delay timer changes visibility before Qt polishes the popup layout.
    // Compare the scene geometry with the frame that actually shows the tip.
    const QImage tipFrame = fixture.window->grabWindow();
    QVERIFY(!tipFrame.isNull());
    const QPointF tipOrigin = tip->mapToItem(root, QPointF{});
    for (auto value : {tipOrigin.x() * dpr, tipOrigin.y() * dpr})
        QVERIFY2(qAbs(value - qRound(value)) < .001, qPrintable(tip->objectName() + " " + QString::number(value)));
    QCOMPARE(tip->mapToItem(root, QPointF(1, 0)) - tipOrigin, QPointF(1, 0));
    QCOMPARE(tip->mapToItem(root, QPointF(0, 1)) - tipOrigin, QPointF(0, 1));
    const QRect tipRect = QRectF(tipOrigin * dpr, tip->size() * dpr).toAlignedRect();
    QVERIFY(imageContainsColor(tipFrame.copy(tipRect),
                               fixture.window->property("textColor").value<QColor>()));
    auto toggleItems = bar.value("items").toList();
    auto disabledItem = toggleItems[1].toMap();
    disabledItem["disabled"] = true;
    toggleItems[1] = disabledItem;
    auto disabledBar = bar;
    disabledBar["items"] = toggleItems;
    const QRectF previousSlot = slot->mapRectToScene(slot->boundingRect());
    fixture.shell.chromeState()->applyState({{"keyBar", disabledBar}}, 207);
    QTRY_VERIFY(!slot->isEnabled());
    QCOMPARE(slot, find("popup-key-action-1"));
    QCOMPARE(slot->mapRectToScene(slot->boundingRect()), previousSlot);
    fixture.shell.clearKeyEvents();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, previousSlot.center().toPoint());
    QVERIFY(fixture.shell.keyEvents.isEmpty());
    // A narrow native window at 175% has a fractional right edge. Wheel to
    // the final action and check the actual resting transform before clicking.
    auto crowded = bar.value("items").toList();
    for (int i = 0; i < 9; ++i) {
        crowded.append(QVariantMap{{"index", i + 3}, {"key", QString("F%1").arg(i + 4)},
            {"text", QString("Action %1").arg(i + 4)}, {"icon", "check"}, {"vk", 0x73 + i}});
    }
    bar["items"] = crowded;
    fixture.shell.chromeState()->applyState({{"keyBar", bar}}, 208);
    fixture.window->resize(365, 640);
    auto *strip = find("popup-key-row");
    auto *scrollbar = find("popup-key-scrollbar");
    QVERIFY(strip && scrollbar);
    QTRY_VERIFY(scrollbar->isVisible());
    const auto wheelPosition = strip->mapToScene(strip->boundingRect().center()).toPoint();
    sendPixelWheel(fixture.window, wheelPosition, -2500);
    QTRY_VERIFY(strip->property("contentX").toReal() > 100);
    auto *last = find("popup-key-action-11");
    QVERIFY(last && last->isVisible());
    const auto lastBounds = last->mapRectToItem(root, last->boundingRect());
    QVERIFY(lastBounds.left() >= 0 && lastBounds.right() <= fixture.window->width() + 1 / dpr);
    // Capture the resting colors after the wheel event and the asynchronous icon load.
    QTest::mouseMove(fixture.window, QPoint(10, 10));
    auto *lastIcon = find("popup-key-icon-11");
    QVERIFY(lastIcon);
    QTRY_COMPARE(lastIcon->property("status").toInt(), 1);
    QImage scrolled = fixture.window->grabWindow();
    QVERIFY(!scrolled.isNull());
    for (const QString &prefix : {"popup-key-label-", "popup-key-shortcut-", "popup-key-icon-"}) {
        auto *leaf = find(prefix + QStringLiteral("11"));
        QVERIFY(leaf && leaf->isVisible());
        const auto origin = leaf->mapToItem(root, QPointF{});
        const auto physical = origin * dpr;
        for (auto v : {physical.x(), physical.y()})
            QVERIFY2(qAbs(v - qRound(v)) < .001, qPrintable(leaf->objectName() + " " + QString::number(v)));
        QCOMPARE(leaf->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1));
        const QRect rect(qRound(physical.x()), qRound(physical.y()),
                         qRound(leaf->width() * dpr), qRound(leaf->height() * dpr));
        QVERIFY(scrolled.rect().contains(rect));
        const auto expected = fixture.window->property(prefix.contains("shortcut") ? "mutedText" : "chromeText").value<QColor>();
        QVERIFY2(imageContainsColor(scrolled.copy(rect), expected), qPrintable(leaf->objectName()));
    }
    fixture.shell.clearKeyEvents();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      last->mapToScene(last->boundingRect().center()).toPoint());
    QTRY_COMPARE(fixture.shell.keyEvents.size(), 2);
    QCOMPARE(fixture.shell.keyEvents[0].value("vk").toInt(), 0x7B);

}

void F4QuickViewSurfaceTests::popupMenuMnemonicsStayOnMenuRows()
{
    auto scene = shellScene();
    scene["menus"] = QVariantList{QVariantMap{
        {"id", "bookmarks"}, {"kind", "menu"}, {"role", "vmenu"}, {"title", "Bookmarks"},
        {"w", 36}, {"h", 5}, {"items", QVariantList{
            QVariantMap{{"index", 0}, {"text", "Documents"}, {"hotkey", "D"}},
            QVariantMap{{"index", 1}, {"text", "Pictures"}, {"hotkey", "P"}}}}}};
    scene["keyBar"] = QVariantMap{{"popup", true}, {"visible", true}, {"items", QVariantList{
        QVariantMap{{"index", 0}, {"key", "AltM"}, {"shortcut", "Alt+M"}, {"label", "Mark"},
                    {"icon", "check"}, {"vk", int('M')}, {"mods", 2}}}}};
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    const auto find = [&](const QString &name) {
        return visualItemWithObjectName(fixture.window->contentItem(), name);
    };
    for (int i = 0; i < 2; ++i) {
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = find(QStringLiteral("semanticMenuItemText-bookmarks-%1").arg(i))) && row->isVisible());
        const QString letter = i == 0 ? QStringLiteral("D") : QStringLiteral("P");
        QVERIFY(row->property("text").toString().contains(">" + letter + "</font>"));
    }
    auto *button = find("popup-key-action-0");
    QVERIFY(button && button->isVisible());
    QVERIFY(!find("popup-key-action-1"));
    QCOMPARE(button->property("label").toString(), QStringLiteral("Mark"));
    QCOMPARE(button->property("shortcut").toString(), QStringLiteral("Alt+M"));
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      button->mapToScene(button->boundingRect().center()).toPoint());
    QTRY_COMPARE(fixture.shell.keyEvents.size(), 2);
    QCOMPARE(fixture.shell.keyEvents.first().value("vk").toInt(), int('M'));
    QCOMPARE(fixture.shell.keyEvents.first().value("mods").toInt(), 2);
}

void F4QuickViewSurfaceTests::localPopupShortcutRowDispatchesToNestedMenu()
{
    auto scene = shellScene({}, 0);
    scene["keyBar"] = keyBarModel(12);
    QuickViewFixture fixture(scene, true);
    auto *window = fixture.window;
    QVERIFY(window);
    auto *root = window->contentItem();
    const auto find = [root](const QString &name) { return visualItemWithObjectName(root, name); };
    const auto panelBarHeight = find("keyBar")->height();
    auto *menu = window->findChild<QObject *>("panelRendererMenu-0");
    auto *child = window->findChild<QObject *>("panelGroupBySubmenu-0");
    QVERIFY(menu && child);
    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QTRY_VERIFY(menu->property("opened").toBool());
    QTRY_VERIFY(find("popup-key-action-0"));
    QCOMPARE(find("keyBar")->height(), panelBarHeight);
    QVERIFY(!find("key-bar-action-3")->isVisible());
    QVERIFY(QMetaObject::invokeMethod(menu, "openGroupByPopup"));
    QTRY_VERIFY(child->property("opened").toBool());
    QTRY_VERIFY(find("popup-key-action-1") && find("popup-key-action-0")
                && find("popup-key-action-1")->x() >= find("popup-key-action-0")->width());
    const auto dpr = window->devicePixelRatio();
    for (int index = 0; find(QStringLiteral("popup-key-action-%1").arg(index)); ++index) {
        for (const QString &prefix : {"popup-key-label-", "popup-key-shortcut-", "popup-key-icon-"}) {
            auto *leaf = find(prefix + QString::number(index));
            QVERIFY(leaf && leaf->isVisible());
            const QPointF origin = leaf->mapToItem(root, QPointF{});
            for (auto value : {origin.x()*dpr, origin.y()*dpr})
                QVERIFY2(qAbs(value-qRound(value)) < .001, qPrintable(leaf->objectName()));
            QCOMPARE(leaf->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0));
            QCOMPARE(leaf->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1));
        }
    }
    auto clickHint = [&](const QString &key) {
        for (int i = 0; ; ++i) {
            auto *label = find(QStringLiteral("popup-key-shortcut-%1").arg(i));
            if (!label)
                return false;
            if (label->property("text").toString() == key) {
                auto *button = label->parentItem();
                QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                    button->mapToScene(button->boundingRect().center()).toPoint());
                return true;
            }
        }
    };
    const int before = child->property("currentIndex").toInt();
    fixture.shell.clearKeyEvents();
    QVERIFY(!clickHint(QStringLiteral("↓")));
    QTest::keyClick(window, Qt::Key_Down);
    QTRY_VERIFY(child->property("currentIndex").toInt() != before);
    QVERIFY(clickHint(QStringLiteral("Esc")));
    QTRY_VERIFY(!child->property("opened").toBool());
    QVERIFY(menu->property("opened").toBool());
    QVERIFY(clickHint(QStringLiteral("Esc")));
    QTRY_VERIFY(!menu->property("opened").toBool());
    QTRY_VERIFY(find("key-bar-action-3")->isVisible());
    QVERIFY(fixture.shell.keyEvents.isEmpty());
}

static void publishFilterPanel(QuickViewFixture &fixture)
{
    auto state = panel(0, true);
    state.remove("entries");
    QVariantList fields{
        QVariantMap{{"id", "exif.iso"}, {"title", "ISO"}, {"kind", "integer"},
                    {"operations", QVariantList{"eq", "ge", "has", "missing"}}},
        QVariantMap{{"id", "exif.camera_model"}, {"title", "Camera model"}, {"kind", "text"},
                    {"operations", QVariantList{"eq", "contains", "has", "missing"}}}};
    for (int i = 0; i < 16; ++i)
        fields.append(QVariantMap{{"id", QString("custom.%1").arg(i)}, {"title", QString("Field %1").arg(i)},
                                  {"kind", "text"}, {"operations", QVariantList{"has", "missing"}}});
    state["fileFieldDescriptors"] = fields;
    state["fileFieldFilters"] = QVariantList{
        QVariantMap{{"fieldId", "exif.iso"}, {"operation", "eq"}, {"value", "250"}}};
    fixture.shell.deliverCompactPresentation({{"type", "scene_patch"}, {"side", 0}, {"panel", state}});
}

void F4QuickViewSurfaceTests::focusedFilterFieldsKeepTheirEditingKeysOffThePopupBar()
{
    auto scene = shellScene({}, 0);
    scene["keyBar"] = keyBarModel(12);
    QuickViewFixture fixture(scene, true);
    auto *window = fixture.window;
    QVERIFY(window);
    auto *popup = window->findChild<QObject *>("fileFieldFilterPopup-0");
    QVERIFY(popup);
    publishFilterPanel(fixture);
    QVERIFY(QMetaObject::invokeMethod(popup, "openFileFieldFilter"));
    QTRY_VERIFY(popup->property("opened").toBool());
    const auto find = [window](const QString &name) {
        return visualItemWithObjectName(window->contentItem(), name);
    };
    auto *input = find("fileFieldFilterValue-0-0TextInput");
    QVERIFY(input);
    input->forceActiveFocus();
    QTRY_COMPARE(window->activeFocusItem(), input);
    QTest::keySequence(window, QKeySequence::SelectAll);
    QTRY_COMPARE(input->property("selectedText").toString(), QString("250"));
    auto *close = find("popup-key-action-0");
    QVERIFY(close && close->isVisible());
    QCOMPARE(close->property("shortcut").toString(), QString("Esc"));
    QVERIFY(!find("popup-key-action-1"));

    QTest::keyClick(window, '7');
    // A background metadata refresh must keep the original input and draft.
    publishFilterPanel(fixture);
    QCOMPARE(window->activeFocusItem(), input);
    QTest::keyClick(window, '5');
    QTest::keyClick(window, '0');
    QCOMPARE(window->activeFocusItem(), input);
    QCOMPARE(input->property("text").toString(), QString("750"));
    QVERIFY(!find("popup-key-action-1"));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      close->mapToScene(close->boundingRect().center()).toPoint());
    QTRY_VERIFY(!popup->property("opened").toBool());
}

void F4QuickViewSurfaceTests::detailsColumnsDialogEditsAndCancelsDraft()
{
    F4IconSet icons(QStringLiteral("columns-icons"));
    QuickViewFixture fixture(shellScene({}, 0), true);
    auto *window = fixture.window;
    QVERIFY(window);
    fixture.engine.addImageProvider(icons.providerId(), new F4IconProvider());
    window->setProperty("iconProvider", QVariant::fromValue(&icons));
    window->resize(1024, 720);
    publishFilterPanel(fixture);
    auto state = fixture.item("filePanel-0")->property("panel").toMap();
    state["galleryColumns"] = QVariantList{
        QVariantMap{{"id", "size"}, {"width", 102}},
        QVariantMap{{"id", "name"}, {"width", 321}},
    };
    fixture.shell.deliverCompactPresentation({{"type", "scene_patch"}, {"side", 0}, {"panel", state}});
    const auto find = [window](const QString &name) {
        return visualItemWithObjectName(window->contentItem(), name);
    };
    auto *popup = window->findChild<QObject *>("fileFieldColumnsPopup-0");
    QVERIFY(popup);
    const auto open = [&] {
        QVERIFY(QMetaObject::invokeMethod(popup, "openFileFieldColumns"));
        QTRY_VERIFY(popup->property("opened").toBool());
        QTest::qWait(60);
    };
    const auto click = [&](const QString &name) {
        auto *item = find(name);
        QVERIFY2(item && item->isVisible() && item->isEnabled(), qPrintable(name));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          item->mapToScene(item->boundingRect().center()).toPoint());
    };
    const auto drags = [&](bool enabled) {
        for (const auto &name : {"testGalleryPanel-0", "testGalleryPanel-1"}) {
            auto *item = find(name);
            if (!item || item->property("dropInputEnabled").toBool() != enabled)
                return false;
        }
        return true;
    };
    fixture.shell.clearActions();
    open();
    QVERIFY(drags(false));
    auto *handle = find("dialogMoveHandle");
    QVERIFY(handle);
    auto start = handle->mapToScene(handle->boundingRect().center()).toPoint();
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(window, start + QPoint(40, 35));
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, start + QPoint(40, 35));
    QTRY_VERIFY(qAbs(handle->mapToScene(handle->boundingRect().center()).x() - start.x() - 40) < 2);
    click("fileFieldColumnsRemove-name-0");
    QVERIFY(!find("fileFieldColumnsRemove-size-0")->isEnabled());
    click("dialogCloseButton");
    QTRY_VERIFY(!popup->property("opened").toBool());
    QTRY_VERIFY(drags(true));
    QVERIFY(fixture.shell.actions.isEmpty());

    open();
    click("fileFieldColumnsApply-0");
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    const auto original = fixture.shell.actions.takeLast().value("columns").toList();
    QCOMPARE(original.size(), 2);
    QCOMPARE(original.first().toMap().value("width").toInt(), 102);
    QCOMPARE(original.last().toMap().value("width").toInt(), 321);
    QVERIFY(popup->property("opened").toBool());
    QVERIFY(drags(false));

    click("fileFieldColumnsToggle-modified-0");
    click("fileFieldColumnsToggle-attributes-0");
    click("fileFieldColumnsToggle-name-0");
    click("fileFieldColumnsRemove-size-0");
    click("fileFieldColumnsSearch-0");
    for (auto key : {Qt::Key_I, Qt::Key_S, Qt::Key_O})
        QTest::keyClick(window, key);
    QTRY_VERIFY(find("fileFieldColumnsToggle-exif.iso-0"));
    QTRY_VERIFY(!find("fileFieldColumnsToggle-modified-0"));
    click("fileFieldColumnsToggle-exif.iso-0");
    click("fileFieldColumnsUp-0");
    auto *iso = find("fileFieldColumnsRow-exif.iso-0");
    QVERIFY(iso);
    iso->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Up);
    QTRY_COMPARE(find("fileFieldColumnsRow-exif.iso-0")->y(), 0.0);
    QTest::keyClick(window, Qt::Key_Down);
    QTRY_VERIFY(find("fileFieldColumnsRow-exif.iso-0")->y() > 0);
    auto *source = find("fileFieldColumnsRow-attributes-0");
    auto *target = find("fileFieldColumnsRow-modified-0");
    QVERIFY(source && target);
    start = source->mapToScene(source->boundingRect().center()).toPoint();
    const auto finish = target->mapToScene(target->boundingRect().center()).toPoint();
    QVERIFY(start.y() > finish.y());
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(window, finish, 20);
    QVERIFY(drags(false));
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, finish);
    auto *width = find("fileFieldColumnsWidth-0");
    QVERIFY(width);
    const auto previousWidth = width->property("text").toString();
    click("fileFieldColumnsWider-0");
    QVERIFY(width->property("text").toString() != previousWidth);
    click("fileFieldColumnsAuto-0");
    click("fileFieldColumnsApply-0");
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    const auto action = fixture.shell.actions.takeLast();
    QCOMPARE(action.value("action").toString(), "panel.fileFields.columns");
    QCOMPARE(action.value("panelId").toString(), "panel-0");
    QCOMPARE(action.value("path").toString(), "/tmp/side-0");
    QVERIFY(action.value("fullLayout").toBool());
    const auto columns = action.value("columns").toList();
    QCOMPARE(columns.size(), 3);
    QCOMPARE(columns[0].toMap().value("fieldId").toString(), "attributes");
    QCOMPARE(columns[1].toMap().value("fieldId").toString(), "modified");
    QCOMPARE(columns[2].toMap().value("fieldId").toString(), "exif.iso");
    for (const auto &column : columns)
        QCOMPARE(column.toMap().value("width").toInt(), 0);

    // Applying publishes a new panel descriptor. The user's search, focus
    // and selection must survive it, and Cancel only drops subsequent edits.
    state["galleryColumns"] = QVariantList{
        QVariantMap{{"id", "attributes"}, {"autoWidth", true}},
        QVariantMap{{"id", "modified"}, {"autoWidth", true}},
        QVariantMap{{"id", "exif.iso"}, {"autoWidth", true}},
    };
    fixture.shell.deliverCompactPresentation({{"type", "scene_patch"}, {"side", 0}, {"panel", state}});
    QTest::qWait(50);
    QVERIFY(popup->property("opened").toBool());
    QVERIFY(drags(false));
    QCOMPARE(find("fileFieldColumnsSearch-0")->property("text").toString(), "iso");
    QCOMPARE(popup->property("selected").toInt(), 0);
    click("fileFieldColumnsReset-0");
    click("fileFieldColumnsCancel-0");
    QTRY_VERIFY(!popup->property("visible").toBool());
    QVERIFY(fixture.shell.actions.isEmpty());

    open();
    QVERIFY(find("fileFieldColumnsRow-attributes-0"));
    QVERIFY(!find("fileFieldColumnsRow-name-0"));
    click("fileFieldColumnsToggle-name-0");
    click("fileFieldColumnsOk-0");
    QTRY_VERIFY(!popup->property("visible").toBool());
    QTRY_VERIFY(drags(true));
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    const auto accepted = fixture.shell.actions.takeLast();
    QCOMPARE(accepted.value("action").toString(), "panel.fileFields.columns");
    const auto acceptedColumns = accepted.value("columns").toList();
    QCOMPARE(acceptedColumns.size(), 4);
    QCOMPARE(acceptedColumns.last().toMap().value("fieldId").toString(), "name");

    window->resize(470, 420);
    open();
    click("fileFieldColumnsSwitch-0");
    click("fileFieldColumnsReset-0");
    click("fileFieldColumnsCancel-0");
    QTRY_VERIFY(!popup->property("visible").toBool());
    QVERIFY(fixture.shell.actions.isEmpty());
    open();
    state["path"] = "/another/path";
    fixture.shell.deliverCompactPresentation({{"type", "scene_patch"}, {"side", 0}, {"panel", state}});
    QTRY_VERIFY(!popup->property("visible").toBool());
    QVERIFY(fixture.shell.actions.isEmpty());
}

void F4QuickViewSurfaceTests::fileFieldFilterDialogEditsAndCancelsDraft()
{
    F4IconSet icons(QStringLiteral("filter-icons"));
    QuickViewFixture fixture(shellScene({}, 0), true);
    auto *window = fixture.window;
    QVERIFY(window);
    fixture.engine.addImageProvider(icons.providerId(), new F4IconProvider());
    window->setProperty("iconProvider", QVariant::fromValue(&icons));
    publishFilterPanel(fixture);
    const auto find = [window](const QString &name) {
        return visualItemWithObjectName(window->contentItem(), name);
    };
    const auto click = [&](const QString &name) {
        auto *item = find(name);
        QVERIFY2(item && item->isVisible(), qPrintable(name));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          item->mapToScene(item->boundingRect().center()).toPoint());
    };
    auto *popup = window->findChild<QObject *>("fileFieldFilterPopup-0");
    auto *menu = window->findChild<QObject *>("panelSortMenu-0");
    QVERIFY(popup && menu);
    auto *left = find("testGalleryPanel-0");
    auto *right = find("testGalleryPanel-1");
    QVERIFY(left && right);
    const auto panelsAcceptDrags = [=](bool enabled) {
        return left->property("dropInputEnabled").toBool() == enabled
            && right->property("dropInputEnabled").toBool() == enabled;
    };
    QTRY_VERIFY(panelsAcceptDrags(true));
    window->resize(1024, 720);
    moveNativePointer(window, QPoint(1, 1));
    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QTRY_VERIFY(menu->property("opened").toBool());
    auto *scroll = find("panelSortMenu-0Viewport");
    QVERIFY(scroll);
    QTest::qWait(100);
    QTRY_VERIFY(scroll->property("contentHeight").toReal() > scroll->height());
    scroll->setProperty("contentY", scroll->property("contentHeight").toReal() - scroll->height());
    QTest::qWait(50);
    click("panelSortChoice-file-field-filter-0");
    QTRY_VERIFY(popup->property("opened").toBool());
    QTRY_VERIFY(!menu->property("visible").toBool());
    QTest::qWait(50);
    auto *handle = find("dialogMoveHandle");
    QVERIFY(handle && handle->isVisible());
    // The native drag filter sees the press before the dialog's MouseArea.
    QVERIFY(panelsAcceptDrags(false));
    const auto start = handle->mapToScene(handle->boundingRect().center()).toPoint();
    fixture.shell.clearActions();
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(window, start + QPoint(33, 39));
    QVERIFY(panelsAcceptDrags(false));
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, start + QPoint(33, 39));
    QTRY_VERIFY(qAbs(handle->mapToScene(handle->boundingRect().center()).x() - start.x() - 33) < 2);
    QTest::qWait(60);
    click("fileFieldFilterClear-0");
    click("dialogCloseButton");
    QTRY_VERIFY(!popup->property("opened").toBool());
    QTRY_VERIFY(panelsAcceptDrags(true));
    QVERIFY(fixture.shell.actions.isEmpty());

    const auto open = [&] {
        QVERIFY(QMetaObject::invokeMethod(popup, "openFileFieldFilter"));
        QTRY_VERIFY(popup->property("opened").toBool());
        QTest::qWait(50);
    };
    open();
    auto *input = find("fileFieldFilterValue-0-0TextInput");
    QVERIFY(input);
    QCOMPARE(input->property("text").toString(), "250");
    for (auto *surface : {find("fileFieldFilterViewport-0"), input}) {
        QVERIFY(surface);
        const auto press = surface->mapToScene(surface->boundingRect().center()).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, press);
        QTest::mouseMove(window, QPoint(30, 180));
        QVERIFY(panelsAcceptDrags(false));
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, QPoint(30, 180));
    }
    click("fileFieldFilterValue-0-0");
    QTest::keySequence(window, QKeySequence::SelectAll);
    QTest::keyClick(window, Qt::Key_A);
    auto *apply = find("fileFieldFilterApply-0");
    QVERIFY(apply);
    QTRY_VERIFY(!apply->isEnabled());
    click("fileFieldFilterCancel-0");
    QTRY_VERIFY(!popup->property("opened").toBool());
    QVERIFY(fixture.shell.actions.isEmpty());
    open();
    click("fileFieldFilterAdd-0");
    QTRY_VERIFY(find("fileFieldFilterField-1-0"));
    QTest::qWait(60);
    const auto checkExpanded = [&](const QString &owner, int index) {
        auto *choice = find(owner);
        QVERIFY(choice);
        QTRY_VERIFY(find("semanticMenuPopup-" + owner));
        auto *surface = find("semanticMenuPopup-" + owner);
        QTRY_VERIFY(surface->parentItem()->property("dropdownOpenSettled").toBool());
        QVERIFY(panelsAcceptDrags(false));
        QVERIFY(surface->mapToScene(QPointF()).y() >= window->property("menuTop").toReal() - .001);
        auto *row = find("semanticMenuItem-" + owner + "-" + QString::number(index));
        QVERIFY(row);
        QCOMPARE(row->size(), choice->size());
        const auto distance = QLineF(row->mapToScene(QPointF()), choice->mapToScene(QPointF())).length();
        QVERIFY2(distance * window->devicePixelRatio() < .001,
                 qPrintable(owner + " anchor offset " + QString::number(distance * window->devicePixelRatio())));
    };
    click("fileFieldFilterField-1-0");
    checkExpanded("fileFieldFilterField-1-0", 0);
    click("semanticMenuItemText-fileFieldFilterField-1-0-1");
    QTRY_VERIFY(!find("semanticMenuPopup-fileFieldFilterField-1-0"));
    auto *field = find("fileFieldFilterField-1-0");
    QVERIFY(field);
    QCOMPARE(field->property("currentText").toString(), "Camera model");
    QTest::keyClick(window, Qt::Key_Space);
    checkExpanded("fileFieldFilterField-1-0", 1);
    QTest::keyClick(window, Qt::Key_Down);
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(!find("semanticMenuPopup-fileFieldFilterField-1-0"));
    QVERIFY(popup->property("opened").toBool());
    QVERIFY(panelsAcceptDrags(false));
    QCOMPARE(field->property("currentText").toString(), "Camera model");
    click("fileFieldFilterOperation-1-0");
    checkExpanded("fileFieldFilterOperation-1-0", 0);
    click("semanticMenuItemText-fileFieldFilterOperation-1-0-3");
    QVERIFY(find("fileFieldFilterValue-1-0"));
    QTRY_VERIFY(!find("fileFieldFilterValue-1-0")->isVisible());
    click("fileFieldFilterCombine-0");
    checkExpanded("fileFieldFilterCombine-0", 0);
    QTest::keyClick(window, Qt::Key_Down);
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_COMPARE(find("fileFieldFilterCombine-0")->property("currentIndex").toInt(), 1);
    click("fileFieldFilterApply-0");
    QTRY_VERIFY(!popup->property("opened").toBool());
    QTRY_VERIFY(panelsAcceptDrags(true));
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    const auto action = fixture.shell.actions.last();
    QCOMPARE(action.value("action").toString(), "panel.fileFields.filter");
    QVERIFY(action.value("any").toBool());
    const auto filters = action.value("filters").toList();
    QCOMPARE(filters.size(), 2);
    QCOMPARE(filters.first().toMap().value("value").toString(), "250");
    QCOMPARE(filters.last().toMap().value("fieldId").toString(), "exif.camera_model");
    QCOMPARE(filters.last().toMap().value("operation").toString(), "missing");
    QCOMPARE(filters.last().toMap().value("value").toString(), "");
    fixture.shell.clearActions();
    window->resize(475, 355);
    open();
    click("fileFieldFilterRemove-0-0");
    click("fileFieldFilterApply-0");
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QVERIFY(fixture.shell.actions.last().value("filters").toList().isEmpty());
    open();
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(!popup->property("opened").toBool());
    QCOMPARE(fixture.shell.actions.size(), 1);
    auto blank = panel(0, true);
    blank.remove("entries");
    blank["fileFieldDescriptors"] = QVariantList{QVariantMap{
        {"id", "exif.exposure_time"}, {"title", "Shutter speed"}, {"kind", "number"},
        {"operations", QVariantList{"eq", "lt", "has", "missing"}}}};
    blank["fileFieldFilters"] = QVariantList{};
    fixture.shell.deliverCompactPresentation({{"type", "scene_patch"}, {"side", 0}, {"panel", blank}});
    open();
    auto *shutter = find("fileFieldFilterValue-0-0TextInput");
    QVERIFY(shutter);
    QCOMPARE(shutter->property("text").toString(), "");
    QVERIFY(!find("fileFieldFilterApply-0")->isEnabled());
    click("fileFieldFilterValue-0-0");
    for (const char key : QByteArray("1/0"))
        QTest::keyClick(window, key);
    QVERIFY(!find("fileFieldFilterApply-0")->isEnabled());
    QTest::keyClick(window, Qt::Key_Backspace);
    for (const char key : QByteArray("125"))
        QTest::keyClick(window, key);
    QTRY_VERIFY(find("fileFieldFilterApply-0")->isEnabled());
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_COMPARE(fixture.shell.actions.size(), 2);
    const auto submitted = fixture.shell.actions.last().value("filters").toList();
    QCOMPARE(submitted.size(), 1);
    QCOMPARE(submitted.first().toMap().value("value").toString(), "1/125");
}

void F4QuickViewSurfaceTests::menusStayBelowWindowDragArea()
{
    auto scene = shellScene({}, 0);
    QVariantList categories;
    for (int i = 0; i < 16; ++i)
        categories.append(QVariantMap{{"index", i}, {"text", QString("Category %1").arg(i)}});
    scene["menuBar"] = QVariantMap{{"items", categories}};
    QuickViewFixture fixture(scene, true);
    auto *window = fixture.window;
    QVERIFY(window);
    publishFilterPanel(fixture);
    moveNativePointer(window, QPoint(1, 1));
    window->resize(975, 370);
    auto *dragArea = fixture.item("systemDragArea");
    QVERIFY(dragArea);
    const auto verifyPopup = [&](QObject *popup) {
        QVERIFY(popup);
        QTRY_VERIFY(popup->property("opened").toBool());
        QTest::qWait(70);
        auto *background = popup->property("background").value<QQuickItem *>();
        QVERIFY(background);
        const auto top = background->mapToScene(QPointF()).y();
        const auto titleBottom = dragArea->mapToScene(QPointF(0, dragArea->height())).y();
        QVERIFY2(top >= titleBottom, qPrintable(QString("%1 starts at %2, title bar ends at %3")
            .arg(popup->objectName()).arg(top).arg(titleBottom)));
        QVERIFY(top + background->height() <= window->height() + .01);
        QVERIFY(qAbs(top * window->devicePixelRatio() - qRound(top * window->devicePixelRatio())) < .001);
    };
    auto *view = window->findChild<QObject *>("panelRendererMenu-0");
    QVERIFY(view);
    QVERIFY(QMetaObject::invokeMethod(view, "open"));
    verifyPopup(view);
    QVERIFY(QMetaObject::invokeMethod(view, "openGroupByPopup"));
    verifyPopup(window->findChild<QObject *>("panelGroupBySubmenu-0"));
    QVERIFY(QMetaObject::invokeMethod(view, "close"));
    for (const auto *name : {"panelSortMenu-0", "fileFieldColumnsPopup-0", "applicationMenuPopup"}) {
        auto *popup = window->findChild<QObject *>(name);
        QVERIFY(popup);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        verifyPopup(popup);
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
    }
    scene["workspaceTabs"] = QVariantMap{{"visible", false}, {"hidden", true}};
    fixture.shell.setScene(scene);
    QTRY_VERIFY(window->property("titleBarHidden").toBool());
    auto *appMenu = window->findChild<QObject *>("applicationMenuPopup");
    QVERIFY(appMenu);
    QVERIFY(QMetaObject::invokeMethod(appMenu, "open"));
    verifyPopup(appMenu);
    QVERIFY(QMetaObject::invokeMethod(appMenu, "close"));
}

void F4QuickViewSurfaceTests::functionBarLeavesStaySharpAndThemeLiveAt175Percent()
{
    QVariantMap scene = shellScene();
    scene.insert(QStringLiteral("menuBar"), QVariantMap{{QStringLiteral("items"), QVariantList{}}});
    scene.insert(QStringLiteral("keyBar"), keyBarModel(12));
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    if (qAbs(dpr - 1.75) > 0.001)
        QSKIP("175% DPR invocation required");
    auto *keyBar = fixture.item(QStringLiteral("keyBar"));
    QVERIFY(keyBar);
    auto *root = fixture.window->contentItem();

    for (int theme = 0; theme < 2; ++theme) {
        const QColor background(theme ? QStringLiteral("#213546") : QStringLiteral("#654321"));
        const QColor foreground(theme ? QStringLiteral("#f0d0a0") : QStringLiteral("#b8e2fa"));
        const QColor secondary(theme ? QStringLiteral("#9ab8d6") : QStringLiteral("#d8b0e0"));
        QVERIFY(fixture.window->setProperty("fBarBg", background));
        QVERIFY(fixture.window->setProperty("chromeText", foreground));
        QVERIFY(fixture.window->setProperty("mutedText", secondary));
        fixture.shell.chromeState()->applyState(
            {{QStringLiteral("keyBar"), keyBarModel(12, theme != 0)}}, 500 + theme);
        fixture.window->resize(theme ? 937 : 900, 640);
        QTest::mouseMove(fixture.window, QPoint(450, 300));
        QCoreApplication::processEvents();
        fixture.window->requestUpdate();
        QImage frame;
        QTRY_VERIFY_WITH_TIMEOUT(!(frame = fixture.window->grabWindow()).isNull(), 3000);
        const QString capture = qEnvironmentVariable("F4_KEYBAR_TEST_CAPTURE");
        if (!capture.isEmpty())
            QVERIFY(frame.save(capture + QStringLiteral("-%1.png").arg(theme)));
        QCOMPARE(keyBar->property("color").value<QColor>(), background);

        for (int index = 1; index <= 12; ++index) {
            for (const auto &prefix : {QStringLiteral("key-bar-action-"), QStringLiteral("key-bar-separator-")}) {
                auto *edge = visualItemWithObjectName(root, prefix + QString::number(index));
                QVERIFY(edge);
                const auto physical = edge->mapToItem(root, QPointF{}) * dpr;
                for (const auto value : {physical.x(), physical.y(), edge->width()*dpr, edge->height()*dpr})
                    QVERIFY2(qAbs(value-qRound(value)) < .001,
                             qPrintable(QString("%1 physical=%2").arg(edge->objectName()).arg(value, 0, 'f', 6)));
            }
            for (const QString &prefix : {QStringLiteral("key-bar-label-"),
                                          QStringLiteral("key-bar-shortcut-"),
                                          QStringLiteral("key-bar-icon-")}) {
                auto *leaf = visualItemWithObjectName(root, prefix + QString::number(index));
                QVERIFY(leaf);
                QVERIFY(leaf->isVisible());
                const QPointF origin = leaf->mapToItem(root, QPointF{});
                const QPointF xAxis = leaf->mapToItem(root, QPointF(1, 0)) - origin;
                const QPointF yAxis = leaf->mapToItem(root, QPointF(0, 1)) - origin;
                const QByteArray details = QStringLiteral("%1 origin=(%2,%3) physical at DPR %4")
                    .arg(leaf->objectName()).arg(origin.x() * dpr, 0, 'f', 6)
                    .arg(origin.y() * dpr, 0, 'f', 6).arg(dpr).toUtf8();
                QVERIFY2(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < 0.001, details.constData());
                QVERIFY2(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < 0.001, details.constData());
                QVERIFY2(qAbs(xAxis.x() - 1) < 0.001 && qAbs(xAxis.y()) < 0.001 &&
                         qAbs(yAxis.x()) < 0.001 && qAbs(yAxis.y() - 1) < 0.001,
                         "keybar visual leaf inherited a non-unit scene transform");
                if (prefix == QStringLiteral("key-bar-label-")) {
                    QCOMPARE(leaf->property("color").value<QColor>(), foreground);
                    QCOMPARE(leaf->property("renderType").toInt(), int(QQuickWindow::NativeTextRendering));
                } else if (prefix == QStringLiteral("key-bar-shortcut-")) {
                    QCOMPARE(leaf->property("color").value<QColor>(), secondary);
                } else {
                    QCOMPARE(QUrlQuery(leaf->property("source").toUrl())
                                 .queryItemValue(QStringLiteral("color")), foreground.name(QColor::HexArgb));
                }
            }
        }
        const QPointF origin = keyBar->mapToItem(root, QPointF{});
        const QRect crop(qRound(origin.x() * dpr), qRound(origin.y() * dpr),
                         qRound(keyBar->width() * dpr), qRound(keyBar->height() * dpr));
        QVERIFY(frame.rect().contains(crop));
        const QImage keybarFrame = frame.copy(crop);
        QVERIFY(imageContainsColor(keybarFrame, background));
        QVERIFY2(imageContainsColor(keybarFrame, foreground), "keybar action text did not render in the live theme");
        QVERIFY2(imageContainsColor(keybarFrame, secondary), "small function-key captions did not render in the live theme");
    }
    // At narrow widths the F12 caption can be completely elided.
    auto *last = visualItemWithObjectName(root, "key-bar-action-12");
    QVERIFY(last && last->property("labelTruncated").toBool());
    moveNativePointer(fixture.window, last->mapToScene(QPointF(6, 6)).toPoint());
    QQuickItem *tip = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((tip = visualItemWithObjectName(root, "key-bar-tip-text-12"))
                             && tip->isVisible(), 2500);
    QCOMPARE(tip->property("text").toString(), "Edit 12");
    const auto point = tip->mapToItem(root, QPointF{});
    for (qreal position : {point.x() * dpr, point.y() * dpr})
        QVERIFY2(qAbs(position - qRound(position)) < .001, qPrintable(QString::number(position, 'f', 6)));
    QCOMPARE(tip->mapToItem(root, QPointF(1, 0)) - point, QPointF(1, 0));
    QCOMPARE(tip->mapToItem(root, QPointF(0, 1)) - point, QPointF(0, 1));
    const auto image = fixture.window->grabWindow();
    const QRect textBounds(qRound(point.x() * dpr), qRound(point.y() * dpr),
                           qRound(tip->width() * dpr), qRound(tip->height() * dpr));
    QVERIFY(image.rect().contains(textBounds));
    const auto capture = qEnvironmentVariable("F4_KEYBAR_TEST_CAPTURE");
    if (!capture.isEmpty())
        QVERIFY(image.copy(textBounds).save(capture + "-tip.png"));
}

void F4QuickViewSurfaceTests::themeBooleanOptionsFollowLivePalette()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    auto *dialog = fixture.guiSettingsWindow();
    QVERIFY(dialog);
    dialog->show();
    QTRY_VERIFY(dialog->isVisible());
    for (const QString &prefix : {QStringLiteral("themeNeutralFileText"),
                                  QStringLiteral("themeSelectionBorder")}) {
        auto *row = dialog->findChild<QQuickItem *>(prefix + QStringLiteral("Panel"));
        auto *title = dialog->findChild<QQuickItem *>(prefix + QStringLiteral("Title"));
        auto *description = dialog->findChild<QQuickItem *>(prefix + QStringLiteral("Description"));
        auto *checkBox = dialog->findChild<QQuickItem *>(prefix + QStringLiteral("CheckBox"));
        auto *indicator = dialog->findChild<QQuickItem *>(prefix + QStringLiteral("Indicator"));
        auto *mark = dialog->findChild<QQuickItem *>(prefix + QStringLiteral("CheckMark"));
        QVERIFY(row && title && description && checkBox && indicator && mark);
        for (const bool alternate : {false, true}) {
            const QColor background(alternate ? "#352847" : "#263e45");
            const QColor text(alternate ? "#ffdfbb" : "#e1fbd3");
            const QColor muted(alternate ? "#adcbfb" : "#d2a3eb");
            const QColor accent(alternate ? "#7ccd54" : "#ea8255");
            const QColor control(alternate ? "#493259" : "#153429");
            for (const auto &setting : {qMakePair("dialogHeaderBg", background),
                    qMakePair("textColor", text), qMakePair("mutedText", muted),
                    qMakePair("dialogAccent", accent), qMakePair("controlBg", control)}) {
                QVERIFY(fixture.window->setProperty(setting.first, setting.second));
            }
            QCOMPARE(row->property("color").value<QColor>(), background);
            QCOMPARE(title->property("color").value<QColor>(), text);
            QCOMPARE(description->property("color").value<QColor>(), muted);
            for (const bool checked : {true, false}) {
                const char *setting = prefix == QStringLiteral("themeSelectionBorder")
                    ? "galleryShowSelectionBorders" : "galleryNeutralFileTextColors";
                QVERIFY(fixture.window->setProperty(setting, checked));
                QTest::mouseMove(dialog, QPoint(4, 4));
                QTRY_COMPARE(indicator->property("color").value<QColor>(), checked ? accent : control);
                QCOMPARE(mark->isVisible(), checked);
                if (!checked) {
                    checkBox->forceActiveFocus(Qt::TabFocusReason);
                    QTRY_VERIFY(checkBox->hasActiveFocus());
                }
                QImage frame;
                QTRY_VERIFY(!(frame = dialog->grabWindow()).isNull());
                const QRectF rect = row->mapRectToScene(row->boundingRect());
                const qreal dpr = dialog->devicePixelRatio();
                const QImage rowFrame = frame.copy(QRect(qRound(rect.x() * dpr), qRound(rect.y() * dpr),
                    qRound(rect.width() * dpr), qRound(rect.height() * dpr)));
                QVERIFY(imageContainsColor(rowFrame, background));
                QVERIFY(imageContainsColor(rowFrame, checked ? accent : control));
                QVERIFY(imageContainsColor(rowFrame, text));
                if (!checked)
                    QVERIFY(imageContainsColor(rowFrame, accent));
            }
        }
    }
    dialog->hide();
}

void F4QuickViewSurfaceTests::themeColorListHoverAndPressFlashHaveExplicitLifetimes()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);

    auto *dialog = fixture.window->findChild<QQuickWindow *>(
        QStringLiteral("themeColorConfigurator"));
    QVERIFY(dialog);

    const QVariantList definitions = fixture.window->property(
        "themeColorDefinitions").toList();
    int colorIndex = -1;
    QString colorId;
    for (int index = 0; index < definitions.size(); ++index) {
        const QVariantMap definition = definitions.at(index).toMap();
        const QString candidate = definition.value(QStringLiteral("id"))
                                      .toString();
        if (!candidate.isEmpty() && fixture.window->property(
                candidate.toUtf8().constData()).isValid()) {
            colorIndex = index;
            colorId = candidate;
            break;
        }
    }
    QVERIFY(colorIndex >= 0);
    QVERIFY(!colorId.isEmpty());

    const QColor original(QStringLiteral("#123456"));
    const QColor activeHighlight(QStringLiteral("#00ff00"));
    QCOMPARE(dialog->property("activeFlashColor").value<QColor>(),
             activeHighlight);
    QVERIFY(fixture.window->setProperty(
        colorId.toUtf8().constData(), original));
    dialog->setProperty("selectedIndex", colorIndex == 0 ? 1 : 0);

    const auto invokeColorMethod = [&](const char *method) {
        return QMetaObject::invokeMethod(
            dialog, method, Qt::DirectConnection,
            Q_ARG(QVariant, QVariant(colorId)));
    };

    // Hover preview reaches green and remains there until the pointer leaves.
    QVERIFY(invokeColorMethod("flash"));
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.window->property(colorId.toUtf8().constData()).value<QColor>(),
        activeHighlight, 1000);
    QTest::qWait(220);
    QCOMPARE(fixture.window->property(colorId.toUtf8().constData())
                 .value<QColor>(), activeHighlight);
    QVERIFY(invokeColorMethod("endHoverFlash"));
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.window->property(colorId.toUtf8().constData()).value<QColor>(),
        original, 1000);

    // Once active, hover is quiet, but an actual press still marks the row
    // green while held and returns to the source color on release.
    dialog->setProperty("selectedIndex", colorIndex);
    QCoreApplication::processEvents();
    QCOMPARE(fixture.window->property(colorId.toUtf8().constData())
                 .value<QColor>(), original);
    QVERIFY(invokeColorMethod("flash"));
    QTest::qWait(220);
    QCOMPARE(fixture.window->property(colorId.toUtf8().constData())
                 .value<QColor>(), original);

    QVERIFY(invokeColorMethod("startPressFlash"));
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.window->property(colorId.toUtf8().constData()).value<QColor>(),
        activeHighlight, 1000);
    QTest::qWait(220);
    QCOMPARE(fixture.window->property(colorId.toUtf8().constData())
                 .value<QColor>(), activeHighlight);
    QVERIFY(invokeColorMethod("endPressFlash"));
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.window->property(colorId.toUtf8().constData()).value<QColor>(),
        original, 1000);
    QTest::qWait(220);
    QCOMPARE(fixture.window->property(colorId.toUtf8().constData())
                 .value<QColor>(), original);
}

void F4QuickViewSurfaceTests::historyHeldUpKeepsRowsOnPhysicalPixels()
{
    QVariantList rows;
    for (int index = 0; index < 240; ++index)
        rows.append(QVariantMap{{"index", index}, {"details", QVariantMap{
            {"kind", "history"}, {"columns", "command"}, {"primary", "command text"},
            {"path", "C:/work"}, {"date", "2026-09-14 00:00:00"}}}});
    QVariantMap menu{{"id", "history-scroll"}, {"kind", "menu"}, {"role", "vmenu"}, {"title", "History [query]"},
        {"w", 90}, {"h", 32}, {"x", 3}, {"y", 2}, {"selected", 239}, {"top", 210}, {"items", rows}};
    auto scene = shellScene(); scene["menus"] = QVariantList{menu};
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    fixture.window->resize(1001, 643);
    QTest::qWait(60);
    auto *root = fixture.window->contentItem();
    const qreal dpr = fixture.window->devicePixelRatio();
    QCOMPARE(dpr, 1.75);
    auto *title = visualItemWithObjectName(root, "semanticMenuTitle-history-scroll");
    auto *historyList = visualItemWithObjectName(root, "semanticMenuList-history-scroll");
    QVERIFY(historyList);
    QVERIFY(title && title->isVisible());
    QCOMPARE(title->property("text").toString(), QString("History [query]"));
    const auto titleOrigin = title->mapToItem(root, QPointF());
    QVERIFY(qAbs(titleOrigin.x()*dpr-qRound64(titleOrigin.x()*dpr)) < .001);
    QVERIFY(qAbs(titleOrigin.y()*dpr-qRound64(titleOrigin.y()*dpr)) < .001);
    QCOMPARE(title->mapToItem(root,QPointF(1,0))-titleOrigin,QPointF(1,0));
    QCOMPARE(title->mapToItem(root,QPointF(0,1))-titleOrigin,QPointF(0,1));
    qreal scrollingTop = -1;
    QList<int> positions;
    for (int index = 238; index >= 158; --index) positions.append(index);
    for (int index = 159; index <= 238; ++index) positions.append(index);
    for (int step = 0; step < positions.size(); ++step) {
        const int index = positions[step];
        if (step == 81) scrollingTop = -1;
        menu["selected"] = index; menu["top"] = qMax(0, index - 10);
        fixture.shell.applyCommandMenus({menu}, true);
        fixture.shell.deliverCommandMenuStates(fixture.shell.overlayState()->commandMenuStates());
        QTest::qWait(4);
        const auto capture = fixture.window->grabWindow();
        QVERIFY(!capture.isNull());
        QQuickItem *row = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((row = visualItemWithObjectName(root, "semanticMenuItem-history-scroll-" + QString::number(index))), 1000);
        if ((step < 81 && index <= 218) || (step >= 81 && index >= 181)) {
            const qreal top = row->mapToItem(root, QPointF()).y() * dpr;
            if (scrollingTop >= 0)
                QVERIFY2(qAbs(top - scrollingTop) < .001,
                    qPrintable(QString("top row jumped from %1 to %2 physical px at row %3; contentY=%4 rowY=%5 anchorY=%6 anchorIndex=%7 listSceneY=%8 listHeight=%9 rowHeight=%10 rawSceneY=%11")
                        .arg(scrollingTop).arg(top).arg(index)
                        .arg(historyList->property("contentY").toDouble())
                        .arg(row->y())
                        .arg(historyList->property("historyAnchorY").toDouble())
                        .arg(historyList->property("historyAnchorIndex").toInt())
                        .arg(historyList->mapToItem(root, QPointF()).y()*dpr)
                        .arg(historyList->height()*dpr).arg(row->height()*dpr)
                        .arg(row->parentItem()->mapToItem(root, QPointF(row->x(), row->y())).y()*dpr)));
            scrollingTop = top;
        }
        for (const auto &column : {QString("primary"), QString("path"), QString("date")}) {
            auto *leaf = visualItemWithObjectName(row, "semanticHistory-history-scroll-" + QString::number(index) + "-" + column);
            QVERIFY(leaf && leaf->isVisible());
            const auto origin = leaf->mapToItem(root, QPointF());
            for (const qreal coordinate : {origin.x(), origin.y(), row->mapToItem(root, QPointF()).y()}) {
                const qreal physical = coordinate * dpr;
                QVERIFY2(qAbs(physical - qRound64(physical)) < .001,
                    qPrintable(QString("row %1 %2: %3 physical px").arg(index).arg(column).arg(physical, 0, 'f', 6)));
            }
            QCOMPARE(leaf->mapToItem(root,QPointF(1,0))-origin,QPointF(1,0));
            QCOMPARE(leaf->mapToItem(root,QPointF(0,1))-origin,QPointF(0,1));
        }
        if (index == 158 && qEnvironmentVariableIsSet("F4_HISTORY_SCROLL_CAPTURE"))
            QVERIFY(capture.save(qEnvironmentVariable("F4_HISTORY_SCROLL_CAPTURE")));
    }
}

void F4QuickViewSurfaceTests::largeHistoryLatencyProfile()
{
    if (!qEnvironmentVariableIsSet("F4_HISTORY_PROFILE")) QSKIP("opt-in latency profile");
    for (const auto &kind : {QString("commands"), QString("files"), QString("folders")}) {
        const int count = kind == "commands" ? 2432 : kind == "files" ? 999 : 1294;
        QVariantList items;
        for (int i=0; i<count; ++i) {
            const auto path = QString("C:/Projects/folder-%1/long filename with spaces %1.txt").arg(i);
            QVariantMap details{{"kind","history"},{"columns",kind=="commands"?"command":"dated"},
                {"primary",kind=="commands"?"app --input "+path+" --check":path},
                {"path","C:/Projects"},{"date","2026-09-13 12:34:56"}};
            items.append(QVariantMap{{"index",i},{"details",details}});
        }
        QVariantMap menu{{"id","profile-history"},{"kind","menu"},{"role","vmenu"},
            {"title",kind+" history"},{"x",4},{"y",3},{"w",120},{"h",42},
            {"selected",count-1},{"top",count-39},{"viewHeight",38},{"items",items}};
        QuickViewFixture fixture(shellScene());
        QVERIFY(fixture.window);
        fixture.window->resize(1400,900);
        QTest::qWait(40);
        qInfo() << "HISTORY window" << fixture.window->isVisible() << fixture.window->isExposed()
                << fixture.window->size();
        QList<double> openTimes, pageTimes, applyTimes;
        QVariantList retainedMenus;
        const auto present = [&](const QVariantList &menus, QList<double> &samples, bool stateOnly = false) {
            QVariantList wireMenus = menus;
            if (stateOnly) {
                auto wireMenu = wireMenus.first().toMap();
                wireMenu.remove("items");
                wireMenus[0] = wireMenu;
            }
            const auto packet=QJsonDocument::fromVariant(wireMenus).toJson(QJsonDocument::Compact);
            QSignalSpy swapped(fixture.window,&QQuickWindow::frameSwapped);
            QElapsedTimer timer; timer.start();
            auto decoded = QJsonDocument::fromJson(packet).toVariant().toList();
            if (stateOnly) {
                // The protocol reducer validates the revision and shares this
                // accepted QVariantList. Its rejection paths have controller tests.
                auto header = decoded.first().toMap();
                header["items"] = retainedMenus.first().toMap().value("items");
                decoded[0] = header;
            }
            fixture.shell.applyCommandMenus(decoded,true);
            fixture.shell.deliverCommandMenuStates(fixture.shell.overlayState()->commandMenuStates());
            retainedMenus = decoded;
            const double apply=timer.nsecsElapsed()/1e6;
            fixture.window->requestUpdate();
            while(swapped.isEmpty() && timer.elapsed()<5000) {
                QCoreApplication::processEvents(QEventLoop::AllEvents,1);
                if(swapped.isEmpty()) QTest::qWait(1);
            }
            QVERIFY(!swapped.isEmpty());
            samples.append(timer.nsecsElapsed()/1e6);
            applyTimes.append(apply);
        };
        for(int i=0;i<5;++i) {
            present(QVariantList{menu},openTimes);
            if (QTest::currentTestFailed()) return;
            fixture.shell.applyCommandMenus({},true);
            QCoreApplication::processEvents();
        }
        fixture.shell.applyCommandMenus(QVariantList{menu},true);
        QTest::qWait(30);
        for(int i=1;i<=40;++i) {
            const int selected=count-1-(i*30)%(count-1);
            menu["selected"]=selected; menu["top"]=qMax(0,selected-10);
            present(QVariantList{menu},pageTimes,true);
            if (QTest::currentTestFailed()) return;
        }
        const auto report=[&](const QString &phase,QList<double> values) {
            std::sort(values.begin(),values.end());
            qInfo().noquote()<<QString("HISTORY %1 %2 p50=%3ms p95=%4ms")
                .arg(kind,phase).arg(values[values.size()/2],0,'f',3)
                .arg(values[qMin(values.size()-1,values.size()*95/100)],0,'f',3);
        };
        report("open",openTimes);report("page",pageTimes);report("apply",applyTimes);
    }
}

void F4QuickViewSurfaceTests::userMenuRecordDialogLeavesStaySharpAt175Percent()
{
    const QString path = qEnvironmentVariable("F4_USERMENU_EDITOR_SCENE");
    if (path.isEmpty()) QSKIP("Generate the Go editor scene with F4_USERMENU_EDITOR_SCENE first");
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto node = QJsonDocument::fromJson(file.readAll()).toVariant().toMap();
    QVERIFY(!node.isEmpty());
    auto scene = shellScene();
    scene["dialogs"] = QVariantList{node};
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    fixture.window->resize(1300, 1100);
    QTest::qWait(150);
    auto *root = fixture.window->contentItem();
    auto *dialog = visualItemWithObjectName(root, "semanticDialog-id:settings-record-dialog");
    QVERIFY(dialog && dialog->isVisible());
    const qreal dpr = fixture.window->devicePixelRatio();
    QCOMPARE(dpr, 1.75);
    int leaves = 0;
    const auto inspect = [&](auto &&self, QQuickItem *item) -> void {
        if (item->isVisible() && (item->property("renderType").isValid() || item->inherits("QQuickImage"))) {
            ++leaves;
            const auto origin = item->mapToItem(root, QPointF{});
            const QString detail = QString("%1 physical=(%2,%3)").arg(item->objectName())
                .arg(origin.x()*dpr,0,'f',6).arg(origin.y()*dpr,0,'f',6);
            QVERIFY2(!item->objectName().isEmpty(), qPrintable(detail));
            QVERIFY2(qAbs(origin.x()*dpr-qRound(origin.x()*dpr))<.001, qPrintable(detail));
            QVERIFY2(qAbs(origin.y()*dpr-qRound(origin.y()*dpr))<.001, qPrintable(detail));
            QCOMPARE(item->mapToItem(root,QPointF(1,0))-origin,QPointF(1,0));
            QCOMPARE(item->mapToItem(root,QPointF(0,1))-origin,QPointF(0,1));
        }
        for (auto *child : item->childItems()) self(self,child);
    };
    inspect(inspect,dialog);
    QVERIFY(leaves >= 10);
    QVERIFY(fixture.window->grabWindow().save(path + ".png"));
}

void F4QuickViewSurfaceTests::userMenuEditorMoveKeepsLayout()
{
    QVariantMap node{{"id", "drag-menu-editor"}, {"kind", "dialog"}, {"title", "Edit User Menu"},
        {"x", 10}, {"y", 8}, {"w", 70}, {"h", 16}, {"modal", true}, {"showClose", true},
        {"children", QVariantList{
            QVariantMap{{"id", "hotkey-label"}, {"kind", "text"}, {"text", "Hot key:"}, {"x", 12}, {"y", 9}, {"w", 8}, {"h", 1}},
            QVariantMap{{"id", "hotkey"}, {"kind", "edit"}, {"text", "F24"}, {"x", 12}, {"y", 10}, {"w", 3}, {"h", 1}},
            QVariantMap{{"id", "name-label"}, {"kind", "text"}, {"text", "Label:"}, {"x", 12}, {"y", 11}, {"w", 6}, {"h", 1}},
            QVariantMap{{"id", "name"}, {"kind", "edit"}, {"text", "ZoinGallery here"}, {"x", 12}, {"y", 12}, {"w", 66}, {"h", 1}, {"focused", true}},
            QVariantMap{{"id", "header-rule"}, {"kind", "separator"}, {"x", 10}, {"y", 13}, {"w", 70}, {"h", 1}},
            QVariantMap{{"id", "command-label"}, {"kind", "text"}, {"text", "Command:"}, {"x", 12}, {"y", 14}, {"w", 8}, {"h", 1}},
            QVariantMap{{"id", "commands"}, {"kind", "multiLineEdit"}, {"layoutRole", "dialog-viewport"}, {"text", "ZoinGallery.exe"}, {"x", 12}, {"y", 15}, {"w", 66}, {"h", 6}},
            QVariantMap{{"id", "footer-rule"}, {"kind", "separator"}, {"x", 10}, {"y", 21}, {"w", 70}, {"h", 1}},
            QVariantMap{{"id", "save"}, {"kind", "button"}, {"text", "Save"}, {"x", 34}, {"y", 22}, {"w", 10}, {"h", 1}},
            QVariantMap{{"id", "cancel"}, {"kind", "button"}, {"text", "Cancel"}, {"x", 46}, {"y", 22}, {"w", 10}, {"h", 1}}
        }}};
    auto scene = shellScene();
    scene["menus"] = QVariantList{titledUserMenu("Main menu", true)};
    node["stackOrder"] = 2;
    scene["dialogs"] = QVariantList{node};
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    fixture.window->resize(1200, 900);
    QTest::qWait(100);
    auto *root = fixture.window->contentItem();
    QQuickItem *dialog = nullptr;
    QTRY_VERIFY((dialog = visualItemWithObjectName(root, "semanticDialog-drag-menu-editor")));
    auto *caption = visualItemWithObjectName(dialog, "dialogWidget-command-labelText");
    auto *commands = visualItemWithObjectName(dialog, "dialogWidget-commandsMultiLine");
    auto *body = visualItemWithObjectName(dialog, "dialogBody");
    QVERIFY(caption && commands && body);
    const auto gap = [&] {
        return commands->mapToItem(root, QPointF()).y()
            - caption->mapToItem(root, QPointF(0, caption->height())).y();
    };
    QVERIFY2(gap() >= 0 && gap() <= 8,
             qPrintable(QString("Command caption gap is %1 physical pixels")
                            .arg(gap() * fixture.window->devicePixelRatio())));
    const auto oldPosition = dialog->position();
    const auto oldSize = dialog->size();
    fixture.shell.clearActions();
    QVERIFY(QMetaObject::invokeMethod(dialog, "moveTo", Q_ARG(QVariant, dialog->x() + 40),
                                     Q_ARG(QVariant, dialog->y() + 35)));
    QVERIFY(QMetaObject::invokeMethod(dialog, "commitPosition"));
    QTRY_VERIFY(dialog->position() != oldPosition);
    QTRY_VERIFY(std::any_of(fixture.shell.actions.cbegin(), fixture.shell.actions.cend(),
        [](const auto &action) { return action.value("action") == "dialog.geometry"; }));
    const auto move = *std::find_if(fixture.shell.actions.cbegin(), fixture.shell.actions.cend(),
        [](const auto &action) { return action.value("action") == "dialog.geometry"; });
    QCOMPARE(move.value("w").toInt(), 70);
    QCOMPARE(move.value("h").toInt(), 16);
    QVERIFY(move.value("positionOnly").toBool());

    const int dx = move.value("x").toInt() - node.value("x").toInt();
    const int dy = move.value("y").toInt() - node.value("y").toInt();
    auto children = node.value("children").toList();
    for (auto &child : children) {
        auto widget = child.toMap();
        widget["x"] = widget.value("x").toInt() + dx;
        widget["y"] = widget.value("y").toInt() + dy;
        child = widget;
    }
    node["x"] = move.value("x");
    node["y"] = move.value("y");
    node["children"] = children;
    scene["dialogs"] = QVariantList{node};
    fixture.shell.setScene(scene);
    QTRY_COMPARE(dialog->size(), oldSize);

    const auto oldCommandHeight = commands->height();
    const QRectF movedBounds(dialog->position(), dialog->size());
    QVERIFY(QMetaObject::invokeMethod(dialog, "resizeFrom", Q_ARG(QVariant, 8),
        Q_ARG(QVariant, 0), Q_ARG(QVariant, -80), Q_ARG(QVariant, movedBounds)));
    QTRY_VERIFY(commands->height() < oldCommandHeight);
    QVERIFY(gap() >= 0 && gap() <= 8);
    QVERIFY(qAbs(body->property("contentHeight").toReal() - body->height()) < 0.001);
    auto *save = visualItemWithObjectName(dialog, "dialogWidget-saveButton");
    auto *cancel = visualItemWithObjectName(dialog, "dialogWidget-cancelButton");
    QVERIFY(save && cancel);
    for (auto *button : {save, cancel})
        QVERIFY(body->boundingRect().contains(button->mapRectToItem(body, button->boundingRect())));
    fixture.shell.clearActions();
    QVERIFY(QMetaObject::invokeMethod(dialog, "commitGeometry"));
    QTRY_VERIFY(std::any_of(fixture.shell.actions.cbegin(), fixture.shell.actions.cend(),
        [](const auto &action) { return action.value("action") == "dialog.geometry"; }));
    const auto resize = *std::find_if(fixture.shell.actions.cbegin(), fixture.shell.actions.cend(),
        [](const auto &action) { return action.value("action") == "dialog.geometry"; });
    QCOMPARE(resize.value("h").toInt(), 16);

    const qreal dpr = fixture.window->devicePixelRatio();
    const auto bounds = dialog->mapRectToItem(root, dialog->boundingRect());
    auto *hotkey = visualItemWithObjectName(dialog, "dialogWidget-hotkeyEditTextInput");
    QVERIFY(hotkey);
    const auto keyWidth = QFontMetricsF(hotkey->property("font").value<QFont>()).horizontalAdvance("F24");
    QVERIFY2(hotkey->width() >= keyWidth + 1, qPrintable(QString("F24 input %1 px, need %2 px")
        .arg(hotkey->width()*dpr).arg((keyWidth + 1)*dpr)));
    for (const QString &name : {"semanticDialogTitle", "dialogWidget-hotkey-labelText",
            "dialogWidget-hotkeyEditTextInput", "dialogWidget-name-labelText",
            "dialogWidget-nameEditTextInput", "dialogWidget-command-labelText",
            "dialogWidget-commandsMultiLineTextEdit", "dialogWidget-saveButtonText", "dialogWidget-cancelButtonText"}) {
        QQuickItem *leaf = nullptr;
        QTRY_VERIFY((leaf = visualItemWithObjectName(dialog, name)));
        QVERIFY2(leaf->isVisible(), qPrintable(name));
        auto origin = [&] { return leaf->mapToItem(root, QPointF{}); };
        const auto aligned = [dpr](qreal coordinate) {
            return qAbs(coordinate * dpr - qRound(coordinate * dpr)) < 0.001;
        };
        QTRY_VERIFY2(aligned(origin().x()) && aligned(origin().y()),
            qPrintable(QStringLiteral("%1 physical origin (%2, %3)")
                .arg(name).arg(origin().x()*dpr).arg(origin().y()*dpr)));
        QVERIFY2(bounds.contains(origin()), qPrintable(name));
        QCOMPARE(leaf->mapToItem(root, QPointF(1, 0)) - origin(), QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(root, QPointF(0, 1)) - origin(), QPointF(0, 1));
    }
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    const QString path = qEnvironmentVariable("F4_MENU_DRAG_CAPTURE");
    if (!path.isEmpty())
        QVERIFY(capture.save(path));
}

void F4QuickViewSurfaceTests::helpResizeReportsColumnsAtTheSameHeight()
{
    auto scene = shellScene();
    scene["dialogs"] = QVariantList{QVariantMap{
        {"id", "help-resize"}, {"kind", "dialog"}, {"layout", "help"}, {"title", "Help"},
        {"w", 76}, {"h", 20}, {"topic", "Contents"}, {"pageRows", 15}, {"totalRows", 30},
        {"helpLines", QVariantList{QVariantMap{{"index", 0}, {"spans", QVariantList{
            QVariantMap{{"text", "Help contents"}, {"link", -1}}}}}}}
    }};
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *root = fixture.window->contentItem();
    QQuickItem *dialog = nullptr;
    QTRY_VERIFY((dialog = visualItemWithObjectName(root, "semanticDialog-help-resize")));
    const auto viewport = [&]() -> QVariantMap {
        for (auto it = fixture.shell.actions.crbegin(); it != fixture.shell.actions.crend(); ++it) {
            if (it->value("action") == "help.viewport")
                return *it;
        }
        return {};
    };
    QTRY_VERIFY(viewport().value("columns").toInt() > 0);
    const auto initial = viewport();
    const auto resize = [&](int delta) {
        const QRectF bounds(dialog->position(), dialog->size());
        QVERIFY(QMetaObject::invokeMethod(dialog, "resizeFrom", Q_ARG(QVariant, 2),
            Q_ARG(QVariant, delta), Q_ARG(QVariant, 0), Q_ARG(QVariant, bounds)));
    };
    fixture.shell.clearActions();
    resize(-140);
    QTRY_VERIFY(viewport().value("columns").toInt() > 0
                && viewport().value("columns").toInt() < initial.value("columns").toInt());
    QCOMPARE(viewport().value("rows"), initial.value("rows"));
    const auto columns = viewport().value("columns").toInt();
    fixture.shell.clearActions();
    resize(140);
    QTRY_VERIFY(viewport().value("columns").toInt() > columns);
    QCOMPARE(viewport().value("rows"), initial.value("rows"));

    auto *line = visualItemWithObjectName(root, "semanticHelpLine-0");
    QVERIFY(line && line->isVisible());
    const auto origin = line->mapToItem(root, QPointF{});
    const qreal dpr = fixture.window->devicePixelRatio();
    for (qreal coordinate : {origin.x(), origin.y()})
        QVERIFY(qAbs(coordinate * dpr - qRound(coordinate * dpr)) < 0.001);
    QCOMPARE(line->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0));
    QCOMPARE(line->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1));
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    const QString path = qEnvironmentVariable("F4_HELP_RESIZE_CAPTURE");
    if (!path.isEmpty())
        QVERIFY(capture.save(path));
}

void F4QuickViewSurfaceTests::far3ImportDialogLeavesStaySharpAt175Percent_data()
{
    QTest::addColumn<bool>("userMenu");
    QTest::newRow("history") << false;
    QTest::newRow("user-menu") << true;
}

void F4QuickViewSurfaceTests::far3ImportDialogLeavesStaySharpAt175Percent()
{
    QFETCH(bool, userMenu);
    auto scene = shellScene();
    scene.insert("dialogs", QVariantList{QVariantMap{{"id", "far3-import"}, {"kind", "dialog"},
        {"title", userMenu ? "Import Far3 user menu" : "Import Far3 history"}, {"x", 20}, {"y", 10}, {"w", 60}, {"h", 11},
        {"modal", true}, {"showClose", true}, {"children", QVariantList{
            QVariantMap{{"id","far3-label"},{"kind","text"},{"text",userMenu ? "FarMenu.ini or Far folder:" : "Far3 folder or history.db:"},{"x",22},{"y",12},{"w",25},{"h",1}},
            QVariantMap{{"id","far3-path"},{"kind","edit"},{"text",R"(C:\Programs\Far3)"},{"focused",true},{"x",22},{"y",14},{"w",56},{"h",1}},
            QVariantMap{{"id","far3-note"},{"kind","text"},{"text",userMenu ? "Import into the global menu draft." : "Merge histories; skip duplicates."},{"x",22},{"y",16},{"w",32},{"h",1}},
            QVariantMap{{"id","far3-import-button"},{"kind","button"},{"text","Import"},{"x",40},{"y",18},{"w",10},{"h",1}},
            QVariantMap{{"id","far3-cancel"},{"kind","button"},{"text","Cancel"},{"x",52},{"y",18},{"w",10},{"h",1}}
        }}}});
    if (userMenu) {
        auto dialogs = scene.value("dialogs").toList();
        auto dialog = dialogs[0].toMap();
        auto children = dialog.value("children").toList();
        children.append(QVariantMap{{"id","far3-detail"},{"kind","text"},
            {"text","Apply saves the imported entries."},{"x",22},{"y",17},{"w",34},{"h",1}});
        dialog["children"] = children;
        dialogs[0] = dialog;
        scene["dialogs"] = dialogs;
    }
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *root = fixture.window->contentItem();
    const auto dpr = fixture.window->devicePixelRatio();
    QCOMPARE(dpr, 1.75);
    QStringList names{"semanticDialogTitle", "titleBarButtonIcon", "dialogWidget-far3-labelText",
        "dialogWidget-far3-noteText", "dialogWidget-far3-pathEditTextInput",
        "dialogWidget-far3-import-buttonButtonText", "dialogWidget-far3-cancelButtonText"};
    if (userMenu) names.append("dialogWidget-far3-detailText");
    for (const QSize size : {QSize(1101, 803), QSize(801, 601)}) {
        fixture.window->resize(size);
        QTest::qWait(60);
        auto *dialog = visualItemWithObjectName(root, "semanticDialog-far3-import");
        QVERIFY(dialog && dialog->isVisible());
        const auto bounds = dialog->mapRectToItem(root, dialog->boundingRect());
        for (const auto &name : names) {
            auto *scope = name == "titleBarButtonIcon"
                ? visualItemWithObjectName(dialog, "dialogCloseButton") : dialog;
            QVERIFY(scope);
            auto *leaf = visualItemWithObjectName(scope, name);
            QVERIFY2(leaf && leaf->isVisible(), qPrintable(name));
            const auto origin = leaf->mapToItem(root, QPointF());
            for (qreal coordinate : {origin.x(), origin.y()}) {
                const qreal physical = coordinate*dpr;
                QVERIFY2(qAbs(physical-qRound(physical)) < .001,
                    qPrintable(QStringLiteral("%1: %2 physical px").arg(name).arg(physical,0,'f',6)));
            }
            QCOMPARE(leaf->mapToItem(root,QPointF(1,0))-origin,QPointF(1,0));
            QCOMPARE(leaf->mapToItem(root,QPointF(0,1))-origin,QPointF(0,1));
            QVERIFY(bounds.contains(origin));
        }
    }
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    const QString path = qEnvironmentVariable("F4_FAR3_DIALOG_CAPTURE");
    if (!path.isEmpty()) QVERIFY(capture.save(path + (userMenu ? "-usermenu.png" : "-history.png")));
}

void F4QuickViewSurfaceTests::themeDialogControlsStayOnPhysicalPixelGridAt175Percent()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);

    auto *dialog = fixture.window->findChild<QQuickWindow *>(
        QStringLiteral("themeColorConfigurator"));
    QVERIFY(dialog);
    const qreal dpr = dialog->devicePixelRatio();
    if (qAbs(dpr - 1.75) >= 0.001)
        QSKIP("175% scale invocation required");

    dialog->resize(720, 720);
    dialog->show();
    dialog->requestActivate();
    QTRY_VERIFY_WITH_TIMEOUT(dialog->isVisible(), 1000);
    QCoreApplication::processEvents();

    auto *guiDialog = fixture.guiSettingsWindow();
    QVERIFY(guiDialog);
    guiDialog->show();
    QTRY_VERIFY(guiDialog->isVisible());
    QCoreApplication::processEvents();
    const auto findItem = [&](const QString &name) {
        auto *item = guiDialog->findChild<QQuickItem *>(name);
        return item ? item : dialog->findChild<QQuickItem *>(name);
    };
    QQuickItem *const dialogRoot = guiDialog->contentItem();
    QVERIFY(dialogRoot);

    QQuickItem *const themeItemsList = dialog->findChild<QQuickItem *>(
        QStringLiteral("themeItemsList"));
    QVERIFY(themeItemsList);
    QTRY_VERIFY_WITH_TIMEOUT(themeItemsList->isVisible(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(themeItemsList->height() >= 35.0, 1000);
    QVERIFY(themeItemsList->property("count").toInt() > 0);
    QTRY_VERIFY_WITH_TIMEOUT(
        themeItemsList->property("contentHeight").toReal()
            > themeItemsList->height(),
        1000);

    const auto verifyWholePhysicalCoordinate = [dpr](
            qreal logicalCoordinate, const QString &description) {
        const qreal physicalCoordinate = logicalCoordinate * dpr;
        const QByteArray details = QStringLiteral(
            "%1 is %2 physical pixels at DPR %3")
                                       .arg(description)
                                       .arg(physicalCoordinate, 0, 'f', 6)
                                       .arg(dpr, 0, 'f', 2)
                                       .toUtf8();
        QVERIFY2(qAbs(physicalCoordinate - qRound(physicalCoordinate))
                     < 0.001,
                 details.constData());
    };
    const auto verifyItem = [&](QQuickItem *item, const QString &name) {
        QVERIFY2(item, qPrintable(name));
        if (!item)
            return;
        const QPointF origin = item->mapToItem(item->window()->contentItem(), QPointF{});
        verifyWholePhysicalCoordinate(origin.x(), name + QStringLiteral(" x"));
        verifyWholePhysicalCoordinate(origin.y(), name + QStringLiteral(" y"));
        verifyWholePhysicalCoordinate(item->width(),
                                      name + QStringLiteral(" width"));
        verifyWholePhysicalCoordinate(item->height(),
                                      name + QStringLiteral(" height"));
    };

    const QStringList controlNames{
        QStringLiteral("themeFontRenderTypePanel"),
        QStringLiteral("themeFontRenderTypeCombo"),
        QStringLiteral("themeFontRenderTypeComboIndicator"),
        QStringLiteral("themeFontRenderTypeComboBackground"),
        QStringLiteral("themeMouseWheelPanel"),
        QStringLiteral("themeMouseWheelCombo"),
        QStringLiteral("themeMouseWheelComboIndicator"),
        QStringLiteral("themeMouseWheelComboBackground"),
        QStringLiteral("themeIconSetPanel"),
        QStringLiteral("themeIconSetCombo"),
        QStringLiteral("themeIconSetComboIndicator"),
        QStringLiteral("themeIconSetComboBackground"),
        QStringLiteral("themeNeutralFileTextPanel"),
        QStringLiteral("themeNeutralFileTextLabels"),
        QStringLiteral("themeNeutralFileTextTitle"),
        QStringLiteral("themeNeutralFileTextDescription"),
        QStringLiteral("themeNeutralFileTextCheckBox"),
        QStringLiteral("themeNeutralFileTextCheckBoxText"),
        QStringLiteral("themeNeutralFileTextIndicator"),
        QStringLiteral("themeNeutralFileTextCheckMark"),
        QStringLiteral("themeSelectionBorderPanel"),
        QStringLiteral("themeSelectionBorderLabels"),
        QStringLiteral("themeSelectionBorderTitle"),
        QStringLiteral("themeSelectionBorderDescription"),
        QStringLiteral("themeSelectionBorderCheckBox"),
        QStringLiteral("themeSelectionBorderCheckBoxText"),
        QStringLiteral("themeSelectionBorderIndicator"),
        QStringLiteral("themeSelectionBorderCheckMark"),
        QStringLiteral("themeHeaderDivider"),
        QStringLiteral("themeDialogHeader"),
        QStringLiteral("themeColorFilter"),
        QStringLiteral("themeItemsList"),
        QStringLiteral("themeListScrollBar"),
        QStringLiteral("themeColorDivider"),
        QStringLiteral("themeActiveColorRow"),
        QStringLiteral("themeColorGroupBadge"),
        QStringLiteral("themeColorPreviewSwatch"),
        QStringLiteral("themeColorWheel"),
        QStringLiteral("themeHueSlider"),
        QStringLiteral("themeHueInputBox"),
        QStringLiteral("themeChromaSlider"),
        QStringLiteral("themeChromaInputBox"),
        QStringLiteral("themeLightnessSlider"),
        QStringLiteral("themeLightnessInputBox"),
        QStringLiteral("themeAlphaSlider"),
        QStringLiteral("themeAlphaInputBox"),
        QStringLiteral("themeRgbHexRow"),
        QStringLiteral("themeRedInputBox"),
        QStringLiteral("themeGreenInputBox"),
        QStringLiteral("themeBlueInputBox"),
        QStringLiteral("themeHexInputBox"),
        QStringLiteral("themeFooterDivider"),
        QStringLiteral("themeColorFooter"),
        QStringLiteral("themeResetElementButton"),
        QStringLiteral("themeResetAllButton"),
        QStringLiteral("themeRestoreSavedButton"),
        QStringLiteral("themeSaveButton"),
        QStringLiteral("themeCloseButton"),
    };
    for (const QString &name : controlNames)
        verifyItem(findItem(name), name);

    for (const QString &name : {
             QStringLiteral("themeNeutralFileTextCheckMark"),
             QStringLiteral("themeSelectionBorderCheckMark"),
         }) {
        QQuickItem *const mark = findItem(name);
        QVERIFY(mark);
        const QUrl source = mark->property("source").toUrl();
        QVERIFY(source.isValid());
        QCOMPARE(source.fileName(), QStringLiteral("check.svg"));
        QCOMPARE(QUrlQuery(source).queryItemValue(QStringLiteral("size")),
                 QStringLiteral("12"));
        QCOMPARE(QUrlQuery(source).queryItemValue(QStringLiteral("dpr")),
                 QStringLiteral("1.75"));
        QCOMPARE(mark->property("opticalVerticalOffset").toReal() * dpr,
                 1.0);
        QCOMPARE(mark->property("sourceSize").toSize(), QSize(12, 12));
    }

    const QStringList optionVisualNames{
        QStringLiteral("themeFontRenderTypeLabels"),
        QStringLiteral("themeFontRenderTypeTitle"),
        QStringLiteral("themeFontRenderTypeDescription"),
        QStringLiteral("themeMouseWheelLabels"),
        QStringLiteral("themeMouseWheelTitle"),
        QStringLiteral("themeMouseWheelDescription"),
        QStringLiteral("themeIconSetLabels"),
        QStringLiteral("themeIconSetTitle"),
        QStringLiteral("themeIconSetDescription"),
        QStringLiteral("themeNeutralFileTextLabels"),
        QStringLiteral("themeNeutralFileTextTitle"),
        QStringLiteral("themeNeutralFileTextDescription"),
    };
    for (const QString &name : optionVisualNames) {
        QQuickItem *const item = findItem(name);
        QVERIFY2(item, qPrintable(name));
        if (!item)
            continue;
        const QPointF origin = item->mapToItem(item->window()->contentItem(), QPointF{});
        verifyWholePhysicalCoordinate(origin.x(), name + QStringLiteral(" x"));
        verifyWholePhysicalCoordinate(origin.y(), name + QStringLiteral(" y"));
    }

    const QStringList optionTextLeafNames{
        QStringLiteral("themeFontRenderTypeTitle"),
        QStringLiteral("themeFontRenderTypeDescription"),
        QStringLiteral("themeMouseWheelTitle"),
        QStringLiteral("themeMouseWheelDescription"),
        QStringLiteral("themeIconSetTitle"),
        QStringLiteral("themeIconSetDescription"),
        QStringLiteral("themeIconSetComboText"),
        QStringLiteral("themeNeutralFileTextTitle"),
        QStringLiteral("themeNeutralFileTextDescription"),
        QStringLiteral("themeNeutralFileTextCheckBoxText"),
        QStringLiteral("themeSelectionBorderTitle"),
        QStringLiteral("themeSelectionBorderDescription"),
        QStringLiteral("themeSelectionBorderCheckBoxText"),
    };
    for (const QString &name : optionTextLeafNames) {
        QQuickItem *const item = findItem(name);
        QVERIFY2(item, qPrintable(name));
        if (!item)
            continue;

        const QPointF origin = item->mapToItem(item->window()->contentItem(), QPointF{});
        const QPointF xAxis = item->mapToItem(item->window()->contentItem(), QPointF(1.0, 0.0))
            - origin;
        const QPointF yAxis = item->mapToItem(item->window()->contentItem(), QPointF(0.0, 1.0))
            - origin;
        const QByteArray transformDetails = QStringLiteral(
            "%1 has a non-unit scene transform: x=(%2,%3), y=(%4,%5)")
                                                  .arg(name)
                                                  .arg(xAxis.x(), 0, 'f', 6)
                                                  .arg(xAxis.y(), 0, 'f', 6)
                                                  .arg(yAxis.x(), 0, 'f', 6)
                                                  .arg(yAxis.y(), 0, 'f', 6)
                                                  .toUtf8();
        QVERIFY2(qAbs(xAxis.x() - 1.0) < 0.001
                     && qAbs(xAxis.y()) < 0.001
                     && qAbs(yAxis.x()) < 0.001
                     && qAbs(yAxis.y() - 1.0) < 0.001,
                 transformDetails.constData());
        QCOMPARE(item->property("renderType").toInt(),
                 fixture.window->property("fontRenderType").toInt());
        QVERIFY(!item->property("text").toString().isEmpty());
    }

    QImage renderedDialog;
    QTRY_VERIFY_WITH_TIMEOUT(
        !(renderedDialog = guiDialog->grabWindow()).isNull(), 3000);
    const qreal renderedScaleX = qreal(renderedDialog.width())
        / dialogRoot->width();
    const qreal renderedScaleY = qreal(renderedDialog.height())
        / dialogRoot->height();
    const QColor captionColor = fixture.window->property("mutedText")
                                    .value<QColor>();
    const QColor captionBackground = fixture.window->property("dialogHeaderBg")
                                         .value<QColor>();
    const auto colorDistanceSquared = [](const QColor &left,
                                         const QColor &right) {
        const int red = left.red() - right.red();
        const int green = left.green() - right.green();
        const int blue = left.blue() - right.blue();
        return red * red + green * green + blue * blue;
    };
    for (const QString &name : {
             QStringLiteral("themeFontRenderTypeDescription"),
             QStringLiteral("themeMouseWheelDescription"),
             QStringLiteral("themeNeutralFileTextDescription"),
             QStringLiteral("themeSelectionBorderDescription"),
         }) {
        QQuickItem *const item = findItem(name);
        QVERIFY2(item, qPrintable(name));
        if (!item)
            continue;
        const QRectF sceneRect = item->mapRectToItem(item->window()->contentItem(),
                                                     item->boundingRect());
        const int left = qFloor(sceneRect.left() * renderedScaleX);
        const int top = qFloor(sceneRect.top() * renderedScaleY);
        const int right = qCeil(sceneRect.right() * renderedScaleX);
        const int bottom = qCeil(sceneRect.bottom() * renderedScaleY);
        const QRect pixelRect = QRect(QPoint(left, top),
                                      QPoint(right - 1, bottom - 1))
                                    .intersected(renderedDialog.rect());
        QVERIFY2(pixelRect.isValid(), qPrintable(name));

        int captionLikePixels = 0;
        for (int y = pixelRect.top(); y <= pixelRect.bottom(); ++y) {
            for (int x = pixelRect.left(); x <= pixelRect.right(); ++x) {
                const QColor pixel = renderedDialog.pixelColor(x, y);
                if (colorDistanceSquared(pixel, captionColor)
                    < colorDistanceSquared(pixel, captionBackground)) {
                    ++captionLikePixels;
                }
            }
        }
        const QByteArray renderDetails = QStringLiteral(
            "%1 produced only %2 caption-like pixels in the rendered frame")
                                              .arg(name)
                                              .arg(captionLikePixels)
                                              .toUtf8();
        QVERIFY2(captionLikePixels >= 12, renderDetails.constData());
    }

    const auto verifyLayoutRow = [&](QQuickItem *item, const QString &name) {
        QVERIFY2(item, qPrintable(name));
        if (!item)
            return;
        const QPointF origin = item->mapToItem(item->window()->contentItem(), QPointF{});
        verifyWholePhysicalCoordinate(origin.x(), name + QStringLiteral(" x"));
        verifyWholePhysicalCoordinate(origin.y(), name + QStringLiteral(" y"));
        verifyWholePhysicalCoordinate(item->height(),
                                      name + QStringLiteral(" height"));
    };
    const QStringList layoutRowNames{
        QStringLiteral("themeHueRow"),
        QStringLiteral("themeChromaRow"),
        QStringLiteral("themeLightnessRow"),
        QStringLiteral("themeAlphaRow"),
    };
    for (const QString &name : layoutRowNames)
        verifyLayoutRow(findItem(name), name);

    QQuickItem *const indicator = findItem(QStringLiteral("themeFontRenderTypeComboIndicator"));
    QVERIFY(indicator);
    const QUrl iconSource = indicator->property("rasterizedIconSource")
                                .toUrl();
    QVERIFY(iconSource.isValid());
    QCOMPARE(iconSource.fileName(), QStringLiteral("chevron-down.svg"));
    QCOMPARE(QUrlQuery(iconSource).queryItemValue(QStringLiteral("size")),
             QStringLiteral("14"));
    QCOMPARE(QUrlQuery(iconSource).queryItemValue(QStringLiteral("dpr")),
             QStringLiteral("1.75"));

    QQuickItem *const wheelIndicator = findItem(QStringLiteral("themeMouseWheelComboIndicator"));
    QVERIFY(wheelIndicator);
    const QUrl wheelIconSource = wheelIndicator->property(
        "rasterizedIconSource").toUrl();
    QVERIFY(wheelIconSource.isValid());
    QCOMPARE(wheelIconSource.fileName(), QStringLiteral("chevron-down.svg"));
    QCOMPARE(QUrlQuery(wheelIconSource).queryItemValue(
                 QStringLiteral("size")), QStringLiteral("14"));
    QCOMPARE(QUrlQuery(wheelIconSource).queryItemValue(
                 QStringLiteral("dpr")), QStringLiteral("1.75"));

    QObject *const popup = fixture.window->findChild<QObject *>(
        QStringLiteral("themeFontRenderTypeCombo"))
                               ->property("popup")
                               .value<QObject *>();
    QVERIFY(popup);
    QVERIFY(QMetaObject::invokeMethod(popup, "open"));
    QTRY_VERIFY_WITH_TIMEOUT(popup->property("visible").toBool(), 1000);

    QQuickItem *const popupBackground = findItem(QStringLiteral("themeFontRenderTypeComboPopupBackground"));
    QQuickItem *const popupList = findItem(QStringLiteral("themeFontRenderTypeComboPopupList"));
    QVERIFY(popupBackground);
    QVERIFY(popupList);
    verifyItem(popupBackground, QStringLiteral("themeFontRenderTypeComboPopupBackground"));
    verifyItem(popupList, QStringLiteral("themeFontRenderTypeComboPopupList"));
    verifyWholePhysicalCoordinate(
        popupList->property("contentHeight").toReal(),
        QStringLiteral("themeFontRenderTypeComboPopupList content height"));

    QVERIFY(QMetaObject::invokeMethod(popup, "close"));
    QTRY_VERIFY_WITH_TIMEOUT(!popup->property("visible").toBool(), 1000);
    guiDialog->hide();
    dialog->hide();
}

void F4QuickViewSurfaceTests::rendererChoicesUseProductOrderAndShortcuts()
{
    QuickViewFixture fixture(shellScene(), true);
    QVERIFY(fixture.window);
    auto *panel = fixture.item(QStringLiteral("filePanel-0"));
    QVERIFY(panel);

    const QVariantList choices = panel->property("rendererChoices").toList();
    QCOMPARE(choices.size(), 9);
    const QList<QPair<QString, QString>> expected{
        {QStringLiteral("Columns · 2"), QStringLiteral("Ctrl+1")},
        {QStringLiteral("Columns · 3"), QStringLiteral("Ctrl+2")},
        {QStringLiteral("Details"), QStringLiteral("Ctrl+3")},
        {QStringLiteral("Icons"), QStringLiteral("Ctrl+5")},
        {QStringLiteral("Grid"), QStringLiteral("Ctrl+6")},
        {QStringLiteral("Masonry"), QStringLiteral("Ctrl+7")},
    };
    for (qsizetype i = 0; i < expected.size(); ++i) {
        const QVariantMap choice = choices.at(i).toMap();
        QCOMPARE(choice.value(QStringLiteral("label")).toString(),
                 expected.at(i).first);
        QCOMPARE(choice.value(QStringLiteral("shortcut")).toString(),
                 expected.at(i).second);
    }
    QVERIFY(choices.at(6).toMap().value(QStringLiteral("heading")).toBool());
    const QVariantMap wide = choices.at(7).toMap();
    QCOMPARE(wide.value(QStringLiteral("label")).toString(),
             QStringLiteral("Wide panel"));
    QCOMPARE(wide.value(QStringLiteral("shortcut")).toString(),
             QStringLiteral("Ctrl+4"));
    const QVariantMap fileFieldColumns = choices.at(8).toMap();
    QCOMPARE(fileFieldColumns.value(QStringLiteral("label")).toString(),
             QStringLiteral("Columns…"));
    QCOMPARE(fileFieldColumns.value(QStringLiteral("mode")).toString(),
             QStringLiteral("file-field-columns"));
}

QString pixelCapturePath(QTemporaryDir *temporary, const QString &fileName)
{
    const QString requestedDirectory = qEnvironmentVariable(
        "F4_QT_PIXEL_CAPTURE_DIR").trimmed();
    if (requestedDirectory.isEmpty())
        return temporary->filePath(fileName);
    QDir().mkpath(requestedDirectory);
    return QDir(requestedDirectory).filePath(fileName);
}

void F4QuickViewSurfaceTests::rendererFileFieldChoiceLeavesStayOnPhysicalPixelGridAt175Percent()
{
    QuickViewFixture fixture(shellScene(), true);
    QVERIFY(fixture.window);
    if (qAbs(fixture.window->devicePixelRatio() - 1.75) >= 0.001)
        QSKIP("Run with QT_SCALE_FACTOR=1.75 for the renderer menu pixel-grid gate");

    QObject *const menu = fixture.window->findChild<QObject *>(
        QStringLiteral("panelRendererMenu-0"));
    QVERIFY(menu);
    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QQuickItem *fileFieldChoice = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (fileFieldChoice = visualItemWithObjectNamePrefix(
             fixture.window->contentItem(),
             QStringLiteral("panelRendererChoiceLabel-file-field-columns-0")))
            && fileFieldChoice->isVisible(), 3000);
    QTest::qWait(40);
    QCOMPARE(fileFieldChoice->property("text").toString(),
             QStringLiteral("Columns…"));

    auto verifyLeaf = [&](QQuickItem *leaf) {
        const QPointF origin = leaf->mapToItem(
            fixture.window->contentItem(), QPointF());
        const QPointF physical = origin * 1.75;
        const QString diagnostic = QStringLiteral("%1 origin=(%2,%3) size=(%4,%5)")
            .arg(leaf->objectName()).arg(physical.x()).arg(physical.y())
            .arg(leaf->width() * 1.75).arg(leaf->height() * 1.75);
        QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < .001
                     && qAbs(physical.y() - qRound64(physical.y())) < .001,
                 qPrintable(diagnostic));
        QVERIFY2(qAbs(leaf->width() * 1.75
                      - qRound64(leaf->width() * 1.75)) < .001
                     && qAbs(leaf->height() * 1.75
                             - qRound64(leaf->height() * 1.75)) < .001,
                 qPrintable(diagnostic));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1, 0))
                     - origin,
                 QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0, 1))
                     - origin,
                 QPointF(0, 1));
    };

    int textLeaves = 0;
    int imageLeaves = 0;
    QList<QQuickItem *> pending{fixture.window->contentItem()};
    while (!pending.isEmpty()) {
        QQuickItem *const item = pending.takeLast();
        pending.append(item->childItems());
        if (!item->isVisible())
            continue;
        const QString name = item->objectName();
        const bool textLeaf = name.startsWith(QStringLiteral("panelRendererHeading-"))
            || name.startsWith(QStringLiteral("panelRendererChoiceLabel-"))
            || name.startsWith(QStringLiteral("panelRendererChoiceShortcut-"))
            || name.startsWith(QStringLiteral("panelRendererZoomLabel-"))
            || name.startsWith(QStringLiteral("panelRendererZoomReset-"))
            || name.startsWith(QStringLiteral("panelRendererZoomValue-"));
        if (textLeaf) {
            verifyLeaf(item);
            ++textLeaves;
        }
        if (name.startsWith(QStringLiteral("panelRendererChoiceIcon-"))
            || name.startsWith(QStringLiteral("panelRendererChoiceCheck-"))) {
            verifyLeaf(item);
            ++imageLeaves;
        }
    }
    QVERIFY(textLeaves >= 18);
    QVERIFY(imageLeaves >= 8);

    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    QTemporaryDir captures;
    QVERIFY(captures.isValid());
    QVERIFY(capture.save(pixelCapturePath(
        &captures, QStringLiteral("renderer-file-fields-175.png"))));
    QVERIFY(QMetaObject::invokeMethod(menu, "close"));
}

void F4QuickViewSurfaceTests::fileFieldEditorsStayOnPhysicalPixelGridAt175Percent()
{
    F4IconSet icons(QStringLiteral("field-editor-icons"));
    QuickViewFixture fixture(shellScene(), true);
    QVERIFY(fixture.window);
    fixture.engine.addImageProvider(icons.providerId(), new F4IconProvider());
    fixture.window->setProperty("iconProvider", QVariant::fromValue(&icons));
    if (qAbs(fixture.window->devicePixelRatio() - 1.75) >= 0.001)
        QSKIP("Run with QT_SCALE_FACTOR=1.75 for the file-field pixel-grid gate");

    QQuickItem *const panelRoot = fixture.item("filePanel-0");
    QVERIFY(panelRoot);
    QVariantMap state = panelRoot->property("panel").toMap();
    state.remove("entries");
    state.remove("highlightStyles");
    state["kind"] = "filePanel";
    state["side"] = 0;
    state["metadataDeferred"] = true;
    state["metadataRevision"] = 1;
    const auto descriptor = [](const QString &id, const QString &title,
                               const QString &kind, const QString &format,
                               const QVariantList &operations) {
        return QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("title"), title},
            {QStringLiteral("kind"), kind},
            {QStringLiteral("format"), format},
            {QStringLiteral("operations"), operations},
        };
    };
    state["fileFieldDescriptors"] = QVariantList{
        descriptor("exif.exposure_time", "Exposure", "number", "exposure",
                   {"has", "missing", "eq", "lt", "le", "gt", "ge"}),
        descriptor("exif.iso", "ISO", "number", "integer",
                   {"has", "missing", "eq", "lt", "le", "gt", "ge"}),
        descriptor("exif.f_number", "Aperture", "number", "f_number",
                   {"has", "missing", "eq", "lt", "le", "gt", "ge"}),
        descriptor("exif.focal_length_35mm", "Focal length", "number", "millimeters",
                   {"has", "missing", "eq", "lt", "le", "gt", "ge"}),
        descriptor("exif.lens_focal_range", "Lens range", "range", "millimeter_range",
                   {"has", "missing", "eq", "contains"}),
        descriptor("exif.camera_model", "Camera", "string", "text",
                   {"has", "missing", "eq", "contains"}),
        descriptor("exif.lens_model", "Lens", "string", "text",
                   {"has", "missing", "eq", "contains"}),
    };
    state["galleryColumns"] = QVariantList{
        QVariantMap{{"id", "name"}, {"width", 48}, {"autoWidth", true}},
        QVariantMap{{"id", "size"}, {"width", 14}, {"autoWidth", true}},
        QVariantMap{{"id", "exif.iso"}, {"width", 12}},
    };
    QVariantList columnDescriptors = state["fileFieldDescriptors"].toList();
    for (const QString &id : {QStringLiteral("media.duration"), QStringLiteral("media.bitrate"),
                             QStringLiteral("media.format"), QStringLiteral("video.codec"),
                             QStringLiteral("video.bitrate"), QStringLiteral("video.resolution"),
                             QStringLiteral("video.frame_rate"), QStringLiteral("audio.codec"),
                             QStringLiteral("audio.bitrate")})
        columnDescriptors.append(descriptor(id, id, "string", "text", {"has", "missing"}));
    state["fileFieldDescriptors"] = columnDescriptors;
    state["fileFieldFilters"] = QVariantList{
        QVariantMap{{"fieldId", "exif.iso"}, {"operation", "eq"}, {"value", "800"}},
    };
    state["fileFieldPendingCount"] = 3;
    fixture.shell.deliverCompactPresentation({
        {"type", "scene_patch"}, {"side", 0}, {"panel", state}});

    QTemporaryDir captures;
    QVERIFY(captures.isValid());
    auto verifyPopup = [&](const QString &popupName, int minimumTextLeaves,
                           int minimumImageLeaves, const QString &captureName) {
        QObject *const popup = fixture.window->findChild<QObject *>(popupName);
        QVERIFY2(popup, qPrintable(popupName));
        QQuickItem *const content = qobject_cast<QQuickItem *>(
            popup->property("contentItem").value<QObject *>());
        QVERIFY2(content, qPrintable(popupName + QStringLiteral(" content")));
        QTRY_VERIFY_WITH_TIMEOUT(content->isVisible(), 3000);
        QTest::qWait(120); // Let the standard input focus and button colors settle.

        const qreal dpr = fixture.window->devicePixelRatio();
        int textLeaves = 0;
        int imageLeaves = 0;
        QList<QQuickItem *> pending{content};
        while (!pending.isEmpty()) {
            QQuickItem *const item = pending.takeLast();
            pending.append(item->childItems());
            if (!item->isVisible())
                continue;
            const bool textLeaf = item->inherits("QQuickText")
                || item->inherits("QQuickTextInput");
            const bool imageLeaf = item->inherits("QQuickImage");
            if (!textLeaf && !imageLeaf)
                continue;

            const QString name = item->objectName();
            QVERIFY2(!name.isEmpty(), qPrintable(
                popupName + QStringLiteral(" has an unnamed text/image leaf")));
            const QPointF origin = item->mapToItem(
                fixture.window->contentItem(), QPointF());
            const QPointF physical = origin * dpr;
            const QString diagnostic = QStringLiteral("%1 %2 origin=(%3,%4) size=(%5,%6)")
                .arg(popupName, name).arg(physical.x()).arg(physical.y())
                .arg(item->width() * dpr).arg(item->height() * dpr);
            QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < .001
                         && qAbs(physical.y() - qRound64(physical.y())) < .001,
                     qPrintable(diagnostic));
            QVERIFY2(qAbs(item->width() * dpr
                          - qRound64(item->width() * dpr)) < .001
                         && qAbs(item->height() * dpr
                                 - qRound64(item->height() * dpr)) < .001,
                     qPrintable(diagnostic));
            QVERIFY2(QLineF(item->mapToItem(fixture.window->contentItem(),
                                             QPointF(1, 0)) - origin,
                            QPointF(1, 0)).length() < .001,
                     qPrintable(diagnostic + QStringLiteral(" x transform")));
            QVERIFY2(QLineF(item->mapToItem(fixture.window->contentItem(),
                                             QPointF(0, 1)) - origin,
                            QPointF(0, 1)).length() < .001,
                     qPrintable(diagnostic + QStringLiteral(" y transform")));
            if (textLeaf)
                ++textLeaves;
            if (imageLeaf)
                ++imageLeaves;
        }
        QVERIFY2(textLeaves >= minimumTextLeaves, qPrintable(
            QStringLiteral("%1 has %2 text leaves").arg(popupName).arg(textLeaves)));
        QVERIFY2(imageLeaves >= minimumImageLeaves, qPrintable(
            QStringLiteral("%1 has %2 image leaves").arg(popupName).arg(imageLeaves)));
        const QImage capture = fixture.window->grabWindow();
        QVERIFY(!capture.isNull());
        QVERIFY(capture.save(pixelCapturePath(&captures, captureName)));
    };

    QVERIFY(QMetaObject::invokeMethod(panelRoot, "openFileFieldColumns"));
    verifyPopup(QStringLiteral("fileFieldColumnsPopup-0"), 10, 1,
                QStringLiteral("file-field-columns-175.png"));
    QObject *const columnsPopup = fixture.window->findChild<QObject *>(
        QStringLiteral("fileFieldColumnsPopup-0"));
    const auto verifyColumnsFooter = [&] {
        auto *dialog = visualItemWithObjectName(fixture.window->contentItem(), "fileFieldColumnsDialog-0");
        QVERIFY(dialog);
        QList<QRectF> buttons;
        for (const auto &action : {"Reset", "Ok", "Cancel", "Apply"}) {
            const auto name = QString("fileFieldColumns%1-0").arg(action);
            auto *button = visualItemWithObjectName(dialog, name);
            QVERIFY2(button && button->isVisible(), qPrintable(name));
            const auto bounds = button->mapRectToItem(dialog, button->boundingRect());
            QVERIFY2(dialog->boundingRect().contains(bounds), qPrintable(name));
            for (const auto &other : buttons)
                QVERIFY2(!other.intersects(bounds), qPrintable(name));
            buttons.append(bounds);
            verifyMenuLeaf(button, fixture.window);
            auto *label = visualItemWithObjectName(button, name + "Text");
            QVERIFY2(label && label->isVisible() && label->width() <= button->width(), qPrintable(name));
        }
    };
    verifyColumnsFooter();
    QTest::keyClick(fixture.window, Qt::Key_Escape);
    QTRY_VERIFY(!columnsPopup->property("opened").toBool());
    const QSize initialWindowSize = fixture.window->size();
    fixture.window->resize(initialWindowSize.width(), 360);
    QVERIFY(QMetaObject::invokeMethod(panelRoot, "openFileFieldColumns"));
    QQuickItem *const columnsViewport = visualItemWithObjectNamePrefix(
        fixture.window->contentItem(), QStringLiteral("fileFieldColumnsViewport-0"));
    QVERIFY(columnsViewport);
    QTRY_VERIFY(columnsViewport->property("contentHeight").toReal() > columnsViewport->height());
    QVERIFY(columnsViewport->clip());
    QTest::qWait(40);
    const qreal dpr = fixture.window->devicePixelRatio();
    const qreal scrollBottom = qRound64((columnsViewport->property("contentHeight").toReal()
        - columnsViewport->height()) * dpr) / dpr;
    columnsViewport->setProperty("contentY", scrollBottom);
    QTRY_COMPARE(columnsViewport->property("contentY").toReal(), scrollBottom);
    verifyPopup(QStringLiteral("fileFieldColumnsPopup-0"), 10, 1,
                QStringLiteral("file-field-columns-scrolled-175.png"));
    verifyColumnsFooter();
    QVERIFY(QMetaObject::invokeMethod(columnsPopup, "close"));
    fixture.window->resize(470, 450);
    QVERIFY(QMetaObject::invokeMethod(panelRoot, "openFileFieldColumns"));
    QTest::qWait(60);
    auto *switchPane = visualItemWithObjectName(fixture.window->contentItem(), "fileFieldColumnsSwitch-0");
    QVERIFY(switchPane && switchPane->isVisible());
    verifyPopup("fileFieldColumnsPopup-0", 10, 1, "file-field-columns-narrow-175.png");
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      switchPane->mapToScene(switchPane->boundingRect().center()).toPoint());
    verifyPopup("fileFieldColumnsPopup-0", 10, 5, "file-field-columns-arrange-175.png");
    verifyColumnsFooter();
    fixture.window->resize(344, 450);
    verifyPopup("fileFieldColumnsPopup-0", 11, 5, "file-field-columns-minimum-175.png");
    verifyColumnsFooter();
    QVERIFY(QMetaObject::invokeMethod(columnsPopup, "close"));
    fixture.window->resize(initialWindowSize);

    QVERIFY(QMetaObject::invokeMethod(panelRoot, "openFileFieldFilter"));
    verifyPopup(QStringLiteral("fileFieldFilterPopup-0"), 13, 5,
                QStringLiteral("file-field-filter-175.png"));
    QObject *const filterPopup = fixture.window->findChild<QObject *>(
        QStringLiteral("fileFieldFilterPopup-0"));
    auto *const window = fixture.window;
    const auto find = [window](const QString &name) {
        return visualItemWithObjectName(window->contentItem(), name);
    };
    auto *handle = find("dialogMoveHandle");
    QVERIFY(handle);
    auto *input = find("fileFieldFilterValue-0-0TextInput");
    QVERIFY(input);
    input->forceActiveFocus();
    QTest::keySequence(window, QKeySequence::SelectAll);
    QTest::keyClick(window, Qt::Key_A);
    auto *error = find("fileFieldFilterError-0-0");
    QVERIFY(error && error->isVisible());
    verifyPopup(QStringLiteral("fileFieldFilterPopup-0"), 14, 5,
                QStringLiteral("file-field-filter-invalid-175.png"));
    QTest::keyClick(window, Qt::Key_Backspace);
    auto *placeholder = find("fileFieldFilterValue-0-0Placeholder");
    QVERIFY(placeholder && placeholder->isVisible());
    verifyPopup(QStringLiteral("fileFieldFilterPopup-0"), 14, 5,
                QStringLiteral("file-field-filter-blank-175.png"));
    for (const char key : QByteArray("800"))
        QTest::keyClick(window, key);
    const auto start = handle->mapToScene(handle->boundingRect().center()).toPoint();
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(window, start + QPoint(33, 39));
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, start + QPoint(33, 39));
    auto *add = find("fileFieldFilterAdd-0");
    QVERIFY(add);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      add->mapToScene(add->boundingRect().center()).toPoint());
    QTRY_VERIFY(find("fileFieldFilterField-1-0"));
    verifyPopup(QStringLiteral("fileFieldFilterPopup-0"), 15, 8,
                QStringLiteral("file-field-filter-moved-175.png"));
    auto *comparison = find("fileFieldFilterOperation-0-0");
    QVERIFY(comparison);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      comparison->mapToScene(comparison->boundingRect().center()).toPoint());
    QTRY_VERIFY(find("semanticMenuPopup-fileFieldFilterOperation-0-0"));
    auto *expanded = find("semanticMenuPopup-fileFieldFilterOperation-0-0");
    QTRY_VERIFY(expanded->parentItem()->property("dropdownOpenSettled").toBool());
    auto *selected = find("semanticMenuItemText-fileFieldFilterOperation-0-0-2");
    auto *label = find("fileFieldFilterOperation-0-0Text");
    QVERIFY(selected && label);
    QVERIFY(QLineF(selected->mapToScene(QPointF()), label->mapToScene(QPointF())).length() * dpr < .001);
    QCOMPARE(selected->size(), label->size());
    auto *expandedArrow = find("semanticDropdownChevronUp-fileFieldFilterOperation-0-0");
    auto *collapsedArrow = find("fileFieldFilterOperation-0-0Indicator");
    QVERIFY(expandedArrow && collapsedArrow);
    verifyMenuLeaf(expandedArrow, window);
    QVERIFY(QLineF(expandedArrow->mapToScene(QPointF()), collapsedArrow->mapToScene(QPointF())).length()
            * dpr < .001);
    QVERIFY(expanded->mapToScene(QPointF()).y() < label->mapToScene(QPointF()).y());
    for (int i = 0; i < 7; ++i) {
        auto *leaf = find(QString("semanticMenuItemText-fileFieldFilterOperation-0-0-%1").arg(i));
        QVERIFY(leaf);
        verifyMenuLeaf(leaf, window);
    }
    verifyPopup(QStringLiteral("fileFieldFilterPopup-0"), 22, 8,
                QStringLiteral("file-field-filter-expanded-175.png"));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(40, 120));
    QTRY_VERIFY(!find("semanticMenuPopup-fileFieldFilterOperation-0-0"));
    QVERIFY(filterPopup->property("opened").toBool());
    window->resize(475, 355);
    for (int i = 0; i < 4; ++i) {
        QTest::qWait(40);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          add->mapToScene(add->boundingRect().center()).toPoint());
    }
    auto *viewport = find("fileFieldFilterViewport-0");
    QVERIFY(viewport && viewport->clip());
    QTRY_VERIFY(viewport->property("contentY").toReal() > 0);
    auto *last = find("fileFieldFilterOperation-5-0");
    QVERIFY(last);
    QTRY_VERIFY(last->mapToItem(viewport, QPointF(0, last->height())).y() <= viewport->height() + .001);
    verifyPopup(QStringLiteral("fileFieldFilterPopup-0"), 19, 15,
                QStringLiteral("file-field-filter-scrolled-175.png"));
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      last->mapToScene(last->boundingRect().center()).toPoint());
    QTRY_VERIFY(find("semanticMenuPopup-fileFieldFilterOperation-5-0"));
    auto *compactMenu = find("semanticMenuPopup-fileFieldFilterOperation-5-0");
    QTRY_VERIFY(compactMenu->parentItem()->property("dropdownOpenSettled").toBool());
    QVERIFY(compactMenu->mapToScene(QPointF()).y() >= window->property("menuTop").toReal());
    QVERIFY(compactMenu->mapToScene(QPointF(0, compactMenu->height())).y()
            <= window->property("menuBottom").toReal() + .001);
    auto *anchor = find("semanticMenuItem-fileFieldFilterOperation-5-0-0");
    QVERIFY(anchor);
    QVERIFY(QLineF(anchor->mapToScene(QPointF()), last->mapToScene(QPointF())).length() * dpr < .001);
    QVERIFY(window->grabWindow().save(pixelCapturePath(&captures, "file-field-filter-choices-175.png")));
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(!find("semanticMenuPopup-fileFieldFilterOperation-5-0"));
    QVERIFY(filterPopup->property("opened").toBool());
    auto *lastField = find("fileFieldFilterField-5-0");
    QVERIFY(lastField);
    const auto fieldCenter = lastField->mapToScene(lastField->boundingRect().center()).toPoint();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, fieldCenter);
    QTRY_VERIFY(find("semanticMenuPopup-fileFieldFilterField-5-0"));
    QTRY_VERIFY(find("semanticMenuPopup-fileFieldFilterField-5-0")->parentItem()
                    ->property("dropdownOpenSettled").toBool());
    QTest::keyClick(window, Qt::Key_End);
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_VERIFY(!find("semanticMenuPopup-fileFieldFilterField-5-0"));
    QCOMPARE(lastField->property("currentIndex").toInt(), columnDescriptors.size() - 1);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, fieldCenter);
    QTRY_VERIFY(find("semanticMenuPopup-fileFieldFilterField-5-0"));
    auto *longMenu = find("semanticMenuPopup-fileFieldFilterField-5-0");
    QTRY_VERIFY(longMenu->parentItem()->property("dropdownOpenSettled").toBool());
    QVERIFY(longMenu->mapToScene(QPointF()).y() >= window->property("menuTop").toReal() - .001);
    auto *lastChoice = find(QString("semanticMenuItem-fileFieldFilterField-5-0-%1")
                                .arg(columnDescriptors.size() - 1));
    QVERIFY(lastChoice);
    verifyMenuLeaf(lastChoice, window);
    QVERIFY(QLineF(lastChoice->mapToScene(QPointF()), lastField->mapToScene(QPointF())).length()
            * dpr < .001);
    QVERIFY(window->grabWindow().save(pixelCapturePath(&captures, "file-field-filter-long-175.png")));
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(!find("semanticMenuPopup-fileFieldFilterField-5-0"));
    QVERIFY(QMetaObject::invokeMethod(filterPopup, "close"));
}

void F4QuickViewSurfaceTests::externalDetailsHeaderResizesColumnsAt175Percent()
{
    QuickViewFixture fixture(shellScene(), true);
    QVERIFY(fixture.window);
    ZoinGallery::RuntimeOptions options;
    options.persistentCache = false;
    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine, options);
    auto *session = runtime->createExternalSession("external-header-resize");
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    fixture.gallery.showPanel(QUrl("qrc:/F4QtHost/qml/GalleryPanelHost.qml"), session);
    if (qAbs(fixture.window->devicePixelRatio() - 1.75) > .001)
        QSKIP("Run with QT_SCALE_FACTOR=1.75");
    QVariantMap state = fixture.item("filePanel-0")->property("panel").toMap();
    state.remove("entries");
    state.remove("highlightStyles");
    state["galleryLayoutMode"] = "details";
    state["galleryColumns"] = QVariantList{
        QVariantMap{{"id", "name"}, {"role", "name"}, {"title", "Name"}, {"width", 50}, {"autoWidth", true}},
        QVariantMap{{"id", "size"}, {"role", "size"}, {"title", "Size"}, {"width", 14}, {"autoWidth", true}},
        QVariantMap{{"id", "media.duration"}, {"role", "media.duration"}, {"title", "Duration"}, {"width", 12}, {"autoWidth", true}},
    };
    fixture.shell.deliverCompactPresentation({{"type", "scene_patch"}, {"side", 0}, {"panel", state}});
    auto *header = fixture.item("panelColumnHeader-0");
    QTRY_VERIFY(header->isVisible());
    QQuickItem *handle = nullptr;
    QTRY_VERIFY((handle = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "panelColumnResizeHandle-0-0")));
    QTest::qWait(50);
    auto *title = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "panelColumnHeaderText-0-0");
    QVERIFY(title);
    const qreal before = title->width();
    const QPoint start = handle->mapToItem(fixture.window->contentItem(), QPointF(handle->width()/2, handle->height()/2)).toPoint();
    fixture.shell.actions.clear();
    QSignalSpy resizeRequests(&fixture.gallery, &TestGallery::columnWidthsRequested);
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, start);
    for (int delta : {10, 20, 30})
        QTest::mouseMove(fixture.window, start + QPoint(delta, 0), 20);
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, start + QPoint(30, 0));
    QTRY_VERIFY(title->width() > before + 15);
    QTRY_COMPARE(resizeRequests.size(), 1);
    const QVariantList columns = resizeRequests.first().at(1).toList();
    QCOMPARE(columns.size(), 3);
    for (const auto &column : columns)
        QVERIFY(column.toMap().value("width").toDouble() > 0);
    QTest::qWait(40);
    for (int index = 0; index < 3; ++index) {
        auto *leaf = visualItemWithObjectNamePrefix(fixture.window->contentItem(), QStringLiteral("panelColumnHeaderText-%1-0").arg(index));
        QVERIFY(leaf);
        const QPointF origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
        const QPointF physical = origin * 1.75;
        QVERIFY2(qAbs(physical.x()-qRound64(physical.x())) < .001 && qAbs(physical.y()-qRound64(physical.y())) < .001, qPrintable(leaf->objectName()));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
    }
    QTemporaryDir captures;
    QVERIFY(captures.isValid());
    QVERIFY(fixture.window->grabWindow().save(pixelCapturePath(&captures, "external-columns-resized-175.png")));
}

void F4QuickViewSurfaceTests::detailsColumnsFollowLayoutAt175Percent()
{
    QuickViewFixture fixture(shellScene(), true);
    auto *window = fixture.window;
    QVERIFY(window);
    if (qAbs(window->devicePixelRatio() - 1.75) > .001)
        QSKIP("Run with QT_SCALE_FACTOR=1.75");
    window->resize(1624, 540);
    ZoinGallery::RuntimeOptions options;
    options.persistentCache = false;
    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine, options);
    auto *session = runtime->createExternalSession("details-layout");
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    QVERIFY(session->applyExternalCatalog({QVariantMap{
        {"entryId", "a"}, {"name", "project.txt"}, {"index", 0}, {"sizeText", "123"},
        {"displayBaseName", "project"}, {"displayExtension", "txt"},
        {"mtime", "2026-01-02 18:30"}, {"mode", "RA"},
        {"displayFields", QVariantMap{{"exif.iso", 400}}}
    }}, 1));
    QVERIFY(session->applyExternalState("a", 0, {}, 1));
    fixture.gallery.showPanel(QUrl("qrc:/F4QtHost/qml/GalleryPanelHost.qml"), session);
    auto *panel = fixture.item("filePanel-0");
    QVERIFY(panel);
    auto state = panel->property("panel").toMap();
    state.remove("entries");
    state.remove("highlightStyles");
    state["galleryLayoutMode"] = "details";
    const auto publish = [&](const QStringList &order) {
        QVariantList columns;
        for (const auto &id : order)
            columns.append(QVariantMap{{"id", id}, {"role", id}, {"title", id},
                {"alignment", id == "size" ? "right" : "left"},
                {"width", id == "name" ? 30 : id == "modified" ? 22 : 12},
                {"autoWidth", true}});
        state["galleryColumns"] = columns;
        fixture.shell.deliverCompactPresentation({{"type", "scene_patch"}, {"side", 0}, {"panel", state}});
        QTest::qWait(100);
    };
    const auto find = [panel](const QString &name) { return visualItemWithObjectName(panel, name); };
    publish({"size", "modified", "name", "extension", "attributes", "exif.iso"});
    QTRY_VERIFY(find("galleryBaseName-0"));
    const QStringList leaves{"gallerySize-0", "galleryFileField-modified-0", "galleryBaseName-0",
                             "galleryFileField-extension-0", "galleryFileField-attributes-0", "galleryFileField-exif.iso-0"};
    const QStringList values{"123", "2026-01-02 18:30", "project", "txt", "RA", "400"};
    auto *slot = find("galleryDetailsIconSlot-0");
    QVERIFY(slot && slot->width() > 0);
    QTRY_VERIFY(find("galleryFallbackIcon-0"));
    verifyMenuLeaf(find("galleryFallbackIcon-0"), window);
    for (int i = 0; i < leaves.size(); ++i) {
        auto *leaf = find(leaves.at(i));
        auto *header = find(QStringLiteral("panelColumnHeaderText-%1-0").arg(i));
        QVERIFY2(leaf && header && leaf->isVisible(), qPrintable(leaves.at(i)));
        verifyMenuLeaf(leaf, window);
        verifyMenuLeaf(header, window);
        QCOMPARE(leaf->property("text").toString(), values.at(i));
        auto *cell = header->parentItem();
        const qreal left = leaf->mapToItem(cell, QPointF()).x();
        QVERIFY2(left >= -0.01 && left + leaf->width() <= cell->width() + .01, qPrintable(leaves.at(i)));
        if (i == 2) {
            verifyMenuLeaf(slot, window);
            QVERIFY(slot->mapToItem(cell, QPointF()).x() >= 0);
            QVERIFY(slot->mapToItem(cell, QPointF()).x() + slot->width() <= left);
        }
    }
    QTemporaryDir captures;
    QVERIFY(window->grabWindow().save(pixelCapturePath(&captures, "details-order-175.png")));
    publish({"attributes"});
    QTRY_VERIFY(find("galleryFileField-attributes-0"));
    QVERIFY(!find("galleryBaseName-0")->isVisible());
    QVERIFY(!find("gallerySize-0")->isVisible());
    QCOMPARE(find("galleryDetailsIconSlot-0")->width(), 0);
    QVERIFY(!find("galleryFallbackIcon-0"));
    verifyMenuLeaf(find("galleryFileField-attributes-0"), window);
    publish({"name", "size"});
    QTRY_VERIFY(find("galleryBaseName-0")->isVisible());
    QVERIFY(find("gallerySize-0")->isVisible());
    QVERIFY(find("galleryDetailsIconSlot-0")->width() > 0);
    QVERIFY(!find("galleryFileField-attributes-0"));
}

void F4QuickViewSurfaceTests::unchangedPanelDescriptorsDoNotRepublishNativePanels()
{
    auto scene = shellScene({}, 0);
    QuickViewFixture fixture(scene, true);
    QVERIFY(fixture.window);
    auto *left = fixture.item("filePanel-0");
    auto *right = fixture.item("filePanel-1");
    QVERIFY(left && right);
    QTest::qWait(50);
    QSignalSpy leftChanges(left, SIGNAL(panelChanged()));
    QSignalSpy rightChanges(right, SIGNAL(panelChanged()));
    QVERIFY(leftChanges.isValid() && rightChanges.isValid());

    auto shell = scene.value("shell").toMap();
    shell["terminal"] = QVariantMap{{"visible", false}, {"title", "updated terminal"}};
    scene["shell"] = shell;
    fixture.shell.setScene(scene);
    QTest::qWait(20);
    QCOMPARE(leftChanges.size(), 0);
    QCOMPARE(rightChanges.size(), 0);

    auto panel = shell.value("panels").toList().first().toMap();
    panel.remove("entries");
    panel.remove("highlightStyles");
    panel["path"] = "android://V2454A/sdcard";
    const QVariantMap patch{{"side", 0}, {"panel", panel}};
    fixture.shell.deliverCompactPresentation(patch);
    QTRY_COMPARE(leftChanges.size(), 1);
    QCOMPARE(rightChanges.size(), 0);
    fixture.shell.deliverCompactPresentation(patch);
    QTest::qWait(20);
    QCOMPARE(leftChanges.size(), 1);
    QCOMPARE(rightChanges.size(), 0);

    // A later shell publication carries the already accepted descriptor.
    auto panels = shell.value("panels").toList();
    panels[0] = panel;
    shell["panels"] = panels;
    shell["terminal"] = QVariantMap{{"visible", false}, {"title", "next terminal"}};
    scene["shell"] = shell;
    fixture.shell.setScene(scene);
    QTest::qWait(20);
    QCOMPARE(leftChanges.size(), 1);
    QCOMPARE(rightChanges.size(), 0);
    QCOMPARE(left->property("panel").toMap().value("path").toString(),
             QStringLiteral("android://V2454A/sdcard"));
}

void F4QuickViewSurfaceTests::activationRefreshPreservesNativeControlFocus()
{
    const auto scene = shellScene({}, 0);
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    auto *path = fixture.item("panelPathTitle-0");
    QVERIFY(path);
    QQuickWindow other;
    other.resize(100, 100);
    other.show();
    other.requestActivate();
    QTRY_VERIFY(!fixture.window->isActive());
    fixture.window->requestActivate();
    QTRY_VERIFY(fixture.window->isActive());
    const QPoint pathPoint = path->mapToScene(QPointF(path->width()-4, path->height()/2)).toPoint();
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, pathPoint);
    QVERIFY(path->property("editMode").toBool());
    // Application activation causes a backend shell refresh after the first
    // press has already focused the native editor.
    auto refreshedScene = scene;
    auto refreshedShell = refreshedScene["shell"].toMap();
    auto refreshedPanels = refreshedShell["panels"].toList();
    auto refreshedLeft = refreshedPanels[0].toMap();
    refreshedLeft["loading"] = true;
    refreshedPanels[0] = refreshedLeft;
    refreshedShell["panels"] = refreshedPanels;
    refreshedScene["shell"] = refreshedShell;
    QSignalSpy refreshes(fixture.shell.surfaceRegistry(), &SurfaceRegistry::shellChanged);
    fixture.shell.setScene(refreshedScene);
    QCOMPARE(refreshes.size(), 1);
    QTest::qWait(60);
    QVERIFY(path->property("editMode").toBool());
    auto *field = visualItemWithObjectNamePrefix(path, "pathField");
    QVERIFY(field);
    QVERIFY(field->hasActiveFocus());
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, pathPoint);
    QTest::keyClick(fixture.window, Qt::Key_X);
    QCOMPARE(field->property("text").toString(), QStringLiteral("x"));
    QTest::keyClick(fixture.window, Qt::Key_Escape);
    QVERIFY(!path->property("editMode").toBool());

    // The loading indicator narrows the path editor after the refresh.
    const QPoint refreshedPathPoint = path->mapToScene(
        QPointF(path->width()-4, path->height()/2)).toPoint();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, refreshedPathPoint);
    QVERIFY(path->property("editMode").toBool());
    fixture.shell.setCommandMenus({QVariantMap{
        {"id", "activation-focus-menu"}, {"kind", "menu"}, {"role", "vmenu"},
        {"x", 5}, {"y", 4}, {"w", 30}, {"h", 6}, {"viewHeight", 3},
        {"items", QVariantList{QVariantMap{{"index", 0}, {"text", "Menu item"}}}},
    }});
    QTRY_VERIFY(fixture.item("vtuiGrid")->hasActiveFocus());
    QVERIFY(!field->hasActiveFocus());
    fixture.shell.setCommandMenus({});

    other.requestActivate();
    QTRY_VERIFY(!fixture.window->isActive());
    fixture.window->requestActivate();
    QTRY_VERIFY(fixture.window->isActive());
    auto *close = fixture.item("closeButton");
    QVERIFY(close);
    if (fixture.window->property("useMacNativeTitleBar").toBool()) {
        // Native traffic lights replace the QML system-button row on macOS.
        // This fixture tests QML focus retention, so expose that row locally
        // after verifying the production native-titlebar visibility contract.
        QVERIFY(!close->isVisible());
        close->parentItem()->setVisible(true);
        close->parentItem()->setZ(100);
    }
    QVERIFY(close->isVisible());
    // macOS defaults buttons to tab-only focus. This regression deliberately
    // gives a native control click focus, then verifies refresh preserves it.
    close->setProperty("focusPolicy", Qt::StrongFocus);
    QTest::qWait(60); // Allow the newly exposed Row to lay out its buttons.
    const QPoint closePoint = close->mapToScene(QPointF(close->width()/2, close->height()/2)).toPoint();
    moveNativePointer(fixture.window, closePoint);
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, closePoint);
    QVERIFY(close->property("pressed").toBool());
    QVERIFY(close->hasActiveFocus());
    fixture.shell.setScene(scene);
    QTest::qWait(60);
    QVERIFY(close->property("pressed").toBool());
    QVERIFY(close->hasActiveFocus());
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, closePoint);
    QTRY_COMPARE(fixture.shell.quitRequests, 1);
}

void F4QuickViewSurfaceTests::coverUncoverPreservesFilePanelAndRendererObjects()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    auto *panel = fixture.item(QStringLiteral("filePanel-0"));
    auto *loader = fixture.item(QStringLiteral("galleryPanelContent-0"));
    auto *failure = fixture.item(QStringLiteral("panelRendererFailure-0"));
    QVERIFY(panel);
    QVERIFY(loader);
    QVERIFY(failure);
    QVERIFY(failure->isVisible());

    auto *const persistentPair = fixture.item(QStringLiteral("persistentPanelPair"));
    QVERIFY(persistentPair);
    // Optional native surfaces are created lazily.  The normal two-panel
    // startup must not pay for two hidden Quick View object trees.
    QVERIFY(!fixture.item(QStringLiteral("quickViewPanel-0")));

    fixture.shell.setScene(shellScene(
        QVariantList{quickView(0, false, QStringLiteral("file-A"), 0, 20, 1)}));
    QQuickItem *persistentQuick = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (persistentQuick = fixture.item(QStringLiteral("quickViewPanel-0"))),
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(persistentQuick->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!panel->isVisible(), 3000);
    QCOMPARE(fixture.item(QStringLiteral("galleryPanelContent-0")), loader);
    QCOMPARE(fixture.item(QStringLiteral("panelRendererFailure-0")), failure);
    QCOMPARE(fixture.item(QStringLiteral("persistentPanelPair")), persistentPair);

    QVariant fallback;
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "needsFallbackGrid",
                                      Q_RETURN_ARG(QVariant, fallback)));
    QVERIFY(!fallback.toBool());

    fixture.shell.setScene(shellScene());
    QTRY_VERIFY_WITH_TIMEOUT(!persistentQuick->isVisible(), 3000);
    QCOMPARE(fixture.item(QStringLiteral("quickViewPanel-0")), persistentQuick);
    QTRY_VERIFY_WITH_TIMEOUT(panel->isVisible(), 3000);
    QCOMPARE(fixture.item(QStringLiteral("galleryPanelContent-0")), loader);
    QCOMPARE(fixture.item(QStringLiteral("panelRendererFailure-0")), failure);
    QVERIFY(failure->isVisible());
}

void F4QuickViewSurfaceTests::compactActivationPreservesPanelObjectsAndRebindsOnlyFocus()
{
    QuickViewFixture fixture(shellScene({}, 1), true);
    QVERIFY(fixture.window);

    QQuickItem *const leftPanel = fixture.item(QStringLiteral("filePanel-0"));
    QQuickItem *const rightPanel = fixture.item(QStringLiteral("filePanel-1"));
    QQuickItem *const leftLoader = fixture.item(
        QStringLiteral("galleryPanelContent-0"));
    QQuickItem *const rightLoader = fixture.item(
        QStringLiteral("galleryPanelContent-1"));
    QVERIFY(leftPanel);
    QVERIFY(rightPanel);
    QVERIFY(leftLoader);
    QVERIFY(rightLoader);
    QTRY_VERIFY_WITH_TIMEOUT(leftLoader->property("item").value<QObject *>(),
                             3000);
    QTRY_VERIFY_WITH_TIMEOUT(rightLoader->property("item").value<QObject *>(),
                             3000);
    QObject *const leftHost = leftLoader->property("item").value<QObject *>();
    QObject *const rightHost = rightLoader->property("item").value<QObject *>();
    QVERIFY(!leftHost->property("panelActive").toBool());
    QVERIFY(rightHost->property("panelActive").toBool());

    QSignalSpy sceneChanged(&fixture.shell, &TestShell::sceneChanged);
    fixture.shell.activatePanel(0, 1);

    QTRY_VERIFY_WITH_TIMEOUT(leftHost->property("panelActive").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!rightHost->property("panelActive").toBool(),
                             3000);
    QTRY_VERIFY_WITH_TIMEOUT(leftHost->property("activeFocus").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!rightHost->property("activeFocus").toBool(),
                             3000);
    QCOMPARE(sceneChanged.size(), 0);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-0")), leftPanel);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-1")), rightPanel);
    QCOMPARE(leftLoader->property("item").value<QObject *>(), leftHost);
    QCOMPARE(rightLoader->property("item").value<QObject *>(), rightHost);
}

void F4QuickViewSurfaceTests::pointerActivationPreviewHandsOffBothPanelCursors()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);

    QQuickItem *const leftLoader = fixture.item(
        QStringLiteral("galleryPanelContent-0"));
    QQuickItem *const rightLoader = fixture.item(
        QStringLiteral("galleryPanelContent-1"));
    QVERIFY(leftLoader);
    QVERIFY(rightLoader);
    QTRY_VERIFY_WITH_TIMEOUT(leftLoader->property("item").value<QObject *>(),
                             3000);
    QTRY_VERIFY_WITH_TIMEOUT(rightLoader->property("item").value<QObject *>(),
                             3000);
    QObject *const leftHost = leftLoader->property("item").value<QObject *>();
    QObject *const rightHost = rightLoader->property("item").value<QObject *>();
    QVERIFY(leftHost->property("panelActive").toBool());
    QVERIFY(leftHost->property("showCursor").toBool());
    QVERIFY(!rightHost->property("panelActive").toBool());
    QVERIFY(!rightHost->property("showCursor").toBool());
    QCOMPARE(fixture.window->property(
                 "pointerPanelActivationOverride").toInt(), -1);

    // This signal is emitted inside the inactive panel's mouse-down stack.
    // Both cursor bindings must flip before it returns; waiting for another
    // event-loop turn would allow one frame containing two cursors.
    QVERIFY(QMetaObject::invokeMethod(rightHost,
                                      "beginPointerActivationPreview"));
    QCOMPARE(fixture.window->property(
                 "pointerPanelActivationOverride").toInt(), 1);
    QVERIFY(!leftHost->property("panelActive").toBool());
    QVERIFY(!leftHost->property("showCursor").toBool());
    QVERIFY(rightHost->property("panelActive").toBool());
    QVERIFY(rightHost->property("showCursor").toBool());
    QCOMPARE(fixture.shell.actions.size(), 0);

    // Authoritative compact activation replaces the preview atomically: the
    // override disappears without momentarily restoring the former cursor.
    fixture.shell.activatePanel(1, 1);
    QCOMPARE(fixture.window->property(
                 "pointerPanelActivationOverride").toInt(), -1);
    QVERIFY(!leftHost->property("showCursor").toBool());
    QVERIFY(rightHost->property("showCursor").toBool());
    QCOMPARE(fixture.shell.actions.size(), 0);
}

void F4QuickViewSurfaceTests::compactCatalogUpdatesOnlyChangedPanelPresentation()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);

    QQuickItem *const leftPanel = fixture.item(QStringLiteral("filePanel-0"));
    QQuickItem *const rightPanel = fixture.item(QStringLiteral("filePanel-1"));
    QQuickItem *const pathTitle = fixture.item(
        QStringLiteral("panelPathTitle-0"));
    QQuickItem *const columnHeader = fixture.item(
        QStringLiteral("panelColumnHeader-0"));
    QQuickItem *const leftLoader = fixture.item(
        QStringLiteral("galleryPanelContent-0"));
    QQuickItem *const rightLoader = fixture.item(
        QStringLiteral("galleryPanelContent-1"));
    QVERIFY(leftPanel);
    QVERIFY(rightPanel);
    QVERIFY(pathTitle);
    QVERIFY(columnHeader);
    QVERIFY(leftLoader);
    QVERIFY(rightLoader);
    QTRY_VERIFY_WITH_TIMEOUT(leftLoader->property("item").value<QObject *>(),
                             3000);
    QTRY_VERIFY_WITH_TIMEOUT(rightLoader->property("item").value<QObject *>(),
                             3000);
    QObject *const leftHost = leftLoader->property("item").value<QObject *>();
    QObject *const rightHost = rightLoader->property("item").value<QObject *>();
    const QVariantMap initialRightPanel =
        rightPanel->property("panel").toMap();
    QSignalSpy sceneChanged(&fixture.shell, &TestShell::sceneChanged);
    QSignalSpy leftPanelChanged(leftPanel, SIGNAL(panelChanged()));
    QSignalSpy rightPanelChanged(rightPanel, SIGNAL(panelChanged()));
    QVERIFY(!columnHeader->isVisible());

    QVariantMap projectedPanel = panel(0, true);
    projectedPanel.remove(QStringLiteral("entries"));
    projectedPanel.remove(QStringLiteral("highlightStyles"));
    projectedPanel.insert(QStringLiteral("path"), QStringLiteral("D:/next"));
    projectedPanel.insert(QStringLiteral("title"), QStringLiteral("D:/next"));
    projectedPanel.insert(QStringLiteral("loading"), true);
    projectedPanel.insert(QStringLiteral("catalogRevision"), qulonglong(9));
    projectedPanel.insert(QStringLiteral("cursor"), 3);
    projectedPanel.insert(QStringLiteral("cursorEntryId"),
                          QStringLiteral("entry-next"));
    projectedPanel.insert(QStringLiteral("galleryLayoutMode"),
                          QStringLiteral("details"));
    projectedPanel.insert(QStringLiteral("galleryColumnCount"), 3);
    projectedPanel.insert(QStringLiteral("galleryDensity"), 28);
    projectedPanel.insert(QStringLiteral("galleryColumns"), QVariantList{
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("name")},
            {QStringLiteral("role"), QStringLiteral("name")},
            {QStringLiteral("title"), QStringLiteral("Name")},
            {QStringLiteral("width"), 50},
        },
        QVariantMap{
            {QStringLiteral("id"), QStringLiteral("size")},
            {QStringLiteral("role"), QStringLiteral("size")},
            {QStringLiteral("title"), QStringLiteral("Size")},
            {QStringLiteral("width"), 14},
        },
    });
    projectedPanel.insert(QStringLiteral("sortModeName"),
                          QStringLiteral("size"));
    projectedPanel.insert(QStringLiteral("sortReverse"), true);
    projectedPanel.insert(QStringLiteral("fastFind"), true);
    projectedPanel.insert(QStringLiteral("fastFindText"),
                          QStringLiteral("next"));
    projectedPanel.insert(QStringLiteral("selectedCount"), 2);
    projectedPanel.insert(QStringLiteral("totalCount"), 9);
    const QVariantMap compactTabs = {
        {QStringLiteral("visible"), true},
        {QStringLiteral("tabs"), QVariantList{}},
        {QStringLiteral("activeText"), QStringLiteral("D:/next")},
    };

    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("panel_catalog")},
        {QStringLiteral("activePanel"), 0},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), projectedPanel},
        {QStringLiteral("workspaceTabs"), compactTabs},
    });

    // Renderer state and its external header must commit in the same event-loop
    // turn. A deferred renderer update leaves a visible mixed old/new frame.
    QCOMPARE(leftHost->property("appliedPresentationMode").toString(),
             QStringLiteral("details"));
    QVERIFY(columnHeader->isVisible());
    QVERIFY(columnHeader->height() > 0.0);

    QTRY_COMPARE_WITH_TIMEOUT(
        leftPanel->property("panel").toMap().value(
            QStringLiteral("path")).toString(),
        QStringLiteral("D:/next"), 3000);
    QCOMPARE(pathTitle->property("text").toString(),
             QStringLiteral("D:/next"));
    QCOMPARE(leftPanel->property("backendLoading").toBool(), true);
    QCOMPARE(leftHost->property("panel").toMap(), projectedPanel);
    QCOMPARE(leftHost->property("fastFindActive").toBool(), true);
    QCOMPARE(fixture.window->property("workspaceTabs").toMap(), compactTabs);
    QCOMPARE(fixture.window->property(
                 "leftPanelPresentationOverride").toMap(), projectedPanel);
    QVERIFY(!fixture.window->property(
                 "leftPanelPresentationOverride").toMap().contains(
                     QStringLiteral("entries")));
    QCOMPARE(sceneChanged.size(), 0);
    QCOMPARE(leftPanelChanged.size(), 1);
    QCOMPARE(rightPanelChanged.size(), 0);
    QCOMPARE(rightPanel->property("panel").toMap(), initialRightPanel);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-0")), leftPanel);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-1")), rightPanel);
    QCOMPARE(leftLoader->property("item").value<QObject *>(), leftHost);
    QCOMPARE(rightLoader->property("item").value<QObject *>(), rightHost);

    const QVariantMap layoutState = {
        {QStringLiteral("id"), projectedPanel.value(QStringLiteral("id"))},
        {QStringLiteral("kind"), QStringLiteral("filePanel")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("catalogRevision"), qulonglong(9)},
        {QStringLiteral("metadataDeferred"), true},
        {QStringLiteral("metadataRevision"), qulonglong(3)},
        {QStringLiteral("galleryLayoutMode"), QStringLiteral("icons")},
        {QStringLiteral("galleryColumnCount"), 3},
        {QStringLiteral("galleryDensity"), 64},
        {QStringLiteral("galleryLayoutRevision"), qulonglong(2)},
        {QStringLiteral("galleryColumns"),
         projectedPanel.value(QStringLiteral("galleryColumns"))},
        {QStringLiteral("separateFileExtensions"), true},
    };
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panelLayoutState"), layoutState},
    });

    // A renderer-only update must become visible in the same event-loop turn
    // without replacing the panel map that feeds path, footer, search and
    // selection bindings.
    QCOMPARE(leftHost->property("appliedPresentationMode").toString(),
             QStringLiteral("icons"));
    QVERIFY(!columnHeader->isVisible());
    QCOMPARE(leftHost->property("layoutState").toMap(), layoutState);
    QCOMPARE(leftHost->property("panel").toMap(), projectedPanel);
    QCOMPARE(leftPanel->property("panel").toMap(), projectedPanel);
    QCOMPARE(fixture.window->property(
                 "leftPanelPresentationOverride").toMap(), projectedPanel);
    QCOMPARE(fixture.window->property(
                 "leftPanelLayoutStateOverride").toMap(), layoutState);
    QCOMPARE(leftPanelChanged.size(), 1);
    QCOMPARE(rightPanelChanged.size(), 0);
    QCOMPARE(sceneChanged.size(), 0);

    QVariantMap densityDelta = {
        {QStringLiteral("id"), projectedPanel.value(QStringLiteral("id"))},
        {QStringLiteral("kind"), QStringLiteral("filePanel")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("catalogRevision"), qulonglong(9)},
        {QStringLiteral("metadataDeferred"), true},
        {QStringLiteral("metadataRevision"), qulonglong(3)},
        {QStringLiteral("galleryDensity"), 72},
        {QStringLiteral("galleryLayoutRevision"), qulonglong(3)},
    };
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("scene_patch")},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panelLayoutState"), densityDelta},
    });
    QVariantMap mergedLayoutState = layoutState;
    mergedLayoutState.insert(QStringLiteral("galleryDensity"), 72);
    mergedLayoutState.insert(QStringLiteral("galleryLayoutRevision"),
                             qulonglong(3));
    QCOMPARE(leftHost->property("appliedPresentationMode").toString(),
             QStringLiteral("icons"));
    QCOMPARE(leftHost->property("layoutState").toMap(), mergedLayoutState);
    QCOMPARE(fixture.window->property(
                 "leftPanelLayoutStateOverride").toMap(), mergedLayoutState);
    QCOMPARE(leftPanelChanged.size(), 1);
    QCOMPARE(rightPanelChanged.size(), 0);
    QCOMPARE(sceneChanged.size(), 0);

    // The full protocol signal remains available to native C++ consumers,
    // but QML must never inspect its catalog payload or use it as chrome.
    QVariantMap ignoredPanel = projectedPanel;
    ignoredPanel.insert(QStringLiteral("path"),
                        QStringLiteral("D:/raw-message-ignored"));
    fixture.shell.deliverMessage({
        {QStringLiteral("type"), QStringLiteral("panel_catalog")},
        {QStringLiteral("activePanel"), 0},
        {QStringLiteral("side"), 0},
        {QStringLiteral("panel"), ignoredPanel},
        {QStringLiteral("workspaceTabs"), QVariantMap{
             {QStringLiteral("activeText"),
              QStringLiteral("raw-message-ignored")},
         }},
    });
    QCoreApplication::processEvents();
    QCOMPARE(pathTitle->property("text").toString(),
             QStringLiteral("D:/next"));
    QCOMPARE(fixture.window->property("workspaceTabs").toMap(), compactTabs);
    QCOMPARE(leftPanelChanged.size(), 1);
    QCOMPARE(rightPanelChanged.size(), 0);

    // A complete authoritative scene clears both current-only projections.
    QVariantMap authoritativeScene = shellScene({}, 0);
    QVariantMap authoritativeShell = authoritativeScene.value(
        QStringLiteral("shell")).toMap();
    QVariantList authoritativePanels = authoritativeShell.value(
        QStringLiteral("panels")).toList();
    QVariantMap authoritativeLeft = authoritativePanels.at(0).toMap();
    authoritativeLeft.insert(QStringLiteral("path"),
                             QStringLiteral("D:/authoritative"));
    authoritativeLeft.insert(QStringLiteral("title"),
                             QStringLiteral("D:/authoritative"));
    authoritativePanels[0] = authoritativeLeft;
    authoritativeShell.insert(QStringLiteral("panels"),
                              authoritativePanels);
    authoritativeScene.insert(QStringLiteral("shell"), authoritativeShell);
    fixture.shell.setScene(authoritativeScene);
    QTRY_COMPARE_WITH_TIMEOUT(pathTitle->property("text").toString(),
                              QStringLiteral("D:/authoritative"), 3000);
    QVERIFY(fixture.window->property(
                "leftPanelPresentationOverride").isNull());
    QVERIFY(fixture.window->property(
                "rightPanelPresentationOverride").isNull());
    QVERIFY(fixture.window->property(
                "leftPanelLayoutStateOverride").isNull());
    QVERIFY(fixture.window->property(
                "rightPanelLayoutStateOverride").isNull());
    QCOMPARE(fixture.item(QStringLiteral("filePanel-0")), leftPanel);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-1")), rightPanel);
    QCOMPARE(leftLoader->property("item").value<QObject *>(), leftHost);
    QCOMPARE(rightLoader->property("item").value<QObject *>(), rightHost);
}

void F4QuickViewSurfaceTests::panelPathBarsToggleWithoutLosingContent()
{
    QVariantMap scene = shellScene();
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    QQuickItem *headers[2];
    QQuickItem *contents[2];
    qreal initialY[2], initialHeight[2];
    for (int side=0; side<2; ++side) {
        headers[side] = fixture.item(QString("panelHeader-%1").arg(side));
        contents[side] = fixture.item(QString("galleryPanelContent-%1").arg(side));
        QVERIFY(headers[side]);
        QVERIFY(contents[side]);
        initialY[side] = contents[side]->y();
        initialHeight[side] = contents[side]->height();
    }
    // Covering the file panel should not resize the gallery twice. Its
    // viewport stays put even while Qt propagates the parent's visibility.
    QSignalSpy resizes(contents[0], &QQuickItem::heightChanged);
    fixture.shell.setScene(shellScene({quickTextView("cover")}));
    QTRY_VERIFY(!contents[0]->isVisible());
    QCOMPARE(contents[0]->height(), initialHeight[0]);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(contents[0]->isVisible());
    QCOMPARE(resizes.size(), 0);
    if (qAbs(fixture.window->devicePixelRatio() - 1.75) < .001) {
        QTest::qWait(50);
        const auto frame = fixture.window->grabWindow();
        QVERIFY(!frame.isNull());
        for (auto *item : {headers[0], contents[0]})
            verifyMenuLeaf(item, fixture.window);
        const auto dpr = fixture.window->devicePixelRatio();
        const auto capture = qEnvironmentVariable("ZOIN_PIXEL_CAPTURE_DIR");
        if (!capture.isEmpty())
            QVERIFY(frame.copy(QRect((headers[0]->mapToScene(QPointF()) * dpr).toPoint(),
                                     (headers[0]->size() * dpr).toSize()))
                    .save(capture + "/quick-view-restored-header.png"));
        for (const auto &name : {"panelSortLabel-0", "panelSortDirectionIcon-0",
                                 "panelSortChevron-0", "panelRendererButtonIcon-0",
                                 "panelRendererButtonChevron-0", "panelDriveButtonIcon-0"}) {
            auto *leaf = fixture.item(name);
            QVERIFY2(leaf && leaf->isVisible(), name);
            verifyMenuLeaf(leaf, fixture.window);
            const QRect rect((leaf->mapToScene(QPointF()) * dpr).toPoint(), (leaf->size() * dpr).toSize());
            QVERIFY(frame.rect().contains(rect));
            const QRgb background = frame.pixel(rect.topLeft());
            bool ink = false;
            for (int y = rect.top(); y <= rect.bottom() && !ink; ++y)
                for (int x = rect.left(); x <= rect.right() && !ink; ++x)
                    ink = frame.pixel(x, y) != background;
            QVERIFY2(ink, name);
        }
    }
    for (bool hidden : {true, false, true, false}) {
        auto shell = scene.value("shell").toMap();
        shell["hidePanelPathBar"] = hidden;
        scene["shell"] = shell;
        fixture.shell.setScene(scene);
        QTest::qWait(40);
        for (int side=0; side<2; ++side) {
            QCOMPARE(headers[side]->isVisible(), !hidden);
            auto *expand = visualItemWithObjectNamePrefix(fixture.window->contentItem(), QString("panelExpandButton-%1").arg(side));
            QVERIFY(expand);
            QCOMPARE(expand->isVisible(), !hidden);
            QVERIFY(fixture.item(QString("galleryPanelContent-%1").arg(side)) == contents[side]);
            if (hidden) {
                QCOMPARE(headers[side]->height(), 0.0);
                QCOMPARE(contents[side]->y(), 0.0);
                QCOMPARE(contents[side]->height(), initialHeight[side]+initialY[side]);
            } else {
                QCOMPARE(contents[side]->y(), initialY[side]);
                QCOMPARE(contents[side]->height(), initialHeight[side]);
            }
        }
    }
}

void F4QuickViewSurfaceTests::panelSplitterCoalescesGoUpdates()
{
    QVariantMap scene = shellScene();
    auto shell = scene.value("shell").toMap();
    shell["id"] = "split-test";
    scene["shell"] = shell;
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *splitter = fixture.item("mainPanelSplitter");
    QVERIFY(splitter);
    fixture.shell.clearActions();
    // The left half belongs to panel controls, notably the scrollbar.
    const QPoint panelEdge = splitter->mapToScene(QPointF(
        splitter->width() * 0.125, splitter->height() / 2)).toPoint();
    QTest::mouseMove(fixture.window, panelEdge);
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, panelEdge);
    QVERIFY(!splitter->property("dragging").toBool());
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, panelEdge);
    for (qreal fraction : {0.625, 0.875}) {
        QTest::mouseMove(fixture.window, QPoint(40, 300));
        const QPoint grab = splitter->mapToScene(QPointF(
            splitter->width() * fraction, splitter->height() / 2)).toPoint();
        QTest::mouseMove(fixture.window, grab);
        QTRY_VERIFY(splitter->property("hovered").toBool());
        QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, grab);
        QVERIFY(splitter->property("dragging").toBool());
        QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, grab);
    }
    QTest::qWait(40);
    fixture.shell.clearActions();
    for (int i=0; i<100; ++i)
        QVERIFY(QMetaObject::invokeMethod(splitter, "ratioRequested", Q_ARG(double, 0.4+i*0.001)));
    QCOMPARE(fixture.shell.actions.size(), 0);
    QTest::qWait(40);
    QCOMPARE(fixture.shell.actions.size(), 1);
    auto action = fixture.shell.actions.last();
    QCOMPARE(action.value("action").toString(), QString("panel.setSplit"));
    QCOMPARE(action.value("target").toString(), QString("split-test"));
    QCOMPARE(action.value("ratioMillionths").toInt(), 499000);
    fixture.shell.clearActions();
    const QPoint center = splitter->mapToScene(QPointF(splitter->width()/2+1, splitter->height()/2)).toPoint();
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, center);
    QTest::mouseMove(fixture.window, center+QPoint(70,0));
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, center+QPoint(70,0));
    QVERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("ratioMillionths").toInt(),
        qRound(fixture.window->property("panelSplitRatio").toReal()*1000000));
    fixture.shell.clearActions();
    const QPoint moved = splitter->mapToScene(QPointF(splitter->width()/2+1, splitter->height()/2)).toPoint();
    QTest::mouseDClick(fixture.window, Qt::LeftButton, Qt::NoModifier, moved);
    QTest::qWait(40);
    QVERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("ratioMillionths").toInt(), 500000);
    QVERIFY(fixture.shell.actions.size() <= 2);
}

void F4QuickViewSurfaceTests::panelSplitterShowsPercentageWhileDragging()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    auto *splitter = fixture.item("mainPanelSplitter");
    QVERIFY(splitter);
    const QPoint grab = splitter->mapToScene(QPointF(splitter->width() * .75, 160)).toPoint();
    QTest::mouseMove(fixture.window, grab);
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, grab);
    QVERIFY(splitter->property("dragging").toBool());
    auto *chip = fixture.item("panelSplitPercentageChip");
    QVERIFY(chip);
    QVERIFY(chip->isVisible());
    for (int side : {0, 1}) {
        auto *button = visualItemWithObjectName(fixture.window->contentItem(), QString("panelExpandButton-%1").arg(side));
        QVERIFY(button);
        QVERIFY(!button->isVisible());
    }
    auto *label = fixture.item("panelSplitPercentageText");
    QVERIFY(label);
    const qreal dpr = fixture.window->devicePixelRatio();
    for (int delta : {73, -91, 137}) {
        QTest::mouseMove(fixture.window, grab + QPoint(delta, 0));
        QTest::qWait(40);
        const qreal percent = fixture.item("filePanel-0")->width() / fixture.window->width() * 100;
        QCOMPARE(label->property("text").toString(), QString("%1%")
            .arg(percent, 0, 'f', 2));
        for (auto *item : {chip, label}) {
            const auto origin = item->mapToScene(QPointF());
            const auto physical = origin * dpr;
            QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < .001
                     && qAbs(physical.y() - qRound64(physical.y())) < .001,
                     qPrintable(QString("%1 physical (%2, %3)").arg(item->objectName()).arg(physical.x()).arg(physical.y())));
            QCOMPARE(item->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
            QCOMPARE(item->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
            QVERIFY(qAbs(item->width() * dpr - qRound64(item->width() * dpr)) < .001);
            QVERIFY(qAbs(item->height() * dpr - qRound64(item->height() * dpr)) < .001);
        }
        const qreal center = chip->mapToScene(QPointF(chip->width()/2, 0)).x();
        QVERIFY(qAbs(center - fixture.item("filePanel-1")->mapToScene(QPointF()).x()) <= 1/dpr);
    }
    QTemporaryDir captures;
    QVERIFY(captures.isValid());
    QVERIFY(fixture.window->grabWindow().save(pixelCapturePath(&captures, "split-percentage-175.png")));
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, grab + QPoint(137, 0));
    QVERIFY(!chip->isVisible());
    for (int side : {0, 1}) {
        auto *button = visualItemWithObjectName(fixture.window->contentItem(), QString("panelExpandButton-%1").arg(side));
        QVERIFY(button);
        QVERIFY(button->isVisible());
    }
}

void F4QuickViewSurfaceTests::tooltipsShareThemeTintAndTypography()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    auto *expandButton = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "panelExpandButton-1");
    auto *rendererButton = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "panelRendererButton-1");
    auto *queueButton = fixture.item("operationsQueueButton");
    QVERIFY(expandButton);
    QVERIFY(rendererButton);
    QVERIFY(queueButton);
    auto *expand = expandButton->findChild<QObject *>("panelExpandToolTip-1");
    auto *renderer = rendererButton->findChild<QObject *>("panelRendererToolTip-1");
    auto *queue = queueButton->findChild<QObject *>("operationsQueueToolTip");
    QVERIFY(expand);
    QVERIFY(renderer);
    QVERIFY(queue);
    const QColor original = fixture.window->property("tooltipBg").value<QColor>();
    QVERIFY(original != fixture.window->property("controlBg").value<QColor>());
    QVERIFY(original.blue() > original.red());
    for (auto *tip : {expand, renderer, queue}) {
        QCOMPARE(tip->property("surfaceColor").value<QColor>(), original);
        QCOMPARE(tip->property("outlineColor").value<QColor>(),
                 fixture.window->property("tooltipBorder").value<QColor>());
        QCOMPARE(tip->property("font").value<QFont>(),
                 fixture.window->property("font").value<QFont>());
        QCOMPARE(tip->property("delay").toInt(), 500);
        QCOMPARE(tip->property("timeout").toInt(), 5000);
    }
    fixture.window->setProperty("dialogAccent", QColor("#ab607e"));
    QTRY_VERIFY(fixture.window->property("tooltipBg").value<QColor>() != original);
    for (auto *tip : {expand, renderer, queue}) {
        QTRY_COMPARE(tip->property("surfaceColor").value<QColor>(),
                     fixture.window->property("tooltipBg").value<QColor>());
    }
}

void F4QuickViewSurfaceTests::panelExpandButtonsShareHoverAndRestore()
{
    QVariantMap scene = shellScene();
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *left = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "panelExpandButton-0");
    auto *right = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "panelExpandButton-1");
    auto *splitter = fixture.item("mainPanelSplitter");
    QVERIFY(left);
    QVERIFY(right);
    QVERIFY(splitter);
    auto center = [](QQuickItem *item) {
        return item->mapToScene(QPointF(item->width()/2, item->height()/2)).toPoint();
    };
    QTest::mouseMove(fixture.window, QPoint(40, 300));
    QTRY_COMPARE(left->property("revealed").toBool(), false);
    QCOMPARE(right->property("revealed").toBool(), false);
    for (auto *target : {left, right, splitter}) {
        QTest::mouseMove(fixture.window, center(target));
        QTRY_VERIFY2(left->property("revealed").toBool(), qPrintable(target->objectName()));
        QVERIFY(right->property("revealed").toBool());
    }
    const qreal dpr = fixture.window->devicePixelRatio();
    for (int side = 0; side < 2; ++side) {
        auto *button = side == 0 ? left : right;
        auto *view = fixture.item(QString("panelRendererButton-%1").arg(side));
        auto *icon = visualItemWithObjectNamePrefix(fixture.window->contentItem(), QString("panelExpandIcon-%1").arg(side));
        QVERIFY(view);
        QVERIFY(icon);
        const QPointF origin = button->mapToScene(QPointF());
        QCOMPARE(button->height(), view->height());
        QCOMPARE(button->property("iconName").toString(), side == 0
            ? QString("arrow-right-from-line") : QString("arrow-left-from-line"));
        auto *background = visualItemWithObjectNamePrefix(fixture.window->contentItem(), QString("panelExpandBackground-%1").arg(side));
        QVERIFY(background);
        QCOMPARE(background->property("radius").toReal(), 5.0);
        if (side == 0) {
            const QPointF edge = view->mapToScene(QPointF(view->width(), 0));
            QVERIFY(qAbs(edge.x() - origin.x()) < 0.01);
            QVERIFY(qAbs(origin.x() + button->width() - fixture.item("filePanel-1")->x()) < 0.01);
        } else {
            // Navigation buttons precede the drive picker in the path bar.
            auto *back = fixture.item("panel.historyBack-1");
            QVERIFY(back);
            QCOMPARE(origin.x(), fixture.item("filePanel-1")->x());
            QVERIFY(qAbs(origin.x() + button->width() - back->mapToScene(QPointF()).x()) < 0.01);
        }
        for (auto *item : {button, icon}) {
            const QPointF sceneOrigin = item->mapToScene(QPointF());
            const QPointF physical = sceneOrigin * dpr;
            qInfo() << item->objectName() << physical;
            QVERIFY(qAbs(physical.x()-qRound(physical.x())) < 0.01);
            QVERIFY(qAbs(physical.y()-qRound(physical.y())) < 0.01);
            QVERIFY(qAbs(item->width()*dpr-qRound(item->width()*dpr)) < 0.01);
            QVERIFY(qAbs(item->height()*dpr-qRound(item->height()*dpr)) < 0.01);
            QCOMPARE(item->mapToScene(QPointF(1,0))-sceneOrigin, QPointF(1,0));
            QCOMPARE(item->mapToScene(QPointF(0,1))-sceneOrigin, QPointF(0,1));
        }
        fixture.shell.clearActions();
        // Include the divider's hit lane, not just the center of the button.
        const QPoint hit = button->mapToScene(QPointF(side == 0 ? button->width()-1 : 1,
            button->height()/2)).toPoint();
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, hit);
        QTRY_COMPARE(fixture.shell.actions.size(), 1);
        const auto action = fixture.shell.actions.first();
        QCOMPARE(action.value("action").toString(), QString("panel.setWide"));
        QCOMPARE(action.value("side").toInt(), side);
        QCOMPARE(action.value("enabled").toBool(), true);
        QVERIFY(!splitter->property("dragging").toBool());
    }
    QTest::mouseMove(fixture.window, center(right));
    QTest::qWait(750);
    auto *tip = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "panelExpandToolTipText-1");
    QVERIFY(tip);
    QVERIFY(tip->isVisible());
    const QPointF tipOrigin = tip->mapToScene(QPointF());
    qInfo() << tip->objectName() << tipOrigin * dpr;
    QVERIFY(qAbs(tipOrigin.x()*dpr-qRound(tipOrigin.x()*dpr)) < 0.01);
    QVERIFY(qAbs(tipOrigin.y()*dpr-qRound(tipOrigin.y()*dpr)) < 0.01);
    QCOMPARE(tip->mapToScene(QPointF(1,0))-tipOrigin, QPointF(1,0));
    QCOMPARE(tip->mapToScene(QPointF(0,1))-tipOrigin, QPointF(0,1));
    const auto capture = qEnvironmentVariable("F4_PANEL_EXPAND_CAPTURE");
    if (!capture.isEmpty())
        QVERIFY(fixture.window->grabWindow().save(capture));
    QVariantMap shell = scene.value("shell").toMap();
    shell["wide"] = true;
    shell["widePanel"] = 1;
    scene["shell"] = shell;
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!left->isVisible());
    QVERIFY(right->isVisible());
    QCOMPARE(right->property("iconName").toString(), QString("arrow-right-from-line"));
    QTRY_VERIFY(!splitter->isVisible());
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, center(right));
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("enabled").toBool(), false);
    shell["widePanel"] = 0;
    scene["shell"] = shell;
    fixture.shell.setScene(scene);
    QTRY_VERIFY(left->isVisible());
    QCOMPARE(left->property("iconName").toString(), QString("arrow-left-from-line"));
}

void F4QuickViewSurfaceTests::workspaceDragHitOnlyAcceptsPanelTabs()
{
    QVariantList tabs;
    const QStringList kinds = {"panels", "panels", "operationsQueue", "editor"};
    for (int i = 0; i < kinds.size(); ++i)
        tabs.append(QVariantMap{{"id", QString("workspace-tab-%1").arg(i)},
                                {"text", QString::number(i)}, {"surfaceKind", kinds[i]},
                                {"active", i == 0}, {"closable", false}});
    auto scene = shellScene({}, 0);
    scene.insert("workspaceTabs", QVariantMap{{"visible", true}, {"tabs", tabs}});
    QuickViewFixture fixture(scene, true);
    QVERIFY(fixture.window);
    fixture.window->resize(1800, 900);
    auto *bar = fixture.item("workspaceBar");
    QVERIFY(bar);
    QTRY_VERIFY(bar->width() > 0);
    for (int i = 0; i < kinds.size(); ++i) {
        auto *tab = visualItemWithObjectNamePrefix(fixture.window->contentItem(), QString("workspace-tab-%1").arg(i));
        if (kinds[i] == "operationsQueue") {
            // Native queues live in the title-bar dropdown, never a drag target tab.
            QVERIFY(!tab);
            continue;
        }
        QVERIFY(tab);
        const auto point = tab->mapToItem(bar, QPointF(tab->width()/2, tab->height()/2));
        QVariant result;
        QVERIFY(QMetaObject::invokeMethod(bar, "dragWorkspaceHit", Q_RETURN_ARG(QVariant, result),
                                         Q_ARG(QVariant, point.x()), Q_ARG(QVariant, point.y())));
        const auto hit = result.toMap();
        if (i < 2) {
            QCOMPARE(hit.value("target").toString(), QString("workspace-tab-%1").arg(i));
            QCOMPARE(hit.value("active").toBool(), i == 0);
        } else {
            QVERIFY(hit.isEmpty());
        }
    }
}

void F4QuickViewSurfaceTests::compactChromeUpdatesWorkspaceTabsWithoutRebuildingPanels()
{
    const auto workspaceTabs = [](const QString &id, const QString &text) {
        return QVariantMap{
            {QStringLiteral("visible"), true},
            {QStringLiteral("tabs"), QVariantList{
                 QVariantMap{
                     {QStringLiteral("id"), id},
                     {QStringLiteral("text"), text},
                     {QStringLiteral("active"), true},
                     {QStringLiteral("closable"), false},
                 },
             }},
            {QStringLiteral("newTab"), QVariantMap{}},
            {QStringLiteral("counter"), QVariantMap{}},
        };
    };

    QVariantMap initialScene = shellScene({}, 0);
    initialScene.insert(QStringLiteral("workspaceTabs"),
                        workspaceTabs(QStringLiteral("workspace-old"),
                                      QStringLiteral("Old")));
    initialScene.insert(QStringLiteral("menuBar"), QVariantMap{
        {QStringLiteral("selected"), 0},
        {QStringLiteral("active"), false},
    });
    initialScene.insert(QStringLiteral("keyBar"), QVariantMap{
        {QStringLiteral("visible"), true},
        {QStringLiteral("modifier"), QStringLiteral("normal")},
    });
    initialScene.insert(QStringLiteral("toast"), QVariantMap{
        {QStringLiteral("visible"), false},
    });
    QuickViewFixture fixture(initialScene, true);
    QVERIFY(fixture.window);

    QQuickItem *const leftPanel = fixture.item(QStringLiteral("filePanel-0"));
    QQuickItem *const rightPanel = fixture.item(QStringLiteral("filePanel-1"));
    QQuickItem *const leftLoader = fixture.item(
        QStringLiteral("galleryPanelContent-0"));
    QQuickItem *const rightLoader = fixture.item(
        QStringLiteral("galleryPanelContent-1"));
    QVERIFY(leftPanel);
    QVERIFY(rightPanel);
    QVERIFY(leftLoader);
    QVERIFY(rightLoader);
    QTRY_VERIFY_WITH_TIMEOUT(leftLoader->property("item").value<QObject *>(),
                             3000);
    QTRY_VERIFY_WITH_TIMEOUT(rightLoader->property("item").value<QObject *>(),
                             3000);
    QObject *const leftHost = leftLoader->property("item").value<QObject *>();
    QObject *const rightHost = rightLoader->property("item").value<QObject *>();
    const QVariantMap initialTabs = workspaceTabs(
        QStringLiteral("workspace-old"), QStringLiteral("Old"));
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.window->property("workspaceTabs").toMap() == initialTabs,
        3000);

    QSignalSpy sceneChanged(&fixture.shell, &TestShell::sceneChanged);
    const QVariantMap compactTabs = workspaceTabs(
        QStringLiteral("workspace-compact"), QStringLiteral("Compact"));
    const QVariantMap compactMenuBar = {
        {QStringLiteral("selected"), 2},
        {QStringLiteral("active"), true},
    };
    const QVariantMap compactKeyBar = {
        {QStringLiteral("visible"), true},
        {QStringLiteral("modifier"), QStringLiteral("ctrl-shift")},
    };
    const QVariantMap compactToast = {
        {QStringLiteral("visible"), true},
        {QStringLiteral("text"), QStringLiteral("Compact toast")},
    };
    fixture.shell.deliverCompactPresentation({
        {QStringLiteral("type"), QStringLiteral("panel_chrome")},
        {QStringLiteral("activePanel"), 0},
        {QStringLiteral("workspaceTabs"), compactTabs},
        {QStringLiteral("menuBar"), compactMenuBar},
        {QStringLiteral("keyBar"), compactKeyBar},
        {QStringLiteral("toast"), compactToast},
    });

    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.window->property("workspaceTabs").toMap() == compactTabs,
        3000);
    QCOMPARE(sceneChanged.size(), 0);
    QCOMPARE(fixture.window->property("workspaceTabsOverride").toMap(),
             compactTabs);
    QCOMPARE(fixture.window->property("menuBarModel").toMap(),
             compactMenuBar);
    QCOMPARE(fixture.window->property("keyBarModel").toMap(),
             compactKeyBar);
    QCOMPARE(fixture.window->property("toastModel").toMap(), compactToast);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-0")), leftPanel);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-1")), rightPanel);
    QCOMPARE(leftLoader->property("item").value<QObject *>(), leftHost);
    QCOMPARE(rightLoader->property("item").value<QObject *>(), rightHost);

    // Raw protocol messages remain observable to native consumers, but QML
    // accepts chrome only from the controller's validated compact signal.
    fixture.shell.deliverMessage({
        {QStringLiteral("type"), QStringLiteral("panel_chrome")},
        {QStringLiteral("activePanel"), 0},
        {QStringLiteral("workspaceTabs"),
         workspaceTabs(QStringLiteral("workspace-rejected"),
                       QStringLiteral("Rejected"))},
        {QStringLiteral("side"), 0},
    });
    QCoreApplication::processEvents();
    QCOMPARE(fixture.window->property("workspaceTabs").toMap(), compactTabs);
    QCOMPARE(fixture.window->property("workspaceTabsOverride").toMap(),
             compactTabs);

    // A complete authoritative scene clears the scalar override and resumes
    // the normal presentation binding without replacing either panel host.
    QVariantMap nextScene = shellScene({}, 0);
    nextScene.insert(QStringLiteral("workspaceTabs"),
                     workspaceTabs(QStringLiteral("workspace-scene"),
                                   QStringLiteral("Scene")));
    fixture.shell.setScene(nextScene);
    const QVariantMap sceneTabs = workspaceTabs(
        QStringLiteral("workspace-scene"), QStringLiteral("Scene"));
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.window->property("workspaceTabs").toMap() == sceneTabs,
        3000);
    QVERIFY(fixture.window->property("workspaceTabsOverride").isNull());
    QVERIFY(fixture.window->property("menuBarOverride").isNull());
    QVERIFY(fixture.window->property("keyBarOverride").isNull());
    QVERIFY(fixture.window->property("toastOverride").isNull());
    QCOMPARE(fixture.item(QStringLiteral("filePanel-0")), leftPanel);
    QCOMPARE(fixture.item(QStringLiteral("filePanel-1")), rightPanel);
    QCOMPARE(leftLoader->property("item").value<QObject *>(), leftHost);
    QCOMPARE(rightLoader->property("item").value<QObject *>(), rightHost);
}

void F4QuickViewSurfaceTests::workspaceSeparatorBreaksUnderActiveTab()
{
    QVariantMap scene = shellScene();
    scene.insert(QStringLiteral("workspaceTabs"), QVariantMap{
        {QStringLiteral("visible"), true},
        {QStringLiteral("activeIndex"), 3},
        {QStringLiteral("tabs"), QVariantList{
             QVariantMap{
                 {QStringLiteral("id"), QStringLiteral("workspace-tab-1")},
                 {QStringLiteral("text"), QStringLiteral("First")},
                 {QStringLiteral("active"), false},
                 {QStringLiteral("closable"), true},
             },
             QVariantMap{
                 {QStringLiteral("id"), QStringLiteral("workspace-tab-2")},
                 {QStringLiteral("text"), QStringLiteral("Second")},
                 {QStringLiteral("active"), false},
                 {QStringLiteral("closable"), true},
             },
             QVariantMap{
                 {QStringLiteral("id"), QStringLiteral("workspace-tab-3")},
                 {QStringLiteral("text"), QStringLiteral("Third")},
                 {QStringLiteral("active"), false},
                 {QStringLiteral("closable"), true},
             },
             QVariantMap{
                 {QStringLiteral("id"), QStringLiteral("workspace-tab-4")},
                 {QStringLiteral("text"), QStringLiteral("Fourth")},
                 {QStringLiteral("active"), true},
                 {QStringLiteral("closable"), true},
             },
         }},
        {QStringLiteral("newTab"), QVariantMap{
             {QStringLiteral("id"), QStringLiteral("workspace-new")},
             {QStringLiteral("visible"), true},
             {QStringLiteral("action"), QStringLiteral("workspace.new")},
         }},
        {QStringLiteral("counter"), QVariantMap{}},
    });

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    // Hover state follows the native cursor, which survives prior fixtures.
    // Move through a distinct point: a repeated native position can be
    // coalesced after a prior window is destroyed, leaving its hover cached.
    moveNativePointer(fixture.window, QPoint(20, 110));
    moveNativePointer(fixture.window, QPoint(10, 100));
    QQuickItem *const workspaceBar = fixture.item(
        QStringLiteral("workspaceBar"));
    QQuickItem *const leftSeparator = fixture.item(
        QStringLiteral("workspaceSeparatorLeft"));
    QQuickItem *const rightSeparator = fixture.item(
        QStringLiteral("workspaceSeparatorRight"));
    QQuickItem *inactiveDivider = nullptr;
    QQuickItem *rightInactiveDivider = nullptr;
    QVERIFY(workspaceBar);
    QVERIFY(leftSeparator);
    QVERIFY(rightSeparator);

    QTRY_VERIFY_WITH_TIMEOUT(workspaceBar->isVisible(), 3000);
    const auto tabForTitle = [&](const QString &title) {
        QQuickItem *label = visualItemWithText(
            fixture.window->contentItem(), title);
        return label && label->parentItem() && label->parentItem()->parentItem()
            ? label->parentItem()->parentItem() : nullptr;
    };
    const auto tabChildWithObjectName = [](QQuickItem *tab,
                                           const QString &objectName) {
        if (!tab)
            return static_cast<QQuickItem *>(nullptr);
        for (QQuickItem *child : tab->childItems()) {
            if (child->objectName() == objectName)
                return child;
        }
        return static_cast<QQuickItem *>(nullptr);
    };
    QQuickItem *activeTab = nullptr;
    QQuickItem *inactiveTab = nullptr;
    QQuickItem *secondInactiveTab = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (activeTab = tabForTitle(QStringLiteral("Fourth"))) != nullptr, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (inactiveTab = tabForTitle(QStringLiteral("First"))) != nullptr,
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (secondInactiveTab = tabForTitle(QStringLiteral("Second"))) != nullptr,
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (inactiveDivider = tabChildWithObjectName(
             inactiveTab, QStringLiteral("workspace-tab-1-divider"))) != nullptr,
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (rightInactiveDivider = tabChildWithObjectName(
             secondInactiveTab, QStringLiteral("workspace-tab-2-divider")))
            != nullptr,
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(activeTab->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(inactiveTab->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(secondInactiveTab->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(leftSeparator->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(rightSeparator->isVisible(), 3000);
    QTRY_VERIFY2_WITH_TIMEOUT(inactiveDivider->isVisible(),
        qPrintable(QString("tab hover=%1 next hover=%2 cursor=%3,%4")
            .arg(inactiveTab->property("hoverActive").toBool())
            .arg(secondInactiveTab->property("hoverActive").toBool())
            .arg(QCursor::pos().x()).arg(QCursor::pos().y())), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(rightInactiveDivider->isVisible(), 3000);

    const QPointF barOrigin = workspaceBar->mapToItem(
        fixture.window->contentItem(), QPointF{});
    const QPointF leftOrigin = leftSeparator->mapToItem(
        fixture.window->contentItem(), QPointF{});
    const QPointF rightOrigin = rightSeparator->mapToItem(
        fixture.window->contentItem(), QPointF{});
    QVERIFY(qAbs(leftOrigin.x() + leftSeparator->width() - barOrigin.x())
            < 0.51);
    QVERIFY(qAbs(rightOrigin.x() - barOrigin.x() - workspaceBar->width())
            < 0.51);

    QImage rendered;
    QTRY_VERIFY_WITH_TIMEOUT(
        !(rendered = fixture.window->grabWindow()).isNull(), 3000);
    // grabWindow() may return physical pixels with DPR metadata == 1 on
    // the software/offscreen backend. Derive the actual capture scale.
    const qreal scale = qreal(rendered.width()) / fixture.window->width();
    const QPointF activeOrigin = activeTab->mapToItem(
        fixture.window->contentItem(), QPointF{});
    const auto renderedColor = [&](qreal x, qreal y) {
        return rendered.pixelColor(
            qBound(0, qFloor(x * scale), rendered.width() - 1),
            qBound(0, qFloor(y * scale), rendered.height() - 1));
    };
    const QColor separator = fixture.window->property(
        "separatorColor").value<QColor>();
    const QPointF inactiveOrigin = inactiveTab->mapToItem(
        fixture.window->contentItem(), QPointF{});
    const QPointF secondInactiveOrigin = secondInactiveTab->mapToItem(
        fixture.window->contentItem(), QPointF{});
    const QPointF dividerOrigin = inactiveDivider->mapToItem(
        fixture.window->contentItem(), QPointF{});
    const qreal inactiveTabGap = secondInactiveOrigin.x()
        - inactiveOrigin.x() - inactiveTab->width();
    const qreal dividerCenter = dividerOrigin.x()
        + inactiveDivider->width() / 2;
    const qreal gapCenter = inactiveOrigin.x() + inactiveTab->width()
        + inactiveTabGap / 2;
    QVERIFY2(qAbs(inactiveTabGap - 4) < 0.51,
             "The inactive divider must not change Row spacing");
    QVERIFY2(qAbs(dividerCenter - gapCenter) < 0.51,
             "The inactive divider must be centered in the existing gap");
    const qreal separatorY = activeOrigin.y() + activeTab->height() - 0.5;
    const QColor outsideTab = renderedColor(barOrigin.x() - 2, separatorY);
    const QColor underInactive = renderedColor(
        inactiveOrigin.x() + inactiveTab->width() / 2, separatorY);
    const QColor underActive = renderedColor(
        activeOrigin.x() + activeTab->width() / 2, separatorY);
    const qreal betweenTabsX = inactiveOrigin.x() + inactiveTab->width()
        + inactiveTabGap / 2;
    const QColor betweenTabs = renderedColor(betweenTabsX, separatorY);
    const QColor activeTopCenter = renderedColor(
        activeOrigin.x() + activeTab->width() / 2,
        activeOrigin.y() + 0.5);
    const QColor activeTopLeftCorner = renderedColor(
        activeOrigin.x() + 0.5, activeOrigin.y() + 0.5);
    const QColor activeTopRightCorner = renderedColor(
        activeOrigin.x() + activeTab->width() - 0.5,
        activeOrigin.y() + 0.5);
    QCOMPARE(outsideTab, separator);
    QCOMPARE(underInactive, separator);
    QCOMPARE(betweenTabs, separator);
    QCOMPARE(activeTopCenter, separator);
    QVERIFY2(activeTopLeftCorner != separator,
             "The active tab's upper-left border must be rounded");
    QVERIFY2(activeTopRightCorner != separator,
             "The active tab's upper-right border must be rounded");
    QVERIFY2(underActive != separator,
             "The active tab must not draw a lower separator");

    const QPointF secondCenter = secondInactiveOrigin
        + QPointF(secondInactiveTab->width() / 2,
                  secondInactiveTab->height() / 2);
    moveNativePointer(fixture.window, secondCenter.toPoint());
    QTRY_VERIFY_WITH_TIMEOUT(
        secondInactiveTab->property("hoverActive").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!inactiveDivider->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!rightInactiveDivider->isVisible(), 3000);
}

void F4QuickViewSurfaceTests::workspaceLastTabSeparatorPrecedesNewTabButton()
{
    QVariantMap scene = shellScene();
    scene.insert("workspaceTabs", QVariantMap{
        {"visible", true},
        {"tabs", QVariantList{
             QVariantMap{{"id", "workspace-first"}, {"text", "First"},
                         {"active", true}},
             QVariantMap{{"id", "workspace-last"}, {"text", "Last"},
                         {"active", false}},
         }},
        {"newTab", QVariantMap{{"id", "workspace-new"}, {"visible", true},
                               {"action", "workspace.new"}}},
    });
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    moveNativePointer(fixture.window, QPoint(20, 110));
    moveNativePointer(fixture.window, QPoint(10, 100));
    QQuickItem *divider = nullptr;
    QTRY_VERIFY((divider = visualItemWithObjectNamePrefix(
        fixture.window->contentItem(), "workspace-last-divider")));
    QQuickItem *const lastTab = divider->parentItem();
    QQuickItem *const plus = fixture.item("workspace-new");
    QVERIFY(lastTab);
    QVERIFY(plus);
    QTRY_VERIFY2(divider->isVisible(),
        qPrintable(QString("last hover=%1 plus visible=%2 cursor=%3,%4")
            .arg(lastTab->property("hoverActive").toBool()).arg(plus->isVisible())
            .arg(QCursor::pos().x()).arg(QCursor::pos().y())));
    const auto position = [&](QQuickItem *item) {
        return item->mapToItem(fixture.window->contentItem(), QPointF{});
    };
    const qreal tabEnd = position(lastTab).x() + lastTab->width();
    const qreal gapCenter = (tabEnd + position(plus).x()) / 2;
    QVERIFY(qAbs(position(divider).x() + divider->width() / 2 - gapCenter) < 0.51);
    QCOMPARE(divider->property("color").value<QColor>(),
             fixture.window->property("separatorColor").value<QColor>());
    moveNativePointer(fixture.window,
                    (position(plus) + QPointF(plus->width() / 2,
                                             plus->height() / 2)).toPoint());
    QTRY_VERIFY(!divider->isVisible());
    moveNativePointer(fixture.window, QPoint(10, 100));
    QTRY_VERIFY(divider->isVisible());
    auto tabs = scene.value("workspaceTabs").toMap();
    auto newTab = tabs.value("newTab").toMap();
    newTab.insert("visible", false);
    tabs.insert("newTab", newTab);
    scene.insert("workspaceTabs", tabs);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!divider->isVisible());
}

void F4QuickViewSurfaceTests::workspaceCloseButtonHasTightHitAreaAndHoverFeedback()
{
    QVariantMap scene = shellScene();
    scene.insert("workspaceTabs", QVariantMap{{"visible", true}, {"tabs", QVariantList{
        QVariantMap{{"id", "workspace-tab-close-test"}, {"text", "Workspace"},
            {"index", 0}, {"active", true}, {"closable", true},
            {"action", "workspace.activate"}, {"closeAction", "workspace.close"}}
    }}});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *close = visualItemWithObjectNamePrefix(fixture.window->contentItem(),
                                                "workspace-close-workspace-tab-close-test");
    QVERIFY(close);
    QTRY_VERIFY(close->isVisible());
    QTest::qWait(100);
    const QPoint outside = close->mapToScene(QPointF(-3, close->height() / 2)).toPoint();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, outside);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("action").toString(),
             QString("workspace.activatePrevious"));
    fixture.shell.clearActions();
    QTest::mouseMove(fixture.window, outside);
    QTest::qWait(50);
    const qreal dpr = fixture.window->devicePixelRatio();
    const QPointF origin = close->mapToScene(QPointF());
    const QRect crop(qRound(origin.x() * dpr), qRound(origin.y() * dpr),
                     qRound(close->width() * dpr), qRound(close->height() * dpr));
    const QImage normal = fixture.window->grabWindow().copy(crop);
    const QPoint center = close->mapToScene(QPointF(close->width() / 2,
                                                   close->height() / 2)).toPoint();
    QTest::mouseMove(fixture.window, center);
    QTest::qWait(50);
    const QImage hovered = fixture.window->grabWindow();
    QVERIFY2(hovered.copy(crop) != normal, "close button has no visible hover feedback");
    if (qAbs(dpr - 1.75) < .001) {
        for (qreal coordinate : {origin.x(), origin.y(), close->width(), close->height()})
            QVERIFY(qAbs(coordinate * dpr - qRound64(coordinate * dpr)) < .001);
        QCOMPARE(close->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(close->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    }
    const QString capture = qEnvironmentVariable("F4_CLOSE_HOVER_CAPTURE");
    if (!capture.isEmpty())
        QVERIFY(hovered.save(capture));
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, center);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("action").toString(),
             QString("workspace.close"));
    auto tabModel = scene.value("workspaceTabs").toMap();
    auto tabs = tabModel.value("tabs").toList();
    auto tab = tabs.first().toMap();
    tab["active"] = false;
    tabs[0] = tab;
    tabModel["tabs"] = tabs;
    scene["workspaceTabs"] = tabModel;
    fixture.shell.setScene(scene);
    QTRY_VERIFY((close = visualItemWithObjectNamePrefix(fixture.window->contentItem(),
        "workspace-close-workspace-tab-close-test")) && !close->isVisible());
}

void F4QuickViewSurfaceTests::workspaceActivationReplacesNumberWithoutMovingContent()
{
    QVariantList tabs;
    for (int i=0; i<2; ++i) {
        tabs.append(QVariantMap{{"id", QString("workspace-stable-%1").arg(i)},
            {"text", i==0 ? "First tab with a long title" : "Second tab"},
            {"number", i==0 ? 2 : 12}, {"index", i}, {"active", i==0},
            {"attention", true}, {"closable", true},
            {"action", "workspace.activate"}, {"closeAction", "workspace.close"}});
    }
    QVariantMap scene = shellScene();
    scene.insert("workspaceTabs", QVariantMap{{"visible", true}, {"tabs", tabs}});
    QuickViewFixture fixture(scene, false, true);
    QVERIFY(fixture.window);
    QCOMPARE(fixture.window->devicePixelRatio(), qreal(1.75));
    const auto leaf = [&](const QString &prefix, int i) {
        return visualItemWithObjectNamePrefix(fixture.window->contentItem(),
            prefix+QString("workspace-stable-%1").arg(i));
    };
    const auto geometry = [](QQuickItem *item) {
        return QRectF(item->mapToScene(QPointF{}), item->size());
    };
    QList<QRectF> before;
    for (int i=0; i<2; ++i) {
        for (const auto &prefix : {"workspace-tab-title-", "workspace-tab-number-", "workspace-tab-icon-"}) {
            auto *item=leaf(prefix,i);
            QVERIFY(item);
            before.append(geometry(item));
        }
        auto *number=leaf("workspace-tab-number-",i);
        auto *close=leaf("workspace-close-",i);
        QVERIFY(close);
        QCOMPARE(number->isVisible(), i!=0);
        QCOMPARE(close->isVisible(), i==0);
        QVERIFY(qAbs(geometry(number).center().x()-geometry(close).center().x())
                <= 0.51/fixture.window->devicePixelRatio());
    }
    QVERIFY(fixture.window->grabWindow().save("artifacts/tab-number-slot-before-175.png"));
    auto first=tabs[0].toMap(); first["active"]=false; tabs[0]=first;
    auto second=tabs[1].toMap(); second["active"]=true; tabs[1]=second;
    scene["workspaceTabs"]=QVariantMap{{"visible",true},{"tabs",tabs}};
    fixture.shell.setScene(scene);
    QTRY_VERIFY(leaf("workspace-close-",1)->isVisible());
    int index=0;
    for (int i=0; i<2; ++i) {
        for (const auto &prefix : {"workspace-tab-title-", "workspace-tab-number-", "workspace-tab-icon-"}) {
            auto *item=leaf(prefix,i);
            QCOMPARE(geometry(item), before[index++]);
        }
        QCOMPARE(leaf("workspace-tab-number-",i)->isVisible(), i==0);
        for (const auto &prefix : {"workspace-tab-title-", "workspace-tab-number-", "workspace-tab-icon-", "workspace-close-", "workspace-tab-attention-"}) {
            auto *item=leaf(prefix,i);
            QVERIFY(item);
            const auto origin=item->mapToScene(QPointF{});
            const qreal dpr=fixture.window->devicePixelRatio();
            for(qreal coordinate : {origin.x(),origin.y(),item->width(),item->height()}) {
                const auto message=QString("%1: %2 physical pixels").arg(prefix).arg(coordinate*dpr,0,'f',6).toUtf8();
                QVERIFY2(qAbs(coordinate*dpr-qRound64(coordinate*dpr))<.001,message.constData());
            }
            QCOMPARE(item->mapToScene(QPointF(1,0))-origin,QPointF(1,0));
            QCOMPARE(item->mapToScene(QPointF(0,1))-origin,QPointF(0,1));
        }
    }
    QVERIFY(fixture.window->grabWindow().save("artifacts/tab-number-slot-after-175.png"));
}

void F4QuickViewSurfaceTests::workspaceAttentionOverlaysIconWithoutMovingContent()
{
    QVariantList tabs;
    for (int i = 0; i < 2; ++i) {
        tabs.append(QVariantMap{{"id", QString("workspace-badge-%1").arg(i)},
            {"text", i == 0 ? "First tab" : "Second tab"}, {"number", i+1},
            {"index", i}, {"active", i == 0}, {"attention", false},
            {"closable", true}, {"action", "workspace.activate"},
            {"closeAction", "workspace.close"}});
    }
    QVariantMap scene = shellScene();
    scene["workspaceTabs"] = QVariantMap{{"visible",true},{"tabs",tabs}};
    QuickViewFixture fixture(scene, false, true);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    QCOMPARE(dpr, qreal(1.75));
    const auto leaf = [&](const QString &prefix, int i) {
        return visualItemWithObjectNamePrefix(fixture.window->contentItem(),
            prefix + QString("workspace-badge-%1").arg(i));
    };
    const auto geometry = [](QQuickItem *item) {
        return QRectF(item->mapToScene(QPointF()), item->size());
    };
    QList<QRectF> before;
    for (int i = 0; i < 2; ++i) {
        for (const auto &prefix : {"", "workspace-tab-title-", "workspace-tab-number-",
                                  "workspace-tab-icon-", "workspace-close-"}) {
            auto *item = leaf(prefix,i);
            QVERIFY(item);
            before.append(geometry(item));
        }
        auto tab = tabs[i].toMap();
        tab["attention"] = true;
        tabs[i] = tab;
    }
    scene["workspaceTabs"] = QVariantMap{{"visible",true},{"tabs",tabs}};
    fixture.shell.setScene(scene);
    QTRY_VERIFY(leaf("workspace-tab-attention-",0)->isVisible());
    int index = 0;
    for (int i = 0; i < 2; ++i) {
        for (const auto &prefix : {"", "workspace-tab-title-", "workspace-tab-number-",
                                  "workspace-tab-icon-", "workspace-close-"})
            QCOMPARE(geometry(leaf(prefix,i)), before[index++]);
        auto *dot = leaf("workspace-tab-attention-",i);
        auto *icon = leaf("workspace-tab-icon-",i);
        QVERIFY(dot && icon);
        const QPointF corner = geometry(icon).topRight();
        const QPointF center = geometry(dot).center();
        QVERIFY(qAbs(center.x()-corner.x())*dpr <= .51);
        QVERIFY(qAbs(center.y()-corner.y())*dpr <= .51);
        for (const auto &prefix : {"workspace-tab-title-", "workspace-tab-number-",
                                  "workspace-tab-icon-", "workspace-close-", "workspace-tab-attention-"}) {
            auto *item = leaf(prefix,i);
            const QPointF origin = item->mapToScene(QPointF());
            for (qreal coordinate : {origin.x(),origin.y(),item->width(),item->height()}) {
                const auto message = QString("%1: %2 physical pixels").arg(prefix)
                    .arg(coordinate*dpr,0,'f',6).toUtf8();
                QVERIFY2(qAbs(coordinate*dpr-qRound64(coordinate*dpr))<.001,message.constData());
            }
            QCOMPARE(item->mapToScene(QPointF(1,0))-origin,QPointF(1,0));
            QCOMPARE(item->mapToScene(QPointF(0,1))-origin,QPointF(0,1));
        }
    }
    QVERIFY(fixture.window->grabWindow().save("artifacts/tab-attention-overlay-175.png"));
}

void F4QuickViewSurfaceTests::workspaceActiveTabPressRequestsPreviousImmediately()
{
    QVariantMap scene = shellScene();
    scene.insert("workspaceTabs", QVariantMap{{"visible", true}, {"tabs", QVariantList{
        QVariantMap{{"id", "workspace-tab-2"}, {"text", "Active tab"}, {"number", 2},
            {"index", 0}, {"active", true}, {"closable", true},
            {"action", "workspace.activate"}, {"closeAction", "workspace.close"}}
    }}});
    QuickViewFixture fixture(scene, false, true);
    QVERIFY(fixture.window);
    auto *title = visualItemWithObjectNamePrefix(fixture.window->contentItem(),
        "workspace-tab-title-workspace-tab-2");
    QVERIFY(title);
    const QPoint position = title->mapToScene(QPointF(2, title->height()/2)).toPoint();
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, position);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("action").toString(),
             QString("workspace.activatePrevious"));
    QCOMPARE(fixture.shell.actions.first().value("target").toString(),
             QString("workspace-tab-2"));
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, position);
    QCOMPARE(fixture.shell.actions.size(), 1);
}

void F4QuickViewSurfaceTests::workspaceTabsAcceptClicksAtWindowTop()
{
    QVariantMap scene = shellScene();
    scene.insert("workspaceTabs", QVariantMap{{"visible", true}, {"tabs", QVariantList{
        QVariantMap{{"id", "workspace-edge"}, {"text", "Edge tab"}, {"number", 2},
            {"index", 0}, {"active", false}, {"closable", true},
            {"action", "workspace.activate"}, {"closeAction", "workspace.close"}}
    }}, {"newTab", QVariantMap{{"id", "workspace-new"}, {"visible", true}, {"action", "workspace.new"}}}});
    QuickViewFixture fixture(scene, false, true);
    QVERIFY(fixture.window);
    QCOMPARE(fixture.window->devicePixelRatio(), qreal(1.75));
    auto *tab = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "workspace-edge");
    QVERIFY(tab);
    QTRY_VERIFY(tab->isVisible());
    const QPoint edge(qRound(tab->mapToScene(QPointF(tab->width()/2, 0)).x()), 0);
    QTest::mouseMove(fixture.window, edge);
    QTRY_VERIFY(tab->property("hoverActive").toBool());
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, edge);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("action").toString(), QString("workspace.activate"));
    QCOMPARE(fixture.shell.actions.first().value("target").toString(), QString("workspace-edge"));
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, edge);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("action").toString(), QString("workspace.close"));
    fixture.shell.clearActions();
    auto *newTab = fixture.item("workspace-new");
    QVERIFY(newTab);
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        QPoint(qRound(newTab->mapToScene(QPointF(newTab->width()/2, 0)).x()), 0));
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("action").toString(), QString("workspace.new"));
    for (const auto &name : {"workspace-tab-title-workspace-edge", "workspace-tab-number-workspace-edge",
                             "workspace-tab-icon-workspace-edge", "workspaceNewIcon"}) {
        auto *leaf = visualItemWithObjectNamePrefix(fixture.window->contentItem(), name);
        QVERIFY(leaf);
        const QPointF origin = leaf->mapToScene(QPointF{});
        const qreal dpr = fixture.window->devicePixelRatio();
        QVERIFY(qAbs(origin.x()*dpr-qRound(origin.x()*dpr)) < 0.001);
        QVERIFY(qAbs(origin.y()*dpr-qRound(origin.y()*dpr)) < 0.001);
        QCOMPARE(leaf->mapToScene(QPointF(1,0))-origin, QPointF(1,0));
        QCOMPARE(leaf->mapToScene(QPointF(0,1))-origin, QPointF(0,1));
    }
    QVERIFY(fixture.window->grabWindow().save("artifacts/tab-top-edge-175.png"));
}

void F4QuickViewSurfaceTests::workspaceTabMiddleClickClosesClickedTab()
{
    QVariantList tabs;
    for (int index = 0; index < 3; ++index) {
        tabs.append(QVariantMap{{"id", QString("workspace-tab-%1").arg(index)},
            {"text", "Workspace"}, {"index", index}, {"active", index == 0},
            {"closable", index != 2}, {"action", "workspace.activate"},
            {"closeAction", "workspace.close"}});
    }
    QVariantMap scene = shellScene();
    scene.insert("workspaceTabs", QVariantMap{{"visible", true}, {"tabs", tabs}});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    for (int index = 0; index < 3; ++index) {
        auto *tab = visualItemWithObjectNamePrefix(fixture.window->contentItem(),
            QString("workspace-tab-%1").arg(index));
        QVERIFY(tab);
        QTRY_VERIFY(tab->isVisible());
        fixture.shell.clearActions();
        const QPoint point = tab->mapToScene(QPointF(tab->width() / 2,
                                                      tab->height() / 2)).toPoint();
        QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, point);
        if (index == 2) {
            QTest::qWait(50);
            QCOMPARE(fixture.shell.actions.size(), 0);
            continue;
        }
        QTRY_COMPARE(fixture.shell.actions.size(), 1);
        QCOMPARE(fixture.shell.actions.first().value("action").toString(),
                 QString("workspace.close"));
        QCOMPARE(fixture.shell.actions.first().value("target").toString(),
                 QString("workspace-tab-%1").arg(index));
        QCOMPARE(fixture.shell.actions.first().value("index").toInt(), index);
        fixture.shell.clearActions();
        QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, point);
        QVERIFY(fixture.shell.actions.isEmpty());
        QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, point);
        QTRY_COMPARE(fixture.shell.actions.size(), 1);
        QCOMPARE(fixture.shell.actions.first().value("action").toString(),
                 QString(index == 0 ? "workspace.activatePrevious" : "workspace.activate"));
        QTest::qWait(30);
        QCOMPARE(fixture.shell.actions.size(), 1);
    }
}

void F4QuickViewSurfaceTests::workspaceBarVisibilityControlsTitleBar()
{
    auto scene = shellScene();
    auto tabs = QVariantMap{{"visible", true}, {"tabs", QVariantList{}}};
    scene["workspaceTabs"] = tabs;
    QuickViewFixture fixture(scene, false, true);
    QVERIFY(fixture.window);
    auto *title = fixture.item("titleBar");
    auto *buttons = fixture.item("windowButtons");
    auto *dragArea = fixture.item("systemDragArea");
    auto *panel = fixture.item("filePanel-0");
    QVERIFY(title && buttons && dragArea && panel);
    QCOMPARE(fixture.window->property("titleBarItem").value<QQuickItem *>(), dragArea);
    QTRY_VERIFY(title->isVisible());
    if (!fixture.window->property("useMacNativeTitleBar").toBool())
        QVERIFY(buttons->isVisible());
    const qreal height = title->height();
    QVERIFY(height > 0);

    tabs["hidden"] = true;
    tabs["visible"] = false;
    scene["workspaceTabs"] = tabs;
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!title->isVisible() && !buttons->isVisible());
    QCOMPARE(title->height(), 0.0);
    QVERIFY(dragArea->isVisible());
    const qreal dpr = fixture.window->devicePixelRatio();
    const qreal margin = fixture.window->property("verticalContentSpacing").toReal();
    QCOMPARE(dragArea->height(), qRound(margin * dpr) / dpr);
    QCOMPARE(fixture.window->property("menuBarHeight").toReal(), 0.0);
    auto *root = fixture.window->contentItem();
    const auto dragOrigin = dragArea->mapToItem(root, QPointF{});
    QCOMPARE(dragOrigin.x(), 0.0);
    QCOMPARE(panel->mapToItem(root, QPointF{}).y(), 0.0);
#ifdef Q_OS_WIN
    QVERIFY(dragOrigin.y() * dpr > fixture.dialogGeometry.systemResizeBorderPixels(fixture.window));
#else
    QCOMPARE(dragOrigin.y(), 0.0);
#endif
    QVERIFY(qAbs(dragOrigin.y() * dpr - qRound(dragOrigin.y() * dpr)) < 0.001);
    const QImage hidden = fixture.window->grabWindow();
    QVERIFY(!hidden.isNull());
    const QString path = qEnvironmentVariable("F4_HIDDEN_TITLE_BAR_CAPTURE");
    if (!path.isEmpty())
        QVERIFY(hidden.save(path));

    tabs["hidden"] = false;
    tabs["visible"] = true;
    scene["workspaceTabs"] = tabs;
    fixture.shell.setScene(scene);
    QTRY_VERIFY(title->isVisible());
    QCOMPARE(title->height(), height);
    const auto origin = title->mapToItem(fixture.window->contentItem(), QPointF{});
    QCOMPARE(dragArea->height(), height);
    for (qreal coordinate : {origin.x(), origin.y(), height})
        QVERIFY(qAbs(coordinate * dpr - qRound(coordinate * dpr)) < 0.001);
    QVERIFY(!fixture.window->grabWindow().isNull());
}

void F4QuickViewSurfaceTests::workspaceOverflowButtonsAndActiveReveal()
{
    const auto tabsAt = [](int active, int count) {
        QVariantList tabs;
        for (int i = 0; i < count; ++i) {
            tabs.append(QVariantMap{{"id", QStringLiteral("overflow-tab-%1").arg(i)},
                {"text", QStringLiteral("Workspace %1 with a longer title").arg(i)},
                {"number", i + 1}, {"surfaceKind", "panels"}, {"active", i == active}, {"closable", true}});
        }
        return QVariantMap{{"visible", true}, {"activeIndex", active}, {"tabs", tabs}};
    };
    auto scene = shellScene();
    scene["workspaceTabs"] = tabsAt(0, 12);
    F4IconSet icons(QStringLiteral("workspace-scroll-icons"));
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    fixture.engine.addImageProvider(icons.providerId(), new F4IconProvider());
    QVERIFY(fixture.window->setProperty("iconProvider", QVariant::fromValue(&icons)));
    auto *root = fixture.window->contentItem();
    auto *bar = fixture.item("workspaceBar");
    auto *viewport = fixture.item("workspaceTabViewport");
    auto *left = fixture.item("workspaceScrollLeft");
    auto *right = fixture.item("workspaceScrollRight");
    QVERIFY(bar && viewport && left && right);
    const auto tab = [&](int index) {
        return visualItemWithObjectName(root, QStringLiteral("overflow-tab-%1").arg(index));
    };
    const auto fullyVisible = [&](QQuickItem *item) {
        if (!item) return false;
        const auto bounds = item->mapRectToItem(viewport, item->boundingRect());
        return bounds.left() >= -.001 && bounds.right() <= viewport->width() + .001;
    };
    const auto position = [&] { return viewport->property("contentX").toReal(); };
    const auto click = [&](QQuickItem *button) {
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
            button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
    };

    QTRY_VERIFY(!left->isVisible() && right->isVisible());
    QCOMPARE(left->width(), 0.0);
    QCOMPARE(viewport->x(), 0.0);
    QCOMPARE(viewport->width() + right->width(), bar->width());
    QTRY_VERIFY(fullyVisible(tab(0)));
    QVERIFY(right->property("flat").toBool());
    fixture.shell.clearActions();
    click(right);
    QTRY_VERIFY(position() > 0 && !fullyVisible(tab(0)));
    QTRY_VERIFY(left->isVisible() && right->isVisible());
    QVERIFY(fixture.shell.actions.isEmpty());
    QVERIFY(tab(0)->property("current").toBool());
    click(left);
    QTRY_COMPARE(position(), 0.0);
    QTRY_VERIFY(!left->isVisible() && right->isVisible());

    scene["workspaceTabs"] = tabsAt(11, 12);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(fullyVisible(tab(11)));
    QTRY_VERIFY(!right->isVisible() && left->isVisible());
    QCOMPARE(right->width(), 0.0);
    QCOMPARE(viewport->x() + viewport->width(), bar->width());
    QVERIFY(left->property("flat").toBool());

    const qreal dpr = fixture.window->devicePixelRatio();
    const auto verifyLeaf = [&](const QString &name) {
        auto *leaf = visualItemWithObjectName(root, name);
        QVERIFY2(leaf && leaf->isVisible(), qPrintable(name));
        const auto origin = leaf->mapToItem(root, QPointF{});
        for (qreal coordinate : {origin.x(), origin.y()})
            QVERIFY2(qAbs(coordinate * dpr - qRound(coordinate * dpr)) < 0.001,
                     qPrintable(QStringLiteral("%1 at %2 physical pixels").arg(name).arg(coordinate * dpr)));
        QCOMPARE(leaf->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1));
    };
    for (const QString &name : {"workspace-tab-title-overflow-tab-11", "workspace-tab-icon-overflow-tab-11",
            "workspace-close-overflow-tab-11"})
        verifyLeaf(name);

    click(left);
    QTRY_VERIFY(left->isVisible() && right->isVisible());
    for (const QString &name : {"workspaceScrollLeftIcon", "workspaceScrollRightIcon"}) {
        verifyLeaf(name);
        auto *icon = visualItemWithObjectName(root, name);
        QVERIFY(icon);
        QTRY_COMPARE(icon->property("status").toInt(), 1); // Image.Ready
    }
    QImage capture;
    QTRY_VERIFY(!(capture = fixture.window->grabWindow()).isNull());
    const QString path = qEnvironmentVariable("F4_TAB_OVERFLOW_CAPTURE");
    if (!path.isEmpty())
        QVERIFY(capture.save(path));

    scene["workspaceTabs"] = tabsAt(0, 12);
    fixture.shell.setScene(scene);
    QTRY_COMPARE(position(), 0.0);
    QTRY_VERIFY(fullyVisible(tab(0)));
    fixture.window->resize(580, 640);
    scene["workspaceTabs"] = tabsAt(0, 5);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!left->isVisible() && right->isVisible());
    QTRY_VERIFY(tab(4) && !tab(5));
    QTRY_VERIFY(viewport->property("maximumX").toReal() > 0);

    fixture.window->resize(1600, 640);
    QTRY_VERIFY(!left->isVisible() && !right->isVisible());
    QTRY_COMPARE(position(), 0.0);
    QCOMPARE(viewport->width(), bar->width());
    QVERIFY(fullyVisible(tab(0)));
    QVERIFY(fullyVisible(tab(4)));
}

void F4QuickViewSurfaceTests::workspaceTabWheelActivatesAdjacentTabs()
{
    const auto workspaceTabs = [](int activeIndex) {
        QVariantList tabs;
        for (int index = 0; index < 3; ++index) {
            tabs.append(QVariantMap{
                {QStringLiteral("id"),
                 QStringLiteral("workspace-tab-%1").arg(index + 1)},
                {QStringLiteral("text"),
                 QStringLiteral("Tab %1").arg(index + 1)},
                {QStringLiteral("index"), index},
                {QStringLiteral("active"), index == activeIndex},
                {QStringLiteral("action"),
                 QStringLiteral("workspace.activate")},
                {QStringLiteral("closable"), true},
            });
        }
        return QVariantMap{
            {QStringLiteral("visible"), true},
            {QStringLiteral("activeIndex"), activeIndex},
            {QStringLiteral("tabs"), tabs},
            {QStringLiteral("newTab"), QVariantMap{}},
            {QStringLiteral("counter"), QVariantMap{}},
        };
    };

    QVariantMap scene = shellScene();
    scene.insert(QStringLiteral("workspaceTabs"), workspaceTabs(1));
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    QQuickItem *const workspaceBar = fixture.item(
        QStringLiteral("workspaceBar"));
    QVERIFY(workspaceBar);
    QTRY_VERIFY_WITH_TIMEOUT(workspaceBar->isVisible(), 3000);

    const QPointF origin = workspaceBar->mapToItem(
        fixture.window->contentItem(), QPointF{});
    const QPoint position = (origin + QPointF(workspaceBar->width() / 2,
                                               workspaceBar->height() / 2))
                                .toPoint();

    QTest::mouseMove(fixture.window, position);
    sendAngleWheel(fixture.window, position, 120);
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 3000);
    QCOMPARE(fixture.shell.actions.at(0).value(QStringLiteral("action")),
             QVariant(QStringLiteral("workspace.activate")));
    QCOMPARE(fixture.shell.actions.at(0).value(QStringLiteral("target")),
             QVariant(QStringLiteral("workspace-tab-1")));
    QCOMPARE(fixture.shell.actions.at(0).value(QStringLiteral("index")),
             QVariant(0));

    // Simulate the authoritative response before checking the boundaries and
    // the opposite direction. Wheel navigation must not wrap around.
    fixture.shell.clearActions();
    QVariantMap nextScene = scene;
    nextScene.insert(QStringLiteral("workspaceTabs"), workspaceTabs(0));
    fixture.shell.setScene(nextScene);
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.window->property("workspaceTabs").toMap().value(
            QStringLiteral("activeIndex")), QVariant(0), 3000);

    QTest::mouseMove(fixture.window, QPoint(0, 0));
    QTest::mouseMove(fixture.window, position);
    sendAngleWheel(fixture.window, position, 120);
    QTest::qWait(50);
    QCOMPARE(fixture.shell.actions.size(), 0);

    sendAngleWheel(fixture.window, position, -120);
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 3000);
    QCOMPARE(fixture.shell.actions.at(0).value(QStringLiteral("target")),
             QVariant(QStringLiteral("workspace-tab-2")));
    QCOMPARE(fixture.shell.actions.at(0).value(QStringLiteral("index")),
             QVariant(1));

    fixture.shell.clearActions();
    nextScene.insert(QStringLiteral("workspaceTabs"), workspaceTabs(2));
    fixture.shell.setScene(nextScene);
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.window->property("workspaceTabs").toMap().value(
            QStringLiteral("activeIndex")), QVariant(2), 3000);
    QTest::mouseMove(fixture.window, QPoint(0, 0));
    QTest::mouseMove(fixture.window, position);
    sendAngleWheel(fixture.window, position, -120);
    QTest::qWait(50);
    QCOMPARE(fixture.shell.actions.size(), 0);
}

void F4QuickViewSurfaceTests::viewerCheckerboardToggleUpdatesPanels()
{
    QTemporaryDir directory;
    const auto oldFormat = QSettings::defaultFormat();
    const auto oldOrganization = QCoreApplication::organizationName();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    QCoreApplication::setOrganizationName("F4CheckerboardTest");
    const auto restoreSettings = qScopeGuard([&] {
        QSettings::setDefaultFormat(oldFormat);
        QCoreApplication::setOrganizationName(oldOrganization);
    });
    const QString imagePath = directory.filePath("transparent.png");
    QImage image(240, 160, QImage::Format_ARGB32_Premultiplied);
    image.fill(QColor(255, 0, 0, 128));
    QVERIFY(image.save(imagePath));
    QuickViewFixture fixture(shellScene(), true);
    QVERIFY(fixture.window);
    ZoinGallery::RuntimeOptions options;
    options.persistentCache = false;
    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine, options);
    auto *preferences = qobject_cast<ZoinGallery::GalleryPreferences *>(runtime->preferences());
    QVERIFY(preferences);
    const bool oldValue = preferences->showCheckerboard();
    const auto restore = qScopeGuard([&] { preferences->setShowCheckerboard(oldValue); runtime->shutdown(); });
    preferences->setShowCheckerboard(true);
    fixture.gallery.preferences = preferences;
    auto *session = runtime->createExternalSession("checkerboard");
    QVERIFY(session->applyExternalCatalog({QVariantMap{
        {"entryId", "image"}, {"index", 0}, {"name", "transparent.png"},
        {"localPath", imagePath}, {"isImage", true}, {"size", QFileInfo(imagePath).size()}
    }}, 1));
    QVERIFY(session->applyExternalState("image", 0, {}, 1));
    session->setViewerOpen(true);
    fixture.gallery.showPanel(QUrl("qrc:/F4QtHost/qml/GalleryPanelHost.qml"), session);
    QQuickItem *panel = nullptr;
    QTRY_VERIFY((panel = visualItemWithObjectName(fixture.window->contentItem(), "embeddedGalleryPanel")));
    fixture.gallery.showViewer(QUrl("qrc:/F4QtHost/qml/GalleryViewerHost.qml"), session);
    QQuickItem *viewer = nullptr;
    QTRY_VERIFY((viewer = visualItemWithObjectName(fixture.window->contentItem(), "embeddedGalleryViewer")));
    auto *viewport = viewer->property("flickableArea").value<QQuickItem *>();
    QVERIFY(viewport);
    QTRY_VERIFY(viewport->property("imageTextureReady").toBool());
    QCOMPARE(viewport->property("checkerboardEnabled").toBool(), true);
    QCOMPARE(panel->property("showTransparentGrid").toBool(), true);
    viewer->forceActiveFocus();
    fixture.shell.clearActions();
    QSignalSpy changes(preferences, &ZoinGallery::GalleryPreferences::changed);
    QVERIFY(viewer->hasActiveFocus());
    QTest::keyClick(fixture.window, Qt::Key_F12);
    QCOMPARE(changes.count(), 1);
    QVERIFY(!preferences->showCheckerboard());
    QCOMPARE(viewport->property("checkerboardEnabled").toBool(), false);
    QCOMPARE(panel->property("showTransparentGrid").toBool(), false);
    QKeyEvent repeated(QEvent::KeyPress, Qt::Key_F12, Qt::NoModifier, QString(), true);
    QCoreApplication::sendEvent(fixture.window, &repeated);
    QVERIFY(!preferences->showCheckerboard());
    QTest::keyClick(fixture.window, Qt::Key_F12);
    QVERIFY(preferences->showCheckerboard());
    QCOMPARE(viewport->property("checkerboardEnabled").toBool(), true);
    QCOMPARE(panel->property("showTransparentGrid").toBool(), true);
    QVERIFY(fixture.shell.actions.isEmpty());
}

void F4QuickViewSurfaceTests::keyBarF3UsesGalleryForMedia()
{
    auto scene = shellScene({}, 1);
    scene["keyBar"] = keyBarModel(12);
    QuickViewFixture fixture(scene, true);
    QVERIFY(fixture.window);
    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine);
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    auto *session = runtime->createExternalSession("keybar-f3");
    QVERIFY(session->applyExternalCatalog({
        QVariantMap{{"entryId", "photo"}, {"index", 0}, {"name", "photo.png"},
                    {"localPath", "/tmp/photo.png"}, {"isImage", true}},
        QVariantMap{{"entryId", "text"}, {"index", 1}, {"name", "test.txt"},
                    {"localPath", "/tmp/test.txt"}, {"isImage", false}}
    }, 1));
    QVERIFY(session->applyExternalState("photo", 0, {}, 1));
    fixture.gallery.showPanel(QUrl("qrc:/F4QtHost/qml/GalleryPanelHost.qml"), session);
    QTRY_VERIFY(visualItemWithObjectName(fixture.window->contentItem(), "embeddedGalleryPanel"));
    QQuickItem *button = nullptr;
    QTRY_VERIFY((button = visualItemWithObjectName(fixture.window->contentItem(), "key-bar-action-3")));
    QTRY_VERIFY(button->isVisible());
    QSignalSpy opened(&fixture.gallery, &TestGallery::requestOpen);
    const auto click = [&](Qt::KeyboardModifiers modifiers) {
        fixture.shell.clearKeyEvents();
        QTest::mouseClick(fixture.window, Qt::LeftButton, modifiers,
                          button->mapToScene(button->boundingRect().center()).toPoint());
    };
    click(Qt::NoModifier);
    QCOMPARE(opened.size(), 1);
    QCOMPARE(opened.first(), QVariantList({1, "photo", 0, true, qulonglong(1), false}));
    QVERIFY(fixture.shell.keyEvents.isEmpty());

    // The F-bar is clickable again before the deferred close removes the viewer.
    // Hold that window open in the test bridge and click twice in the same gap.
    for (int cycle = 0; cycle < 3; ++cycle) {
        session->setViewerOpen(true);
        fixture.gallery.showViewer(QUrl("qrc:/F4QtHost/qml/GalleryViewerHost.qml"), session);
        QQuickItem *viewer = nullptr;
        QTRY_VERIFY((viewer = fixture.item("embeddedGalleryViewer")));
        QVERIFY(QMetaObject::invokeMethod(viewer, "requestImmediateClose"));
        QTRY_COMPARE(fixture.window->property("galleryViewerProgress").toReal(), 0.0);
        for (int repeat = 0; repeat < 2; ++repeat) {
            click(Qt::NoModifier);
            QVERIFY(fixture.shell.keyEvents.isEmpty());
        }
        QCOMPARE(opened.size(), 1);
        session->setViewerOpen(false);
        fixture.gallery.showViewer(QUrl{});
        QTRY_COMPARE(opened.size(), 2);
        QCOMPARE(opened.takeLast(), opened.first());
        QVERIFY(fixture.shell.keyEvents.isEmpty());
    }

    click(Qt::ShiftModifier);
    QCOMPARE(opened.size(), 1);
    QCOMPARE(fixture.shell.keyEvents.size(), 2);
    QCOMPARE(fixture.shell.keyEvents.first().value("mods").toInt(), 0x10);
    QVERIFY(session->applyExternalState("text", 1, {}, 2));
    click(Qt::NoModifier);
    QCOMPARE(opened.size(), 1);
    QCOMPARE(fixture.shell.keyEvents.size(), 2);
    QCOMPARE(fixture.shell.keyEvents.first().value("vk").toInt(), 0x72);
}

void F4QuickViewSurfaceTests::quickViewRetainsViewerAcrossPresentationChanges()
{
    QTemporaryDir directory;
    const QString imagePath = directory.filePath("docked.png");
    QImage image(QSize(2400, 1600), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::cyan);
    QVERIFY(image.save(imagePath));
    QVariantMap dockView{{"id", "quick"}, {"side", 1}, {"sourceSide", 0},
        {"previewKind", "image"}, {"imageRenderer", "gallery"}, {"entryId", "image"},
        {"title", "Quick View"}, {"bottomHint", "legacy footer"}};
    QuickViewFixture fixture(shellScene({dockView}, 0), false, true);
    QVERIFY(fixture.window);
    QCOMPARE(fixture.window->devicePixelRatio(), qreal(1.75));
    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine);
    auto *session = runtime->createExternalSession("docked-presentation");
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    QVERIFY(session->applyExternalCatalog({QVariantMap{
        {"entryId", "image"}, {"index", 0}, {"name", "docked.png"},
        {"localPath", imagePath}, {"isDir", false}, {"isImage", true},
        {"size", QFileInfo(imagePath).size()}, {"mtimeNs", qint64(0)}
    }}, 1));
    QVERIFY(session->applyExternalState("image", 0, {}, 1));
    session->setViewerOpen(true);
    fixture.gallery.presentationState = 1;
    fixture.gallery.destinationSide = 1;
    fixture.gallery.quickView = {{"entryId", "image"}, {"active", false}};
    fixture.gallery.showViewer(QUrl("qrc:/F4QtHost/qml/GalleryViewerHost.qml"), session);
    QQuickItem *viewer = nullptr;
    QTRY_VERIFY((viewer = fixture.item("embeddedGalleryViewer")));
    auto *background = fixture.item("galleryViewerBackground");
    QVERIFY(background);
    QCOMPARE(background->property("color").value<QColor>(), viewer->property("backgroundColor").value<QColor>());
    auto *viewerHost = viewer->parentItem();
    QVERIFY(viewerHost);
    QTRY_VERIFY(!viewerHost->property("viewedFileSelected").toBool());
    QVERIFY(session->applyExternalState("image", 0, {"image"}, 2));
    QTRY_VERIFY(viewerHost->property("viewedFileSelected").toBool());
    QVERIFY(session->applyExternalState("image", 0, {}, 3));
    QTRY_VERIFY(!viewerHost->property("viewedFileSelected").toBool());
    auto *viewport = viewer->property("flickableArea").value<QQuickItem *>();
    QVERIFY(viewport);
    QTRY_VERIFY(viewport->property("imageTextureReady").toBool());
    QTRY_COMPARE(viewer->property("transitionProgress").toReal(), 1.0);
    auto *layer = fixture.item("galleryViewerLayer");
    QVERIFY(layer);
    QTRY_COMPARE(layer->property("fullProgress").toReal(), 0.0);
    auto *legacyTitle = fixture.item("quickViewTitle-1");
    QVERIFY(legacyTitle);
    QVERIFY(!legacyTitle->isVisible());
    QVERIFY(!fixture.item("quickViewFooterText-1")->isVisible());
    QCOMPARE(fixture.window->property("normalSurfaceOpacity").toReal(), 1.0);
#ifdef Q_OS_MACOS
    auto *keySink = qobject_cast<TestGrid *>(viewerHost->property("keySink").value<QObject *>());
    QVERIFY(keySink);
    QSignalSpy forwarded(keySink, &TestGrid::sendQtKeyEvent);
    const auto forwardQ = [&](int modifiers, bool down, bool expected) {
        const QVariantMap event{{"key", int(Qt::Key_Q)}, {"text", "q"}, {"modifiers", modifiers},
                                {"nativeScanCode", 0}, {"isAutoRepeat", false}};
        QVariant handled;
        QVERIFY(QMetaObject::invokeMethod(viewerHost, "handleKey", Q_RETURN_ARG(QVariant, handled),
                                         Q_ARG(QVariant, event), Q_ARG(QVariant, down)));
        QCOMPARE(handled.toBool(), expected);
    };
    forwardQ(Qt::ControlModifier, true, false); // Command+Q
    forwardQ(Qt::MetaModifier, true, true);    // Control+Q
    forwardQ(Qt::MetaModifier, false, true);
    QCOMPARE(forwarded.size(), 2);
    QCOMPARE(forwarded[0][0].toInt(), int(Qt::Key_Q));
    QCOMPARE(forwarded[0][3].toInt(), int(Qt::MetaModifier));
    QCOMPARE(forwarded[1][2].toBool(), false);
#endif
    QVERIFY(!viewer->hasActiveFocus());
    const auto validateEndpoint = [&] {
        QCOMPARE(fixture.item("embeddedGalleryViewer"), viewer);
        QVERIFY(session->viewerOpen());
        QVERIFY(layer->isVisible());
        QVERIFY(viewer->isVisible());
        QVERIFY(viewer->width() > 100 && viewer->height() > 100);
        QCOMPARE(viewer->property("transitionProgress").toReal(), 1.0);
        QCOMPARE(viewer->property("viewerContentVisible").toBool(), true);
        QVERIFY(viewport->property("hardwareSampling").isValid());
        QVERIFY(!viewport->property("hardwareSampling").toBool());
        auto *shader = fixture.item("galleryViewerImageShader");
        QVERIFY(shader);
        QVERIFY(!shader->property("hardwareSampling").toBool());
        QVERIFY(!fixture.item("galleryViewerCropShader")->property("hardwareSampling").toBool());
        QVERIFY(shader->property("pixelAligned").toBool());
        const auto origin = layer->mapToItem(fixture.window->contentItem(), QPointF());
        for (qreal value : {origin.x(), origin.y(), layer->width(), layer->height()})
            QVERIFY(qAbs(value * 1.75 - qRound(value * 1.75)) < 0.001);
        QCOMPARE(layer->mapToItem(fixture.window->contentItem(), QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(layer->mapToItem(fixture.window->contentItem(), QPointF(0, 1)) - origin, QPointF(0, 1));
        // Include every visible text/image leaf, not just the clip wrapper.
        const auto inspect = [&](auto &&self, QQuickItem *item) -> void {
            if (item->isVisible() && (item->property("renderType").isValid() || item->inherits("QQuickImage"))) {
                const auto p = item->mapToItem(fixture.window->contentItem(), QPointF());
                const auto details = QString("%1 physical=(%2,%3)").arg(item->objectName()).arg(p.x()*1.75).arg(p.y()*1.75);
                QVERIFY2(!item->objectName().isEmpty(), qPrintable(details));
                QVERIFY2(qAbs(p.x()*1.75-qRound(p.x()*1.75))<0.001, qPrintable(details));
                QVERIFY2(qAbs(p.y()*1.75-qRound(p.y()*1.75))<0.001, qPrintable(details));
                QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(1,0))-p, QPointF(1,0));
                QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(0,1))-p, QPointF(0,1));
            }
            for (auto *child : item->childItems()) self(self, child);
        };
        inspect(inspect, viewer);
    };
    validateEndpoint();
    for (int side : {0, 1}) {
        dockView["side"] = side;
        dockView["sourceSide"] = 1 - side;
        fixture.shell.setScene(shellScene({dockView}, 1 - side));
        fixture.gallery.destinationSide = side;
        if (side == 1) viewport->setProperty("rotationMode", 1);
        QTRY_VERIFY(!viewport->property("isRotating").toBool());
        emit fixture.gallery.viewerChanged();
        QCoreApplication::processEvents();
        auto *splitter = fixture.item("mainPanelSplitter");
        QVERIFY(splitter);
        QVERIFY(splitter->isEnabled());
        // The trailing half of the gutter overlaps the right Quick View.
        // Exercise the real mouse grab, including movement across the viewer.
        const QPoint grab = splitter->mapToScene(QPointF(
            splitter->width() * 0.75, splitter->height() / 2)).toPoint();
        const qreal beforeRatio = fixture.window->property("panelSplitRatio").toReal();
        QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, grab);
        QVERIFY2(splitter->property("dragging").toBool(), "docked viewer intercepted the panel splitter press");
        QTest::mouseMove(fixture.window, grab + QPoint(70, 0));
        QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, grab + QPoint(70, 0));
        QTRY_VERIFY(fixture.window->property("panelSplitRatio").toReal() > beforeRatio + 0.03);
        QVERIFY(!splitter->property("dragging").toBool());
        for (const auto &name : {"panelSplitterTrack", "panelSplitterLine"}) {
            auto *leaf = visualItemWithObjectName(splitter, name);
            QVERIFY(leaf);
            const auto origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
            for (const qreal physical : {origin.x()*1.75, origin.y()*1.75,
                                         leaf->width()*1.75, leaf->height()*1.75})
                QVERIFY2(qAbs(physical-qRound(physical)) < 0.001,
                         qPrintable(QString("%1 physical coordinate %2").arg(name).arg(physical)));
            QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
            QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
        }
        QVERIFY(fixture.window->grabWindow().save(QString(".diagnostics/quick-view-splitter-%1-175.png").arg(side)));
        QTest::mouseDClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
            splitter->mapToScene(QPointF(splitter->width() * 0.75, splitter->height()/2)).toPoint());
        QTRY_VERIFY(qAbs(fixture.window->property("panelSplitRatio").toReal()-0.5) < 0.001);
        validateEndpoint();
        QTest::mouseDClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
            viewport->mapToScene(QPointF(viewport->width()/2, viewport->height()/2)).toPoint());
        QTRY_COMPARE(fixture.gallery.presentationState, 3);
        QTRY_COMPARE(layer->property("fullProgress").toReal(), 1.0);
        validateEndpoint();
        // A custom absolute zoom survives both directions of the geometry change.
        QVERIFY(QMetaObject::invokeMethod(viewport, "zoomTo100", Q_ARG(QVariant, true)));
        QVERIFY(!viewport->property("hardwareSampling").toBool());
        QTRY_VERIFY(!viewport->property("viewportAnimationRunning").toBool());
        const qreal zoom = viewport->property("zoomScale").toReal();
        auto *imageItem = viewport->property("image").value<QQuickItem *>();
        QVERIFY(imageItem);
        const QPointF centerBefore((viewport->width()/2 - imageItem->x())/zoom,
                                   (viewport->height()/2 - imageItem->y())/zoom);
        QTest::mouseDClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
            viewport->mapToScene(QPointF(viewport->width()/2, viewport->height()/2)).toPoint());
        QTRY_COMPARE(fixture.gallery.presentationState, 1);
        QTRY_COMPARE(layer->property("fullProgress").toReal(), 0.0);
        QTRY_COMPARE(viewport->property("zoomScale").toReal(), zoom);
        const QPointF centerAfter((viewport->width()/2 - imageItem->x())/zoom,
                                  (viewport->height()/2 - imageItem->y())/zoom);
        const auto centerError = (centerAfter - centerBefore) * zoom * 1.75;
        qInfo() << "presentation physical center drift" << centerError;
        QVERIFY(qAbs(centerError.x()) <= 1.01 && qAbs(centerError.y()) <= 1.01);
        validateEndpoint();
        const QString capture = qEnvironmentVariable("F4_QUICKVIEW_TEST_CAPTURE");
        QImage rendered;
        if (fixture.window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software)
            QTRY_VERIFY(imageContainsColor(rendered = fixture.window->grabWindow(), Qt::cyan));
        else
            rendered = fixture.window->grabWindow();
        if (!capture.isEmpty()) QVERIFY(rendered.save(capture + QString("-%1.png").arg(side)));
    }
    fixture.gallery.expandQuickView();
    QTest::qWait(40);
    QVERIFY(viewport->property("hardwareSampling").toBool());
    QVERIFY(fixture.item("galleryViewerImageShader")->property("hardwareSampling").toBool());
    QVERIFY(!fixture.item("galleryViewerImageShader")->property("pixelAligned").toBool());
    QVERIFY(fixture.item("galleryViewerCropShader")->property("hardwareSampling").toBool());
    QVERIFY(!viewer->property("transitioning").toBool());
    fixture.gallery.collapseQuickView();
    QVERIFY(viewport->property("hardwareSampling").toBool());
    QVERIFY(!viewer->property("transitioning").toBool());
    QTRY_COMPARE(fixture.gallery.presentationState, 1);
    validateEndpoint();
    fixture.window->resize(937, 677);
    QTest::qWait(80);
    validateEndpoint();
    QVERIFY(session->applyExternalCatalog({QVariantMap{
        {"entryId", "missing"}, {"index", 0}, {"name", "missing.png"},
        {"localPath", directory.filePath("missing.png")}, {"isDir", false}, {"isImage", true}
    }}, 2));
    QVERIFY(session->applyExternalState("missing", 0, {}, 4));
    fixture.gallery.quickView["entryId"] = "missing";
    emit fixture.gallery.viewerChanged();
    auto *failure = fixture.item("galleryViewerLoadFailure");
    QVERIFY(failure);
    QTRY_VERIFY(failure->isVisible());
    QTest::qWait(300);
    validateEndpoint();
    const QString failureCapture = qEnvironmentVariable("F4_QUICKVIEW_TEST_CAPTURE");
    const auto failureFrame = fixture.window->grabWindow();
    if (fixture.window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software)
        QVERIFY2(!imageContainsColor(failureFrame, Qt::cyan), "Failed preview retained the previous image");
    if (!failureCapture.isEmpty()) QVERIFY(failureFrame.save(failureCapture + "-error.png"));
}

void F4QuickViewSurfaceTests::heldEnterCompletesGalleryTransitions()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath("held.png");
    QImage image(240, 160, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::cyan);
    QVERIFY(image.save(path));
    QuickViewFixture fixture(shellScene(), false, true);
    QVERIFY(fixture.window);
    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine);
    QVERIFY(runtime);
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    auto *session = runtime->createExternalSession("held-enter");
    QVERIFY(session);
    QVERIFY(session->applyExternalCatalog({QVariantMap{
        {"entryId", "image"}, {"index", 0}, {"name", "held.png"},
        {"localPath", path}, {"isImage", true}, {"size", QFileInfo(path).size()},
    }}, 1));
    QVERIFY(session->applyExternalState("image", 0, {}, 1));
    const QUrl url("qrc:/F4QtHost/qml/GalleryViewerHost.qml");
    for (auto key : {Qt::Key_Return, Qt::Key_Enter}) {
        session->setViewerOpen(true);
        fixture.gallery.showViewer(url, session);
        QQuickItem *viewer = fixture.item("embeddedGalleryViewer");
        QVERIFY(viewer);
        viewer->forceActiveFocus();
        QSignalSpy closed(viewer, SIGNAL(closeCompleted()));
        // The open endpoint can fall between two OS repeat ticks.
        auto *host = viewer->parentItem();
        QVERIFY(host);
        QVERIFY(!host->property("fullyOpen").toBool());
        QSignalSpy endpoints(host, SIGNAL(fullyOpenChanged()));
        QVERIFY(endpoints.isValid());
        // Repeat during startup, throughout both animations and in the gap
        // before the shell unloads the closed viewer.
        for (int tick = 0; tick < 60 && closed.isEmpty(); ++tick) {
            QKeyEvent repeat(QEvent::KeyPress, key, Qt::NoModifier, QString(), true);
            QCoreApplication::sendEvent(fixture.window, &repeat);
            QVERIFY(!endpoints.isEmpty() || !viewer->property("completingClose").toBool());
            QTest::qWait(20);
        }
        QCOMPARE(closed.count(), 1);
        QCOMPARE(endpoints.count(), 2);
        QCOMPARE(viewer->property("transitionProgress").toReal(), 0.0);
        QVERIFY(!viewer->property("viewerContentVisible").toBool());
        QKeyEvent tail(QEvent::KeyPress, key, Qt::NoModifier, QString(), true);
        QCoreApplication::sendEvent(fixture.window, &tail);
        QVERIFY(!viewer->property("completingClose").toBool());
        fixture.gallery.showViewer(QUrl{});
        session->setViewerOpen(false);
        QTRY_VERIFY(!fixture.item("embeddedGalleryViewer"));
        QCOMPARE(fixture.window->property("normalSurfaceOpacity").toReal(), 1.0);
    }

    // Release during the next open. The final image must actually render.
    session->setViewerOpen(true);
    fixture.gallery.showViewer(url, session);
    QQuickItem *viewer = fixture.item("embeddedGalleryViewer");
    QVERIFY(viewer);
    viewer->forceActiveFocus();
    QSignalSpy closed(viewer, SIGNAL(closeCompleted()));
    QTRY_COMPARE(viewer->property("transitionProgress").toReal(), 1.0);
    QVERIFY(viewer->property("viewerContentVisible").toBool());
    auto *viewport = viewer->property("flickableArea").value<QQuickItem *>();
    QVERIFY(viewport);
    QTRY_VERIFY(viewport->property("imageTextureReady").toBool());
    if (fixture.window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
        // Allow color management to map the cyan source into the display gamut.
        QColor center;
        const auto imageVisible = [&] {
            const auto frame = fixture.window->grabWindow();
            if (frame.isNull()) return false;
            center = frame.pixelColor(frame.rect().center());
            return center.alpha() == 255 && center.red() < 150
                && center.green() > 200 && center.blue() > 200;
        };
        QTRY_VERIFY2(imageVisible(), qPrintable(center.name(QColor::HexArgb)));
    }
    QTest::keyClick(fixture.window, Qt::Key_Return);
    QTRY_COMPARE(closed.count(), 1);
}

void F4QuickViewSurfaceTests::cachedGalleryViewerCentersFirstNativeZoomAt175Percent()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QSize sourceSize(1396, 768);
    const QString imagePath = directory.filePath(QStringLiteral("cached-viewer.png"));
    QImage image(sourceSize, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::cyan);
    QVERIFY(image.save(imagePath));

    QuickViewFixture fixture(shellScene(), false, true);
    QVERIFY(fixture.window);
    fixture.window->resize(2194, 1186);
    QCoreApplication::processEvents();
    const qreal dpr = fixture.window->devicePixelRatio();
    QCOMPARE(dpr, qreal(1.75));
    auto *layer = fixture.item(QStringLiteral("galleryViewerLayer"));
    QVERIFY(layer);
    QTRY_VERIFY(layer->width() > 2000 && layer->height() > 1000);

    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine);
    QVERIFY(runtime);
    auto *session = runtime->createExternalSession(
        QStringLiteral("cached-host-viewer-dpr"));
    QVERIFY(session);
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    QVERIFY(session->applyExternalCatalog({QVariantMap{
        {QStringLiteral("entryId"), QStringLiteral("cached-image")},
        {QStringLiteral("index"), 0},
        {QStringLiteral("name"), QStringLiteral("cached-viewer.png")},
        {QStringLiteral("localPath"), imagePath},
        {QStringLiteral("isDir"), false},
        {QStringLiteral("isImage"), true},
        {QStringLiteral("selected"), false},
        {QStringLiteral("size"), QFileInfo(imagePath).size()},
        {QStringLiteral("mtimeNs"), qint64(0)},
    }}, 1));
    QVERIFY(session->applyExternalState(QStringLiteral("cached-image"), 0, {}, 1));
    session->setViewerOpen(true);
    // Warm the exact fit request before the real shell Loader attaches the
    // session. Its synchronous tier publication must see the final host DPR.
    session->requestViewer(qCeil(layer->width() * dpr),
                           qCeil(layer->height() * dpr));
    QTRY_COMPARE_WITH_TIMEOUT(session->viewerSourceLevel(), 1, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(session->imageOriginalSizeAt(0), sourceSize, 5000);
    const QUrl cachedFit = session->viewerSource();
    QVERIFY(!cachedFit.isEmpty());

    fixture.gallery.showViewer(
        QUrl(QStringLiteral("qrc:/F4QtHost/qml/GalleryViewerHost.qml")), session);
    QQuickItem *viewer = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((viewer = fixture.item(
        QStringLiteral("embeddedGalleryViewer"))), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(viewer->property("transitionProgress").toReal(), 1.0,
                             5000);
    QTRY_VERIFY_WITH_TIMEOUT(!viewer->property("transitioning").toBool(), 5000);
    auto *viewport = viewer->property("flickableArea").value<QQuickItem *>();
    QVERIFY(viewport);
    QTRY_VERIFY(viewport->property("imageTextureReady").toBool());
    QCOMPARE(viewport->property("devicePixelRatio").toReal(), dpr);
    QCOMPARE(session->viewerSource(), cachedFit);
    QCOMPARE(session->viewerSourceLevel(), 1);
    const QSizeF initialLogicalSize = viewport->property("originalSize").toSizeF();

    // Exercise the first actual '*' press; a second press would conceal the
    // stale logical dimensions by recalculating the already-loaded native tier.
    viewer->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_Asterisk);
    QVERIFY(!viewport->property("hardwareSampling").toBool());
    QTRY_COMPARE_WITH_TIMEOUT(session->viewerSourceLevel(), 2, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!viewport->property("viewportAnimationRunning").toBool(),
                            5000);
    QTRY_COMPARE_WITH_TIMEOUT(viewport->property("zoomScale").toReal(), 1.0, 5000);
    auto *native = fixture.item(QStringLiteral("galleryViewerNativeImage"));
    auto *shader = fixture.item(QStringLiteral("galleryViewerImageShader"));
    QVERIFY(native);
    QVERIFY(shader);
    QTRY_COMPARE_WITH_TIMEOUT(native->property("status").toInt(), 1, 5000);
    QCoreApplication::processEvents();

    const QRectF imageRect = shader->mapRectToItem(viewport, shader->boundingRect());
    const QPointF center = imageRect.center();
    const QPointF expectedCenter(viewport->width() / 2, viewport->height() / 2);
    const QPointF centerError = (center - expectedCenter) * dpr;
    const QSizeF finalLogicalSize = viewport->property("originalSize").toSizeF();
    const QString details = QStringLiteral(
        "[FIX:viewer-first-native-center] dpr=%1 cachedLogical=%2x%3 "
        "nativeLogical=%4x%5 imageCenter=(%6,%7) viewportCenter=(%8,%9) "
        "physicalCenterError=(%10,%11)")
        .arg(dpr).arg(initialLogicalSize.width()).arg(initialLogicalSize.height())
        .arg(finalLogicalSize.width()).arg(finalLogicalSize.height())
        .arg(center.x()).arg(center.y()).arg(expectedCenter.x()).arg(expectedCenter.y())
        .arg(centerError.x()).arg(centerError.y());
    qInfo().noquote() << details;
    QVERIFY2(qAbs(centerError.x()) <= 0.501 && qAbs(centerError.y()) <= 0.501,
             qPrintable(details));
    QVERIFY2(qAbs(finalLogicalSize.width() * dpr - sourceSize.width()) < 0.001,
             qPrintable(details));
    QVERIFY2(qAbs(finalLogicalSize.height() * dpr - sourceSize.height()) < 0.001,
             qPrintable(details));
    QCOMPARE(initialLogicalSize, finalLogicalSize);
    QVERIFY2(qAbs(imageRect.width() * dpr - sourceSize.width()) < 0.001,
             qPrintable(details));
    QVERIFY2(qAbs(imageRect.height() * dpr - sourceSize.height()) < 0.001,
             qPrintable(details));
    const QPointF origin = shader->mapToItem(fixture.window->contentItem(), QPointF());
    for (qreal coordinate : {origin.x() * dpr, origin.y() * dpr})
        QVERIFY2(qAbs(coordinate - qRound(coordinate)) < 0.001, qPrintable(details));
    QCOMPARE(shader->mapToItem(fixture.window->contentItem(), QPointF(1, 0)) - origin,
             QPointF(1, 0));
    QCOMPARE(shader->mapToItem(fixture.window->contentItem(), QPointF(0, 1)) - origin,
             QPointF(0, 1));
}

void F4QuickViewSurfaceTests::expandedViewerKeepsWorkspaceChromeAccessible()
{
    QVariantMap scene = shellScene();
    scene.insert("workspaceTabs", QVariantMap{
        {"visible", true}, {"activeIndex", 0},
        {"tabs", QVariantList{
            QVariantMap{{"id", "workspace-tab-1"}, {"text", "Photos"},
                        {"index", 0}, {"action", "workspace.activate"},
                        {"number", 1}, {"surfaceKind", "panels"},
                        {"active", true}, {"closable", true}},
            QVariantMap{{"id", "workspace-tab-2"}, {"text", "Other"},
                        {"index", 1}, {"action", "workspace.activate"},
                        {"number", 2}, {"surfaceKind", "panels"},
                        {"active", false}, {"closable", true}}}},
        {"newTab", QVariantMap{}}, {"counter", QVariantMap{}}
    });
    QTemporaryDir directory;
    QFile viewerFile(directory.filePath("Viewer.qml"));
    QVERIFY(viewerFile.open(QIODevice::WriteOnly));
    viewerFile.write(R"QML(import QtQuick
Rectangle {
    color: "#e01080"
    property var session
    property var sourcePanel
    property var bridge
    property var keySink
    property var theme
    property bool surfaceActive
    property real devicePixelRatio
    property real surfaceProgress: 1
    property string tabTitle: "roof.jpg — 25%"
    property bool viewedFileSelected: false
    MouseArea { anchors.fill: parent }
})QML");
    viewerFile.close();
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    auto *originalTab = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "workspace-tab-1");
    QVERIFY(originalTab);
    const qreal folderWidth = originalTab->width();
    fixture.gallery.showViewer(QUrl::fromLocalFile(viewerFile.fileName()));
    QTRY_COMPARE(fixture.window->property("galleryViewerProgress").toReal(), 1.0);
    auto *title = visualItemWithObjectNamePrefix(fixture.window->contentItem(),
                                                "workspace-tab-title-workspace-tab-1");
    QVERIFY(title);
    QTRY_COMPARE(title->property("text").toString(), QString("roof.jpg — 25%"));
    // Switching from panels to the viewer must update both title and width
    // immediately, with no partially faded title or delayed width change.
    QCOMPARE(title->opacity(), 1.0);
    const qreal viewerWidth = originalTab->width();
    QVERIFY(viewerWidth > folderWidth);
    QTest::qWait(220);
    QCOMPARE(originalTab->width(), viewerWidth);
    QCOMPARE(title->opacity(), 1.0);
    const auto *closeLeaf = visualItemWithObjectNamePrefix(fixture.window->contentItem(),
                                                          "workspace-close-workspace-tab-1");
    QVERIFY(closeLeaf);
    const qreal closeInset = originalTab->width() - closeLeaf->x() - closeLeaf->width();
    QVERIFY(qAbs(closeInset - 8) <= 1 / fixture.window->devicePixelRatio());
    auto *outerLoader = fixture.item("galleryViewerLayer");
    auto *innerLoader = outerLoader->property("item").value<QObject *>();
    QVERIFY(innerLoader);
    auto *viewer = innerLoader->property("item").value<QObject *>();
    QVERIFY(viewer);
    auto *indicator = visualItemWithObjectName(fixture.window->contentItem(), "workspace-tab-indicator-0");
    auto *otherIndicator = visualItemWithObjectName(fixture.window->contentItem(), "workspace-tab-indicator-1");
    QVERIFY(indicator && otherIndicator);
    QVERIFY(!indicator->isVisible());
    viewer->setProperty("viewedFileSelected", true);
    QTRY_VERIFY(indicator->isVisible());
    QCOMPARE(indicator->width(), originalTab->width() - 12);
    QCOMPARE(indicator->height(), qreal(2));
    QCOMPARE(indicator->y(), originalTab->height() - 4);
    QCOMPARE(indicator->property("color").value<QColor>(), QColor("#e5bd58"));
    QVERIFY(!otherIndicator->isVisible());
    viewer->setProperty("viewedFileSelected", false);
    QTRY_VERIFY(!indicator->isVisible());
    viewer->setProperty("viewedFileSelected", true);
    viewer->setProperty("surfaceProgress", 0.5);
    QTRY_COMPARE(fixture.window->property("normalSurfaceOpacity").toReal(), 0.5);
    auto *splitter = fixture.item("mainPanelSplitter");
    QVERIFY(splitter);
    QVERIFY(splitter->isVisible());
    QVERIFY(!splitter->isEnabled());
    QVERIFY(splitter->z() < outerLoader->z());
    for (int side : {0, 1}) {
        auto *status = fixture.item(QString("panelStatus-%1").arg(side));
        QVERIFY(status);
        QVERIFY(status->isVisible());
    }
    viewer->setProperty("surfaceProgress", 1.0);
    viewer->setProperty("tabTitle", "next.jpg — 100%");
    QTRY_COMPARE(title->property("text").toString(), QString("next.jpg — 100%"));
    QCOMPARE(title->opacity(), 1.0);
    QTRY_VERIFY(visualItemWithText(fixture.window->contentItem(), "Other"));
    QTest::qWait(50);
    const auto origin = title->mapToItem(fixture.window->contentItem(), QPointF{});
    const qreal titleDpr = fixture.window->devicePixelRatio();
    for (qreal coordinate : {origin.x(), origin.y()})
        QVERIFY(qAbs(coordinate * titleDpr - qRound64(coordinate * titleDpr)) < .001);
    QCOMPARE(title->mapToItem(fixture.window->contentItem(), QPointF(1,0)) - origin, QPointF(1,0));
    QCOMPARE(title->mapToItem(fixture.window->contentItem(), QPointF(0,1)) - origin, QPointF(0,1));
    fixture.gallery.showViewer(QUrl{});
    QTRY_COMPARE(title->property("text").toString(), QString("Photos"));
    QTRY_VERIFY(!indicator->isVisible());
    QCOMPARE(title->opacity(), 1.0);
    QCOMPARE(originalTab->width(), folderWidth);
    QTest::qWait(220);
    QCOMPARE(originalTab->width(), folderWidth);
    fixture.gallery.showViewer(QUrl::fromLocalFile(viewerFile.fileName()));
    QTRY_COMPARE(fixture.window->property("galleryViewerProgress").toReal(), 1.0);
    auto *layer = fixture.item("galleryViewerLayer");
    auto *tabs = fixture.item("workspaceBar");
    auto *second = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "workspace-tab-2");
    QVERIFY(layer && tabs && second);
    QVERIFY(QMetaObject::invokeMethod(tabs, "beginWorkspaceDrag"));
    QCOMPARE(tabs->property("dragSourceWorkspace").toString(), QString("workspace-tab-1"));
    auto *first = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "workspace-tab-1");
    QVERIFY(first);
    QVERIFY(!first->property("dragSourceHighlighted").toBool());
    // Simulate the active destination changing while preserving the source ID.
    auto tabModel = scene.value("workspaceTabs").toMap();
    auto models = tabModel.value("tabs").toList();
    auto a = models[0].toMap(); a["active"] = false; models[0] = a;
    auto b = models[1].toMap(); b["active"] = true; models[1] = b;
    tabModel["tabs"] = models; tabModel["activeIndex"] = 1;
    auto destinationScene = scene;
    destinationScene["workspaceTabs"] = tabModel;
    fixture.shell.setScene(destinationScene);
    QTRY_VERIFY((first = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "workspace-tab-1"))
                && first->property("dragSourceHighlighted").toBool());
    second = visualItemWithObjectNamePrefix(fixture.window->contentItem(), "workspace-tab-2");
    QVERIFY(second);
    QCOMPARE(first->property("color").value<QColor>(), QColor("#245c38"));
    QVERIFY(!second->property("dragSourceHighlighted").toBool());
    auto *root = fixture.window->contentItem();
    const qreal dpr = fixture.window->devicePixelRatio();
    const QRectF viewerRect = layer->mapRectToItem(root, layer->boundingRect());
    QVERIFY(viewerRect.top() > 0);
    QVERIFY(layer->clip());
    const auto verifyLeaf = [root, dpr](QQuickItem *leaf) {
        QVERIFY(leaf);
        const QPointF origin = leaf->mapToItem(root, QPointF{});
        for (qreal coordinate : {origin.x(), origin.y()}) {
            const qreal physical = coordinate * dpr;
            QVERIFY2(qAbs(physical - qRound(physical)) < 0.001,
                     qPrintable(QStringLiteral("%1: %2 physical px")
                         .arg(leaf->objectName()).arg(physical, 0, 'f', 6)));
        }
        QCOMPARE(leaf->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1));
        QVERIFY(leaf->opacity() > 0.0);
        for (auto *item = leaf->parentItem(); item; item = item->parentItem())
            QCOMPARE(item->opacity(), 1.0);
    };
    for (const QString &id : {QStringLiteral("workspace-tab-1"),
                              QStringLiteral("workspace-tab-2")}) {
        verifyLeaf(visualItemWithObjectNamePrefix(root, "workspace-tab-title-" + id));
        verifyLeaf(visualItemWithObjectNamePrefix(root, "workspace-tab-number-" + id));
        verifyLeaf(visualItemWithObjectNamePrefix(root, "workspace-tab-icon-" + id));
    }
    const QImage rendered = fixture.window->grabWindow();
    QVERIFY(!rendered.isNull());
    QVERIFY(rendered.save(directory.filePath("viewer-chrome.png")));
    const QString capturePath = qEnvironmentVariable("F4_VIEWER_CHROME_CAPTURE");
    if (!capturePath.isEmpty())
        QVERIFY(rendered.save(capturePath));
    tabs->setProperty("dragSourceWorkspace", QString());
    QVERIFY(!first->property("dragSourceHighlighted").toBool());
    fixture.shell.setScene(scene);
    QTRY_VERIFY((second = visualItemWithObjectNamePrefix(root, "workspace-tab-2"))
                && !second->property("current").toBool());
    QTest::qWait(100); // settle the restored tab row before mouse hit testing
    const auto center = second->mapToItem(root, second->boundingRect().center());
    QVERIFY(center.y() < viewerRect.top());
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, center.toPoint());
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(),
             QStringLiteral("workspace.activate"));
    QCOMPARE(fixture.shell.actions.last().value("index").toInt(), 1);
    // Expanded windowed viewing retains tabs; actual fullscreen must occupy
    // the entire content area, and leaving fullscreen must restore the chrome.
    fixture.window->showFullScreen();
    QTRY_COMPARE(fixture.window->visibility(), QWindow::FullScreen);
    QTRY_VERIFY(!tabs->isVisible());
    QTRY_COMPARE(layer->mapToItem(root, QPointF()), QPointF());
    QTRY_COMPARE(layer->size(), QSizeF(qRound(root->width() * dpr) / dpr,
                                         qRound(root->height() * dpr) / dpr));
    qInfo() << "[FIX:gallery-fullscreen] viewer rect"
            << layer->mapRectToItem(root, layer->boundingRect())
            << "DPR" << dpr << "tabs visible" << tabs->isVisible();
    QTest::qWait(100);
    const auto fullscreenCapture = fixture.window->grabWindow();
    QVERIFY(!fullscreenCapture.isNull());
    QCOMPARE(fullscreenCapture.pixelColor(fullscreenCapture.width()/2, 0), QColor("#e01080"));
    QVERIFY(fullscreenCapture.save(QStringLiteral("/tmp/f4-gallery-fullscreen-175.png")));
    fixture.window->showNormal();
    QTRY_VERIFY(tabs->isVisible());
    QTRY_VERIFY(layer->mapToItem(root, QPointF()).y() > 0);
    QTest::qWait(100); // settle the restored row's deferred pixel correction
    for (const QString &id : {QStringLiteral("workspace-tab-1"),
                              QStringLiteral("workspace-tab-2")}) {
        verifyLeaf(visualItemWithObjectNamePrefix(root, "workspace-tab-title-" + id));
        verifyLeaf(visualItemWithObjectNamePrefix(root, "workspace-tab-number-" + id));
        verifyLeaf(visualItemWithObjectNamePrefix(root, "workspace-tab-icon-" + id));
    }
}

void F4QuickViewSurfaceTests::workspaceDragReordersGroups()
{
    auto scene = shellScene();
    QVariantList tabs;
    for (int i = 1; i <= 5; ++i) {
        tabs.append(QVariantMap{{"id", QString("workspace-tab-%1").arg(i)}, {"number", i},
            {"text", QString("Tab %1").arg(i)}, {"index", i - 1}, {"active", i == 2},
            {"groupId", i <= 3 ? "a" : "b"}, {"action", "workspace.activate"},
            {"surfaceKind", i == 1 || i == 4 ? "panels" : "viewer"}});
    }
    scene["workspaceTabs"] = QVariantMap{{"visible", true}, {"tabs", tabs}};
    QuickViewFixture fixture(scene, true, true);
    auto *window = fixture.window;
    QVERIFY(window);
    window->resize(1200, 620);
    const auto tab = [&](int n) {
        return visualItemWithObjectName(window->contentItem(), QString("workspace-tab-%1").arg(n));
    };
    QTRY_VERIFY(tab(5) && tab(5)->isVisible());
    QTest::qWait(60);
    const auto center = [&](int n) { return tab(n)->mapToScene(tab(n)->boundingRect().center()).toPoint(); };
    const QPoint start = center(2), end = center(4), left = center(1), right = center(3);
    const auto drag = [&](bool detach) {
        const auto physicalOrigin = [&](int n) {
            return tab(n)->mapToScene({}) * window->devicePixelRatio();
        };
        const auto leftOrigin = physicalOrigin(1);
        const auto pressedOrigin = physicalOrigin(2);
        const auto rightOrigin = physicalOrigin(3);
        const int neighbor = detach ? 3 : 4;
        const int neighborStart = center(neighbor).x();
        const int shift = detach ? center(3).x() - start.x() : center(4).x() - left.x();
        const int destination = start.x() + center(5).x() - center(detach ? 2 : 3).x();
        fixture.shell.clearActions();
        QTest::mousePress(window, Qt::LeftButton, detach ? Qt::ControlModifier : Qt::NoModifier, start);
        QVERIFY(fixture.shell.actions.isEmpty());
        QTest::mouseMove(window, start + QPoint(25, 0));
        QTest::mouseMove(window, end);
        QTest::qWait(55);
        QVERIFY(fixture.shell.actions.isEmpty());
        QCOMPARE(center(2), end);
        QCOMPARE(tab(2)->property("color").value<QColor>().alpha(), 255);
        QVERIFY(center(neighbor).x() < neighborStart);
        QVERIFY(center(neighbor).x() > neighborStart - shift);
        if (!detach) {
            // Rounding each logical center to a QPoint before subtraction
            // can give different deltas for a rigid group at fractional DPR.
            const auto displacement = physicalOrigin(2) - pressedOrigin;
            QVERIFY((physicalOrigin(1) - leftOrigin - displacement).manhattanLength() < .001);
            QVERIFY((physicalOrigin(3) - rightOrigin - displacement).manhattanLength() < .001);
        } else {
            QCOMPARE(center(1), left);
            QVERIFY(center(3).x() < right.x());
        }
        const auto origin = tab(2)->mapToScene({}) * window->devicePixelRatio();
        QVERIFY((origin - QPointF(origin.toPoint())).manhattanLength() < .001);
        QVERIFY(!window->grabWindow().isNull());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, end);
        QTest::qWait(55);
        QVERIFY(center(2).x() >= qMin(end.x(), destination) - 1);
        QVERIFY(center(2).x() <= qMax(end.x(), destination) + 1);
        if (detach)
            QVERIFY(center(2).x() > end.x() && center(2).x() < destination);
        QTRY_COMPARE(fixture.shell.actions.size(), 1);
        const auto action = fixture.shell.actions.first();
        QCOMPARE(action.value("action").toString(), QString("workspace.move"));
        QCOMPARE(action.value("target").toString(), QString("workspace-tab-2"));
        QCOMPARE(action.value("anchor").toString(), QString("workspace-tab-5"));
        QCOMPARE(action.value("after").toBool(), true);
        QCOMPARE(action.value("detach").toBool(), detach);
        QVERIFY(qAbs(center(2).x() - destination) <= 1);
        // Simulate the core acknowledging the new order, then restore the fixture.
        QVariantList moved;
        for (int n : (detach ? QList<int>{1,3,4,5,2} : QList<int>{4,5,1,2,3})) {
            auto item = tabs[n - 1].toMap();
            item["index"] = int(moved.size());
            item["number"] = int(moved.size()) + 1;
            if (detach && n == 2)
                item.remove("groupId");
            moved.append(item);
        }
        auto updated = scene;
        updated["workspaceTabs"] = QVariantMap{{"visible", true}, {"tabs", moved}};
        fixture.shell.setScene(updated);
        QTest::qWait(50);
        QVERIFY(qAbs(center(2).x() - destination) <= 1);
        auto *number = visualItemWithObjectName(window->contentItem(), "workspace-tab-number-workspace-tab-1");
        QVERIFY(number);
        QCOMPARE(number->property("text").toString(), detach ? QStringLiteral("1") : QStringLiteral("3"));
        fixture.shell.setScene(scene);
        QTRY_COMPARE(center(2), start);
    };
    drag(false);
    drag(true);
    fixture.shell.clearActions();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, start);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("action").toString(), QString("workspace.activatePrevious"));
    fixture.shell.clearActions();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, left);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("action").toString(), QString("workspace.activate"));

    for (int i = 6; i <= 23; ++i)
        tabs.append(QVariantMap{{"id", QString("workspace-tab-%1").arg(i)}, {"number", i},
            {"text", QString("Workspace %1").arg(i)}, {"index", i - 1}, {"surfaceKind", "panels"}});
    scene["workspaceTabs"] = QVariantMap{{"visible", true}, {"tabs", tabs}};
    fixture.shell.setScene(scene);
    auto *viewport = fixture.item("workspaceTabViewport");
    QVERIFY(viewport);
    QTRY_VERIFY(tab(23) && viewport->property("maximumX").toReal() > 0);
    QTest::qWait(60);
    fixture.shell.clearActions();
    const QPoint edge = viewport->mapToScene({viewport->width() - 6, viewport->height() / 2}).toPoint();
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, center(2));
    QTest::mouseMove(window, edge);
    QTRY_VERIFY(viewport->property("contentX").toReal() > 60);
    QVERIFY(qAbs(center(2).x() - edge.x()) <= 1);
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, edge);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("action").toString(), QString("workspace.move"));
}

void F4QuickViewSurfaceTests::workspaceGroupStripes()
{
    auto scene = shellScene();
    QVariantList tabs;
    const auto append = [&](const QString &group, const QString &title, const QString &kind) {
        const int n = tabs.size() + 1;
        tabs.append(QVariantMap{{"id", QString("tab-%1").arg(n)}, {"number", n},
            {"text", title}, {"active", n == 1}, {"groupId", group},
            {"surfaceKind", kind}, {"closable", true}});
    };
    append("a", "Downloads", "panels");
    append("a", "notes.txt", "viewer");
    append("a", "main.go", "editor");
    append("b", "Projects", "panels");
    append("b", "Folder size", "dialog");
    append("", "Desktop", "panels");
    scene["workspaceTabs"] = QVariantMap{{"visible", true}, {"tabs", tabs}};
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    fixture.window->resize(1320, 620);
    const auto dpr = fixture.window->devicePixelRatio();
    const auto item = [&](const QString &name) {
        return visualItemWithObjectName(fixture.window->contentItem(), name);
    };
    const auto stripe = [&](int n) { return item(QString("tab-%1-groupStripe").arg(n)); };
    QTRY_VERIFY(stripe(6) && stripe(1) && stripe(1)->isVisible());
    QTest::qWait(80);
    const auto color = [&](int n) { return stripe(n)->property("color").value<QColor>(); };
    const QColor first = color(1), second = color(4);
    QCOMPARE(first, QColor("#76b9ef"));
    QCOMPARE(second, QColor("#eda865"));
    QCOMPARE(first, color(2));
    QCOMPARE(first, color(3));
    QVERIFY(first != second);
    QCOMPARE(second, color(5));
    QVERIFY(!stripe(6)->isVisible());
    QCOMPARE(item("tab-4")->property("tabIconName").toString(), QString("panels-top-left"));
    QCOMPARE(item("tab-5")->property("tabIconName").toString(), QString("app-window"));
    auto *dialogIcon = item("workspace-tab-icon-tab-5");
    QVERIFY(dialogIcon);
    const auto origin = dialogIcon->mapToScene({});
    const auto pixel = origin * dpr;
    QVERIFY((pixel - QPointF(pixel.toPoint())).manhattanLength() < .001);
    QCOMPARE(dialogIcon->mapToScene({1, 0}) - origin, QPointF(1, 0));
    QCOMPARE(dialogIcon->mapToScene({0, 1}) - origin, QPointF(0, 1));
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    for (int n = 1; n <= 5; ++n) {
        const auto *bar = stripe(n);
        QVERIFY(bar && bar->isVisible());
        const auto pos = bar->mapToScene({}) * dpr;
        const auto end = bar->mapToScene({bar->width(), bar->height()}) * dpr;
        for (auto v : {pos.x(), pos.y(), end.x(), end.y()})
            QVERIFY2(qAbs(v - qRound(v)) < .001, qPrintable(QString::number(v, 'f', 5)));
        QVERIFY(pos.y() > 0 && end.y() < bar->parentItem()->mapToScene({}).y() * dpr);
        const int y = qRound((pos.y() + end.y()) / 2);
        for (int x = qRound(pos.x()); x < qRound(end.x()); ++x)
            QCOMPARE(capture.pixelColor(x, y), color(n));
        if (n == 1 || n == 2 || n == 4)
            QCOMPARE(qRound(end.x()), qRound(stripe(n + 1)->mapToScene({}).x() * dpr));
    }
    if (qEnvironmentVariableIsSet("F4_CAPTURE_TAB_GROUPS"))
        QVERIFY(capture.copy(0, 0, capture.width(), qRound(45 * dpr)).save("/tmp/f4-group-tabs.png"));

    auto *divider = item("tab-3-divider");
    QVERIFY(divider);
    const auto physicalX = [dpr](QQuickItem *it, qreal x) {
        return it->mapToScene({x, 0}).x() * dpr;
    };
    const qreal left = physicalX(divider, 0);
    const qreal right = physicalX(divider, divider->width());
    const int gap = qRound(divider->width() * dpr);
    QVERIFY(qAbs(left - qRound(left)) < .001);
    QCOMPARE(qRound(left - physicalX(stripe(3), stripe(3)->width())), gap);
    QCOMPARE(qRound(physicalX(stripe(4), 0) - right), gap);
    const int sampleY = qRound(stripe(3)->mapToScene({0, stripe(3)->height() / 2}).y() * dpr);
    for (int x = qRound(left) - gap; x < qRound(right) + gap; ++x) {
        QVERIFY2(capture.pixelColor(x, sampleY) != first, qPrintable(QString("stripe extends to x=%1 before divider at %2").arg(x).arg(left)));
        QVERIFY(capture.pixelColor(x, sampleY) != second);
    }
    const auto update = [&] {
        scene["workspaceTabs"] = QVariantMap{{"visible", true}, {"tabs", tabs}};
        fixture.shell.setScene(scene);
    };
    // Closing a group frees its slot without recoloring the remaining tabs.
    const auto initialTabs = tabs;
    tabs.removeAt(2);
    tabs.removeAt(1);
    update();
    QTRY_VERIFY(!stripe(1)->isVisible());
    QCOMPARE(color(4), second);
    tabs = initialTabs;
    update();
    QTRY_COMPARE(color(1), first);
    QCOMPARE(color(4), second);
    tabs.swapItemsAt(1, 5);
    update();
    QTRY_VERIFY(!stripe(1)->property("joinsRight").toBool());
    QCOMPARE(color(2), first);
    tabs.removeAt(4);
    update();
    QTRY_VERIFY(!stripe(4)->isVisible());
    QCOMPARE(color(3), first);
    for (int i = 0; i < 10; ++i) {
        append(QString::number(i), "Panel", "panels");
        append(QString::number(i), "File", "viewer");
    }
    update();
    QTRY_VERIFY(stripe(25) && stripe(25)->isVisible());
    QSet<QRgb> colors{first.rgb()};
    for (int n = 7; n <= 25; n += 2)
        colors.insert(color(n).rgb());
    QCOMPARE(colors.size(), 11);
}

void F4QuickViewSurfaceTests::workspaceTabTextParentsStayOnPhysicalPixelGrid()
{
    QVariantMap scene = shellScene();
    scene.insert(QStringLiteral("workspaceTabs"), QVariantMap{
        {QStringLiteral("visible"), true},
        {QStringLiteral("activeIndex"), 0},
        {QStringLiteral("tabs"), QVariantList{
             QVariantMap{
                 {QStringLiteral("id"), QStringLiteral("workspace-tab-1")},
                 {QStringLiteral("text"), QStringLiteral("system32 — system32")},
                 {QStringLiteral("number"), 1},
                 {QStringLiteral("surfaceKind"), QStringLiteral("panels")},
                 {QStringLiteral("active"), true},
                 {QStringLiteral("closable"), true},
             },
         }},
        {QStringLiteral("newTab"), QVariantMap{
             {QStringLiteral("id"), QStringLiteral("workspace-new")},
             {QStringLiteral("visible"), true},
             {QStringLiteral("action"), QStringLiteral("workspace.new")},
         }},
        {QStringLiteral("counter"), QVariantMap{}},
    });

    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    if (qAbs(dpr - 1.75) >= 0.001)
        QSKIP("175% scale invocation required");
    QQuickItem *const rootItem = fixture.window->contentItem();
    QQuickItem *label = nullptr;
    QQuickItem *title = nullptr;
    QQuickItem *number = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (title = visualItemWithText(
             rootItem, QStringLiteral("system32 — system32"))), 3000);
    label = title->parentItem();
    QVERIFY(label);
    QCOMPARE(label->objectName(),
             QStringLiteral("workspace-tab-label-workspace-tab-1"));
    QTRY_VERIFY_WITH_TIMEOUT(
        (number = visualItemWithText(label, QStringLiteral("1"))), 3000);
    QCOMPARE(title->parentItem(), label);
    QCOMPARE(number->parentItem(), label);

    auto *tabs = fixture.item("workspaceBar");
    auto *appIcon = fixture.item("appIconButton");
    auto *queue = fixture.item("operationsQueueButton");
    QVERIFY(tabs && appIcon && queue);
    int tabMouseAreas = 0;
    for (auto *child : tabs->findChildren<QObject *>()) {
        const QVariant cursor = child->property("cursorShape");
        if (!cursor.isValid())
            continue;
        QCOMPARE(cursor.toInt(), int(Qt::ArrowCursor));
        ++tabMouseAreas;
    }
    QVERIFY(tabMouseAreas >= 3); // tab body, close icon, and new-tab button
    const qreal leftInset = qMax(fixture.window->property("macTitleBarLeftPadding").toReal(),
                               appIcon->isVisible() ? appIcon->x() + appIcon->width() : 0.0);
    if (fixture.window->property("useMacNativeTitleBar").toBool()) {
        auto *area = fixture.window->property("macSystemButtonAreaItem").value<QQuickItem *>();
        QVERIFY(area);
        const int center = QRectF(area->mapToItem(rootItem, QPointF()), area->size()).toRect().center().x();
        const qreal tabLeft = tabs->mapToItem(rootItem, QPointF()).x();
        qInfo() << "[FIX:traffic-light-margins] tabs" << tabLeft << "symmetric edge" << 2 * center;
        QCOMPARE(tabLeft, qreal(2 * center));
    } else {
        QVERIFY(qAbs(tabs->x() - leftInset - fixture.window->property("contentSpacing").toReal()) < 1.0 / dpr);
    }
    QVERIFY(tabs->x() + tabs->width() <= queue->x());
    QTest::qWait(40); // Inspect the first settled, synchronized layout.
    for (const auto &name : {"workspace-tab-title-workspace-tab-1", "workspace-tab-number-workspace-tab-1",
                            "workspace-tab-icon-workspace-tab-1", "workspace-close-workspace-tab-1", "workspaceNewIcon"}) {
        auto *leaf = visualItemWithObjectNamePrefix(rootItem, QString::fromLatin1(name));
        QVERIFY2(leaf, name);
        QCOMPARE(leaf->isVisible(), !QString::fromLatin1(name).startsWith("workspace-tab-number-"));
        const auto origin = leaf->mapToItem(rootItem, QPointF());
        for (qreal coordinate : {origin.x(), origin.y()})
            QVERIFY2(qAbs(coordinate * dpr - qRound64(coordinate * dpr)) < .001, name);
        QCOMPARE(leaf->mapToItem(rootItem, QPointF(1,0)) - origin, QPointF(1,0));
        QCOMPARE(leaf->mapToItem(rootItem, QPointF(0,1)) - origin, QPointF(0,1));
    }
    QVERIFY(fixture.window->grabWindow().save("/tmp/f4-left-tabs-175.png"));

    const auto verifyWholePhysicalCoordinate = [dpr](
            qreal logicalCoordinate, const QString &description) {
        const qreal physicalCoordinate = logicalCoordinate * dpr;
        const QByteArray details = QStringLiteral(
            "%1 is %2 physical pixels at DPR %3")
                                       .arg(description)
                                       .arg(physicalCoordinate, 0, 'f', 6)
                                       .arg(dpr, 0, 'f', 2)
                                       .toUtf8();
        QVERIFY2(qAbs(physicalCoordinate - qRound(physicalCoordinate))
                     < 0.001,
                 details.constData());
    };
    const QPointF labelOrigin = label->mapToItem(rootItem, QPointF{});
    const QPointF titleOrigin = title->mapToItem(rootItem, QPointF{});
    const QPointF numberOrigin = number->mapToItem(rootItem, QPointF{});

    verifyWholePhysicalCoordinate(labelOrigin.x(),
                                  QStringLiteral("workspace label scene x"));
    verifyWholePhysicalCoordinate(labelOrigin.y(),
                                  QStringLiteral("workspace label scene y"));
    verifyWholePhysicalCoordinate(label->height(),
                                  QStringLiteral("workspace label height"));
    verifyWholePhysicalCoordinate(title->y(),
                                  QStringLiteral("workspace title local y"));
    verifyWholePhysicalCoordinate(number->y(),
                                  QStringLiteral("workspace number local y"));
    verifyWholePhysicalCoordinate(titleOrigin.y(),
                                  QStringLiteral("workspace title scene y"));
    verifyWholePhysicalCoordinate(numberOrigin.y(),
                                  QStringLiteral("workspace number scene y"));
}

void F4QuickViewSurfaceTests::worktreeBranchAppearsCenteredInTitleBar()
{
    QuickViewFixture fixture(shellScene(), false, true,
                             QStringLiteral("zoin-feature"));
    QVERIFY(fixture.window);
    QQuickItem *const rootItem = fixture.window->contentItem();
    QQuickItem *const titleBar = fixture.item(QStringLiteral("titleBar"));
    QQuickItem *const branchLabel = fixture.item(
        QStringLiteral("worktreeBranchLabel"));
    QVERIFY(titleBar);
    QVERIFY(branchLabel);
    QTRY_VERIFY_WITH_TIMEOUT(branchLabel->isVisible(), 3000);
    QCOMPARE(branchLabel->property("text").toString(),
             QStringLiteral("zoin-feature"));

    const qreal dpr = fixture.window->devicePixelRatio();
    const QPointF titleBarOrigin = titleBar->mapToItem(
        rootItem, QPointF{});
    const QPointF branchOrigin = branchLabel->mapToItem(
        rootItem, QPointF{});
    const qreal titleBarCenter = titleBarOrigin.x() + titleBar->width() / 2;
    const qreal branchCenter = branchOrigin.x() + branchLabel->width() / 2;
    QVERIFY2(qAbs(branchCenter - titleBarCenter) <= 0.5 / dpr + 0.001,
             "worktree branch label is not centered in the title bar");

    const auto verifyWholePhysicalCoordinate = [dpr](
            qreal logicalCoordinate, const QString &description) {
        const qreal physicalCoordinate = logicalCoordinate * dpr;
        const QByteArray details = QStringLiteral(
            "%1 is %2 physical pixels at DPR %3")
                                       .arg(description)
                                       .arg(physicalCoordinate, 0, 'f', 6)
                                       .arg(dpr, 0, 'f', 2)
                                       .toUtf8();
        QVERIFY2(qAbs(physicalCoordinate - qRound(physicalCoordinate))
                     < 0.001,
                 details.constData());
    };
    verifyWholePhysicalCoordinate(branchOrigin.x(),
                                  QStringLiteral("branch label scene x"));
    verifyWholePhysicalCoordinate(branchOrigin.y(),
                                  QStringLiteral("branch label scene y"));
    QVERIFY2(qAbs(branchLabel->scale() - 1.0) < 0.001,
             "worktree branch label must not be scaled");
    QVERIFY2(qAbs(branchLabel->rotation()) < 0.001,
             "worktree branch label must not be rotated");
    QCOMPARE(branchLabel->mapToItem(rootItem, QPointF(1, 0)) - branchOrigin, QPointF(1, 0));
    QCOMPARE(branchLabel->mapToItem(rootItem, QPointF(0, 1)) - branchOrigin, QPointF(0, 1));
    fixture.window->setProperty("worktreeBranchName", QStringLiteral("zoin"));
    QTRY_VERIFY(branchLabel->isVisible());
    QTRY_COMPARE(branchLabel->property("text").toString(), QStringLiteral("zoin"));
    QTest::qWait(50);
    const auto worktreeOrigin = branchLabel->mapToItem(rootItem, QPointF{});
    verifyWholePhysicalCoordinate(worktreeOrigin.x(), QStringLiteral("worktree label scene x"));
    verifyWholePhysicalCoordinate(worktreeOrigin.y(), QStringLiteral("worktree label scene y"));
    QCOMPARE(branchLabel->mapToItem(rootItem, QPointF(1, 0)) - worktreeOrigin, QPointF(1, 0));
    QCOMPARE(branchLabel->mapToItem(rootItem, QPointF(0, 1)) - worktreeOrigin, QPointF(0, 1));
    QVERIFY(qAbs(worktreeOrigin.x() + branchLabel->width()/2 - titleBarCenter) <= .5/dpr + .001);
    const auto worktreeImage = fixture.window->grabWindow();
    QVERIFY(!worktreeImage.isNull());
    QVERIFY(worktreeImage.save(QDir::temp().filePath("worktree-branch-title-175.png")));
    fixture.window->setProperty("worktreeBranchName", QStringLiteral("Zoin"));
    QTRY_VERIFY(branchLabel->isVisible());
    QTest::qWait(50);
    QVERIFY2(!branchLabel->property("truncated").toBool(),
             qPrintable(QStringLiteral("branch text clipped: width=%1, implicitWidth=%2, DPR=%3")
                            .arg(branchLabel->width(), 0, 'f', 6)
                            .arg(branchLabel->implicitWidth(), 0, 'f', 6)
                            .arg(dpr, 0, 'f', 2)));
    const QPointF caseVariantOrigin = branchLabel->mapToItem(rootItem, QPointF{});
    verifyWholePhysicalCoordinate(caseVariantOrigin.x(), QStringLiteral("zoin label scene x"));
    verifyWholePhysicalCoordinate(caseVariantOrigin.y(), QStringLiteral("zoin label scene y"));
    QCOMPARE(branchLabel->mapToItem(rootItem, QPointF(1, 0)) - caseVariantOrigin, QPointF(1, 0));
    QCOMPARE(branchLabel->mapToItem(rootItem, QPointF(0, 1)) - caseVariantOrigin, QPointF(0, 1));
    QVERIFY(qAbs(caseVariantOrigin.x() + branchLabel->width()/2 - titleBarCenter) <= .5/dpr + .001);
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    QVERIFY(capture.save(QDir::temp().filePath("worktree-case-variant-title-175.png")));
    fixture.window->setProperty("worktreeBranchName", QString{});
    QTRY_VERIFY(!branchLabel->isVisible());
}

void F4QuickViewSurfaceTests::chromeIconsUseMatchingPhysicalTargetSizes()
{
    QVariantMap scene = shellScene();
    scene.insert(QStringLiteral("workspaceTabs"), QVariantMap{
        {QStringLiteral("visible"), true},
        {QStringLiteral("activeIndex"), 0},
        {QStringLiteral("tabs"), QVariantList{
             QVariantMap{
                 {QStringLiteral("id"), QStringLiteral("workspace-tab-1")},
                 {QStringLiteral("text"), QStringLiteral("First")},
                 {QStringLiteral("surfaceKind"), QStringLiteral("panels")},
                 {QStringLiteral("active"), true},
                 {QStringLiteral("closable"), true},
             },
         }},
        {QStringLiteral("newTab"), QVariantMap{
             {QStringLiteral("id"), QStringLiteral("workspace-new")},
             {QStringLiteral("visible"), true},
             {QStringLiteral("action"), QStringLiteral("workspace.new")},
         }},
        {QStringLiteral("counter"), QVariantMap{}},
    });

    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    if (dpr <= 1.0 || qFuzzyCompare(dpr, qRound(dpr)))
        QSKIP("fractional-DPR invocation required");

    QQuickItem *const rootItem = fixture.window->contentItem();
    QQuickItem *const pathControl = fixture.item(
        QStringLiteral("panelPathTitle-0"));
    QQuickItem *const rightPathControl = fixture.item(
        QStringLiteral("panelPathTitle-1"));
    QQuickItem *const driveButton = fixture.item(
        QStringLiteral("panelDriveButton-0"));
    QQuickItem *const rightDriveButton = fixture.item(
        QStringLiteral("panelDriveButton-1"));
    QVERIFY(pathControl);
    QVERIFY(rightPathControl);
    QVERIFY(driveButton);
    QVERIFY(rightDriveButton);

    QQuickItem *const driveIcon = visualItemWithObjectNamePrefix(
        pathControl, QStringLiteral("pathDriveIcon"));
    QQuickItem *const rightDriveIcon = visualItemWithObjectNamePrefix(
        rightPathControl, QStringLiteral("pathDriveIcon"));
    QQuickItem *const driveButtonIcon = visualItemWithObjectNamePrefix(
        driveButton, QStringLiteral("panelDriveButtonIcon-0"));
    QQuickItem *const rightDriveButtonIcon = visualItemWithObjectNamePrefix(
        rightDriveButton, QStringLiteral("panelDriveButtonIcon-1"));
    QVERIFY(driveIcon);
    QVERIFY(rightDriveIcon);
    QVERIFY(driveButtonIcon);
    QVERIFY(rightDriveButtonIcon);
    QVERIFY(!driveIcon->isVisible());
    QVERIFY(!rightDriveIcon->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(
        pathControl->property("currentDriveIconSource").toUrl().isValid(),
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        rightPathControl->property("currentDriveIconSource").toUrl().isValid(),
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        driveButtonIcon->property("source").toUrl().isValid(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        rightDriveButtonIcon->property("source").toUrl().isValid(), 3000);
    QCOMPARE(driveButtonIcon->property("source").toUrl(),
             pathControl->property("currentDriveIconSource").toUrl());
    QCOMPARE(rightDriveButtonIcon->property("source").toUrl(),
             rightPathControl->property("currentDriveIconSource").toUrl());
    const auto verifyPhysicalRect = [dpr, rootItem](
                                        QQuickItem *icon,
                                        const QString &description) {
        QVERIFY2(icon, qPrintable(description));
        const QPointF origin = icon->mapToItem(rootItem, QPointF{});
        const QPointF parentOrigin = icon->parentItem()
            ? icon->parentItem()->mapToItem(rootItem, QPointF{})
            : QPointF{};
        const QList<QPair<QString, qreal>> edges{
            {QStringLiteral("left"), origin.x()},
            {QStringLiteral("top"), origin.y()},
            {QStringLiteral("right"), origin.x() + icon->width()},
            {QStringLiteral("bottom"), origin.y() + icon->height()},
        };
        for (const auto &[edgeName, edge] : edges) {
            const qreal physicalEdge = edge * dpr;
            const QByteArray details = QStringLiteral(
                "%1 %2 edge is %3 physical pixels; item=(%4,%5 %6x%7), "
                "parent=(%8,%9 %10x%11) in logical pixels")
                                           .arg(description, edgeName)
                                           .arg(physicalEdge, 0, 'f', 6)
                                           .arg(origin.x(), 0, 'f', 6)
                                           .arg(origin.y(), 0, 'f', 6)
                                           .arg(icon->width(), 0, 'f', 6)
                                           .arg(icon->height(), 0, 'f', 6)
                                           .arg(parentOrigin.x(), 0, 'f', 6)
                                           .arg(parentOrigin.y(), 0, 'f', 6)
                                           .arg(icon->parentItem()
                                                    ? icon->parentItem()->width()
                                                    : 0.0,
                                                0, 'f', 6)
                                           .arg(icon->parentItem()
                                                    ? icon->parentItem()->height()
                                                    : 0.0,
                                                0, 'f', 6)
                                           .toUtf8();
            QVERIFY2(qAbs(physicalEdge - qRound(physicalEdge)) < 0.001,
                     details.constData());
        }
    };
    const auto verifyIcon = [dpr, &verifyPhysicalRect](
                                QQuickItem *icon,
                                const QString &description) {
        QVERIFY2(icon, qPrintable(description));
        verifyPhysicalRect(icon, description);
        const QUrl source = icon->property("source").toUrl();
        QVERIFY2(source.isValid(), qPrintable(description));
        const QUrlQuery query(source);
        bool logicalOk = false;
        bool sourceDprOk = false;
        const int logicalSize = query.queryItemValue(
            QStringLiteral("size")).toInt(&logicalOk);
        const qreal sourceDpr = query.queryItemValue(
            QStringLiteral("dpr")).toDouble(&sourceDprOk);
        QVERIFY2(logicalOk && logicalSize > 0,
                 qPrintable(source.toString()));
        QVERIFY2(sourceDprOk && sourceDpr > 0,
                 qPrintable(source.toString()));
        QVERIFY(qAbs(sourceDpr - dpr) < 0.001);
        const QColor requestedTint(query.queryItemValue(
            QStringLiteral("color")));
        QVERIFY2(requestedTint.isValid(), qPrintable(source.toString()));

        const qreal physicalWidth = icon->width() * dpr;
        const qreal physicalHeight = icon->height() * dpr;
        QVERIFY2(qAbs(physicalWidth - qRound(physicalWidth)) < 0.001,
                 qPrintable(description));
        QVERIFY2(qAbs(physicalHeight - qRound(physicalHeight)) < 0.001,
                 qPrintable(description));
        QCOMPARE(qRound(physicalWidth), qRound(logicalSize * sourceDpr));
        QCOMPARE(qRound(physicalHeight), qRound(logicalSize * sourceDpr));
    };

    const auto verifyDirectSvgIcon = [dpr, &verifyPhysicalRect](
                                         QQuickItem *icon,
                                         const QString &description) {
        QVERIFY2(icon, qPrintable(description));
        verifyPhysicalRect(icon, description);
        const QUrl source = icon->property("source").toUrl();
        QVERIFY2(source.isValid() && source.path().endsWith(
                     QStringLiteral(".svg")),
                 qPrintable(description));
        QTRY_COMPARE_WITH_TIMEOUT(icon->property("status").toInt(), 1, 3000);

        const qreal physicalWidth = icon->width() * dpr;
        const qreal physicalHeight = icon->height() * dpr;
        const QSize sourceSize = icon->property("sourceSize").toSize();
        QVERIFY2(sourceSize.isValid(), qPrintable(description));
        QCOMPARE(qRound(sourceSize.width() * dpr), qRound(physicalWidth));
        QCOMPARE(qRound(sourceSize.height() * dpr), qRound(physicalHeight));
        QCOMPARE(qRound(icon->implicitWidth() * dpr), qRound(physicalWidth));
        QCOMPARE(qRound(icon->implicitHeight() * dpr), qRound(physicalHeight));
    };

    QQuickItem *workspaceIcon = nullptr;
    QQuickItem *workspaceClose = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (workspaceIcon = visualItemWithObjectNamePrefix(
             rootItem, QStringLiteral("workspace-tab-icon-"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (workspaceClose = visualItemWithObjectNamePrefix(
             rootItem, QStringLiteral("workspace-close-"))), 3000);

    QQuickItem *const appButton = fixture.item(
        QStringLiteral("appIconButton"));
    QQuickItem *const minimizeButton = fixture.item(
        QStringLiteral("minimizeButton"));
    QQuickItem *const maximizeButton = fixture.item(
        QStringLiteral("maximizeButton"));
    QQuickItem *const closeButton = fixture.item(
        QStringLiteral("closeButton"));
    QQuickItem *const titleBar = fixture.item(
        QStringLiteral("titleBar"));
    QQuickItem *const titleBarBackground = fixture.item(
        QStringLiteral("titleBarBackground"));
    QVERIFY(appButton);
    QVERIFY(minimizeButton);
    QVERIFY(maximizeButton);
    QVERIFY(closeButton);
    QVERIFY(titleBar);
    QVERIFY(titleBarBackground);
    const QColor themedTitleBarBackground(QStringLiteral("#123456"));
    QVERIFY(fixture.window->setProperty("titleBarBg",
                                        themedTitleBarBackground));
    QTRY_COMPARE_WITH_TIMEOUT(
        titleBarBackground->property("color").value<QColor>(),
        themedTitleBarBackground, 1000);
    QQuickItem *appIcon = nullptr;
    QQuickItem *minimizeIcon = nullptr;
    QQuickItem *maximizeIcon = nullptr;
    QQuickItem *closeIcon = nullptr;
    const bool customTitleBarIconsVisible = appButton->isVisible();
    QCOMPARE(minimizeButton->isVisible(), customTitleBarIconsVisible);
    QCOMPARE(maximizeButton->isVisible(), customTitleBarIconsVisible);
    QCOMPARE(closeButton->isVisible(), customTitleBarIconsVisible);
    if (customTitleBarIconsVisible) {
        QTRY_VERIFY_WITH_TIMEOUT(
            (appIcon = visualItemWithSource(
                 appButton,
                 QUrl(QStringLiteral("qrc:/F4QtHost/icons/app/f4.svg")))), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(
            (minimizeIcon = visualItemWithObjectNamePrefix(
                 minimizeButton, QStringLiteral("titleBarButtonIcon"))), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(
            (maximizeIcon = visualItemWithObjectNamePrefix(
                 maximizeButton, QStringLiteral("titleBarButtonIcon"))), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(
            (closeIcon = visualItemWithObjectNamePrefix(
                 closeButton, QStringLiteral("titleBarButtonIcon"))), 3000);
        verifyDirectSvgIcon(appIcon, QStringLiteral("application icon"));
        verifyDirectSvgIcon(minimizeIcon, QStringLiteral("minimize icon"));
        verifyDirectSvgIcon(maximizeIcon, QStringLiteral("maximize icon"));
        verifyDirectSvgIcon(closeIcon, QStringLiteral("close icon"));
        const QColor darkChromeIconColor(QStringLiteral("#ffffff"));
        QCOMPARE(minimizeIcon->property("color").value<QColor>(),
                 darkChromeIconColor);
        QCOMPARE(maximizeIcon->property("color").value<QColor>(),
                 darkChromeIconColor);
        QCOMPARE(closeIcon->property("color").value<QColor>(),
                 darkChromeIconColor);
    }

    const QPointF titleBarOrigin = titleBar->mapToItem(rootItem, QPointF{});
    const qreal titleBarCenterY = titleBarOrigin.y() + titleBar->height() / 2;
    const auto verifyWindowControlCenter = [
            dpr, rootItem, titleBarCenterY](QQuickItem *icon,
                                            const QString &description) {
        QVERIFY2(icon, qPrintable(description));
        const QPointF origin = icon->mapToItem(rootItem, QPointF{});
        const qreal iconCenterY = origin.y() + icon->height() / 2;
        const qreal delta = qAbs(iconCenterY - titleBarCenterY) * dpr;
        QVERIFY2(delta <= 0.51,
                 qPrintable(QStringLiteral("%1 center is %2 physical px "
                                           "from title bar center")
                                .arg(description)
                                .arg(delta, 0, 'f', 6)));
    };
    if (customTitleBarIconsVisible) {
        verifyWindowControlCenter(minimizeIcon,
                                  QStringLiteral("minimize icon"));
        verifyWindowControlCenter(maximizeIcon,
                                  QStringLiteral("maximize icon"));
        verifyWindowControlCenter(closeIcon, QStringLiteral("close icon"));
    }

    QTest::mouseMove(fixture.window, QPoint(450, 300));
    minimizeButton->setOpacity(1.0);
    maximizeButton->setOpacity(1.0);
    closeButton->setOpacity(1.0);
    fixture.window->requestUpdate();
    QImage chromeFrame;
    QTRY_VERIFY_WITH_TIMEOUT(
        !(chromeFrame = fixture.window->grabWindow()).isNull(), 3000);
    QCOMPARE(chromeFrame.size(),
             QSize(qRound(fixture.window->width() * dpr),
                   qRound(fixture.window->height() * dpr)));
    const QColor titleBarBackgroundColor = fixture.window->property(
        "titleBarBg").value<QColor>();
    const auto verifyDirectSvgPixels = [dpr, rootItem, &chromeFrame,
                                        titleBarBackgroundColor](
                                           QQuickItem *icon,
                                           const QString &description) {
        const QPointF origin = icon->mapToItem(rootItem, QPointF{});
        const QSize physicalSize(qRound(icon->width() * dpr),
                                 qRound(icon->height() * dpr));
        const QRect physicalRect(
            QPoint(qRound(origin.x() * dpr), qRound(origin.y() * dpr)),
            physicalSize);
        QVERIFY2(chromeFrame.rect().contains(physicalRect),
                 qPrintable(description));
        const QVariant tintValue = icon->property("color");
        const QColor tint = tintValue.isValid()
            ? tintValue.value<QColor>() : QColor{};
        const QImage expected = renderSvgReference(
            icon->property("source").toUrl(), physicalSize, tint,
            titleBarBackgroundColor);
        QVERIFY2(!expected.isNull(), qPrintable(description));
        const QString difference = exactImageDifference(
            chromeFrame.copy(physicalRect), expected);
        QVERIFY2(difference.isEmpty(),
                 qPrintable(description + QStringLiteral(": ")
                            + difference));
    };
    if (customTitleBarIconsVisible) {
        verifyDirectSvgPixels(appIcon, QStringLiteral("application icon"));
        verifyDirectSvgPixels(minimizeIcon, QStringLiteral("minimize icon"));
        verifyDirectSvgPixels(maximizeIcon, QStringLiteral("maximize icon"));
        verifyDirectSvgPixels(closeIcon, QStringLiteral("close icon"));
    }

    QQuickItem *const pathSeparator = visualItemWithObjectNamePrefix(
        pathControl, QStringLiteral("pathBreadcrumbRoot-separator"));
    QQuickItem *const rightPathSeparator = visualItemWithObjectNamePrefix(
        rightPathControl, QStringLiteral("pathBreadcrumbRoot-separator"));
    const QList<QPair<QString, QQuickItem *>> alwaysPresentIcons{
        {QStringLiteral("workspace tab icon"), workspaceIcon},
        {QStringLiteral("workspace close icon"), workspaceClose},
        {QStringLiteral("path drive button icon"), driveButtonIcon},
        {QStringLiteral("path separator icon"), pathSeparator},
        {QStringLiteral("right path drive button icon"), rightDriveButtonIcon},
        {QStringLiteral("right path separator icon"), rightPathSeparator},
        {QStringLiteral("sort chevron"),
         fixture.item(QStringLiteral("panelSortChevron-0"))},
        {QStringLiteral("right sort chevron"),
         fixture.item(QStringLiteral("panelSortChevron-1"))},
        {QStringLiteral("renderer mode icon"),
         fixture.item(QStringLiteral("panelRendererButtonIcon-0"))},
        {QStringLiteral("right renderer mode icon"),
         fixture.item(QStringLiteral("panelRendererButtonIcon-1"))},
        {QStringLiteral("renderer chevron"),
         fixture.item(QStringLiteral("panelRendererButtonChevron-0"))},
        {QStringLiteral("right renderer chevron"),
         fixture.item(QStringLiteral("panelRendererButtonChevron-1"))},
    };
    for (const auto &[description, icon] : alwaysPresentIcons)
        verifyIcon(icon, description);

    QCOMPARE(QUrlQuery(pathSeparator->property("source").toUrl())
                 .queryItemValue(QStringLiteral("size")),
             QStringLiteral("12"));
    QCOMPARE(qRound(pathSeparator->width() * dpr), qRound(12.0 * dpr));
    QCOMPARE(qRound(rightPathSeparator->width() * dpr),
             qRound(12.0 * dpr));

    QQuickItem *const sortButton = fixture.item(
        QStringLiteral("panelSortButton-0"));
    QQuickItem *const sortContent = fixture.item(
        QStringLiteral("panelSortButtonContent-0"));
    QQuickItem *const sortLabel = fixture.item(
        QStringLiteral("panelSortLabel-0"));
    QVERIFY(sortButton);
    QVERIFY(sortContent);
    QVERIFY(sortLabel);
    const QPointF sortButtonOrigin = sortButton->mapToItem(rootItem, QPointF{});
    const QPointF sortContentOrigin = sortContent->mapToItem(rootItem, QPointF{});
    const QPointF sortLabelOrigin = sortLabel->mapToItem(rootItem, QPointF{});
    const auto verifyPhysicalY = [dpr](qreal logicalY,
                                       const QString &description) {
        const qreal physicalY = logicalY * dpr;
        QVERIFY2(qAbs(physicalY - qRound(physicalY)) < 0.001,
                 qPrintable(QStringLiteral("%1: %2 physical px")
                                .arg(description).arg(physicalY, 0, 'f', 6)));
    };
    verifyPhysicalY(sortButtonOrigin.y(), QStringLiteral("sort button y"));
    verifyPhysicalY(sortContentOrigin.y(), QStringLiteral("sort content y"));
    verifyPhysicalY(sortLabelOrigin.y(), QStringLiteral("sort label y"));
    const qreal contentCenterDelta = qAbs(
        sortContentOrigin.y() + sortContent->height() / 2.0
        - sortButtonOrigin.y() - sortButton->height() / 2.0) * dpr;
    const qreal labelCenterDelta = qAbs(
        sortLabelOrigin.y() + sortLabel->height() / 2.0
        - sortContentOrigin.y() - sortContent->height() / 2.0) * dpr;
    QVERIFY2(contentCenterDelta <= 0.51,
             qPrintable(QStringLiteral("sort content center delta: %1 px")
                            .arg(contentCenterDelta, 0, 'f', 6)));
    QVERIFY2(labelCenterDelta <= 0.51,
             qPrintable(QStringLiteral("sort label center delta: %1 px")
                            .arg(labelCenterDelta, 0, 'f', 6)));

    QObject *const sortMenu = fixture.window->findChild<QObject *>(
        QStringLiteral("panelSortMenu-0"));
    QVERIFY(sortMenu);
    QVERIFY(QMetaObject::invokeMethod(sortMenu, "open"));
    QTest::qWait(100);
    QQuickItem *sortCheck = nullptr;
    QQuickItem *sortChoiceIcon = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (sortCheck = visualItemWithObjectNamePrefix(
             rootItem, QStringLiteral("panelSortChoiceCheck-"))), 3000);
    verifyIcon(sortCheck, QStringLiteral("sort dropdown check"));
    QTRY_VERIFY_WITH_TIMEOUT(
        (sortChoiceIcon = visualItemWithObjectNamePrefix(
             rootItem, QStringLiteral("panelSortChoiceIcon-"))), 3000);
    verifyIcon(sortChoiceIcon, QStringLiteral("sort dropdown icon"));
    const auto checkMenuHover = [&](QQuickItem *icon, QStringView prefix) {
        auto *row = icon;
        while (row && !row->objectName().startsWith(prefix))
            row = row->parentItem();
        QVERIFY(row);
        const auto point = row->mapToScene(QPointF(4, row->height() / 2));
        QTest::mouseMove(fixture.window, point.toPoint());
        const QColor hover = fixture.window->property("controlHoverBg").value<QColor>();
        QTRY_COMPARE(row->property("color").value<QColor>(), hover);
        const QImage rendered = fixture.window->grabWindow();
        QCOMPARE(rendered.pixelColor((point * dpr).toPoint()), hover);
    };
    checkMenuHover(sortChoiceIcon, u"panelSortChoice-");
    QVERIFY(QMetaObject::invokeMethod(sortMenu, "close"));

    QObject *const rendererMenu = fixture.window->findChild<QObject *>(
        QStringLiteral("panelRendererMenu-0"));
    QVERIFY(rendererMenu);
    QVERIFY(QMetaObject::invokeMethod(rendererMenu, "open"));
    QTest::qWait(100);
    QQuickItem *rendererCheck = nullptr;
    QQuickItem *rendererChoiceIcon = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (rendererCheck = visualItemWithObjectNamePrefix(
             rootItem, QStringLiteral("panelRendererChoiceCheck-"))), 3000);
    verifyIcon(rendererCheck, QStringLiteral("renderer dropdown check"));
    QTRY_VERIFY_WITH_TIMEOUT(
        (rendererChoiceIcon = visualItemWithObjectNamePrefix(
             rootItem, QStringLiteral("panelRendererChoiceIcon-"))), 3000);
    verifyIcon(rendererChoiceIcon, QStringLiteral("renderer dropdown icon"));
    checkMenuHover(rendererChoiceIcon, u"panelRendererChoice-");
    QVERIFY(QMetaObject::invokeMethod(rendererMenu, "close"));
}

void F4QuickViewSurfaceTests::panelDriveButtonUsesPathIconAndRequestsDriveMenu()
{
    QuickViewFixture fixture(shellScene({}, 0), true, true);
    QVERIFY(fixture.window);

    // Side 0 is active in this fixture. Exercise the button on side 1 so a
    // parent panel-focus handler cannot consume the first click before the
    // semantic drive-menu action reaches Go.
    auto *const pathControl = fixture.item(
        QStringLiteral("panelPathTitle-1"));
    auto *const driveButton = fixture.item(
        QStringLiteral("panelDriveButton-1"));
    QVERIFY(pathControl);
    QVERIFY(driveButton);

    auto *const embeddedIcon = visualItemWithObjectNamePrefix(
        pathControl, QStringLiteral("pathDriveIcon"));
    auto *const buttonIcon = visualItemWithObjectNamePrefix(
        driveButton, QStringLiteral("panelDriveButtonIcon-1"));
    QVERIFY(embeddedIcon);
    QVERIFY(buttonIcon);
    QVERIFY(!embeddedIcon->isVisible());

    QTRY_VERIFY_WITH_TIMEOUT(
        pathControl->property("currentDriveIconSource").toUrl().isValid(),
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        buttonIcon->property("source").toUrl().isValid(), 3000);
    QCOMPARE(buttonIcon->property("source").toUrl(),
             pathControl->property("currentDriveIconSource").toUrl());

    const qreal dpr = fixture.window->devicePixelRatio();
    const QPointF buttonOrigin = buttonIcon->mapToItem(
        fixture.window->contentItem(), QPointF{});
    const qreal physicalWidth = buttonIcon->width() * dpr;
    const qreal physicalHeight = buttonIcon->height() * dpr;
    QVERIFY(qAbs(buttonOrigin.x() * dpr
                 - qRound(buttonOrigin.x() * dpr)) < 0.001);
    QVERIFY(qAbs(buttonOrigin.y() * dpr
                 - qRound(buttonOrigin.y() * dpr)) < 0.001);
    QVERIFY(qAbs(physicalWidth - qRound(physicalWidth)) < 0.001);
    QVERIFY(qAbs(physicalHeight - qRound(physicalHeight)) < 0.001);

    fixture.shell.clearActions();
    QTest::mouseClick(
        fixture.window, Qt::LeftButton, Qt::NoModifier,
        driveButton->mapToScene(QPointF(driveButton->width() / 2,
                                         driveButton->height() / 2)).toPoint());
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 1500);
    const QVariantMap action = fixture.shell.actions.constFirst();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.driveMenu"));
    QCOMPARE(action.value(QStringLiteral("side")).toInt(), 1);
}

void F4QuickViewSurfaceTests::singleCharacterDialogFieldKeepsGlyphAndLabelVisible()
{
    auto scene = shellScene();
    scene.insert("dialogs", QVariantList{QVariantMap{
        {"id", "plugin-hotkey"}, {"kind", "dialog"}, {"title", "Assign plugin hot key"},
        {"x", 20}, {"y", 10}, {"w", 45}, {"h", 7}, {"modal", true},
        {"children", QVariantList{
            QVariantMap{{"id", "hotkey-prompt"}, {"kind", "text"}, {"text", "Enter hot key (letter or digit)"}, {"x", 22}, {"y", 11}, {"w", 32}, {"h", 1}},
            QVariantMap{{"id", "hotkey-edit"}, {"kind", "edit"}, {"text", "A"}, {"focused", true}, {"cursor", 0}, {"x", 22}, {"y", 12}, {"w", 1}, {"h", 1}},
            QVariantMap{{"id", "hotkey-name"}, {"kind", "text"}, {"text", "Android"}, {"x", 24}, {"y", 12}, {"w", 7}, {"h", 1}},
            QVariantMap{{"id", "hotkey-note"}, {"kind", "text"}, {"text", "Type a character, or Del to clear"}, {"x", 22}, {"y", 13}, {"w", 34}, {"h", 1}}
        }}
    }});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *root = fixture.window->contentItem();
    QQuickItem *input = nullptr;
    QTRY_VERIFY((input = visualItemWithObjectName(root, "dialogWidget-hotkey-editEditTextInput")));
    QCOMPARE(input->property("text").toString(), QString("A"));
    const auto glyphWidth = QFontMetricsF(input->property("font").value<QFont>()).horizontalAdvance("A");
    QTRY_VERIFY(input->width() >= glyphWidth + 1);
    auto *field = visualItemWithObjectName(root, "dialogWidget-hotkey-editEdit");
    auto *label = visualItemWithObjectName(root, "dialogWidget-hotkey-nameText");
    QVERIFY(field);
    QVERIFY(label);
    QVERIFY(label->mapToScene(QPointF()).x()
            >= field->mapToScene(QPointF(field->width(), 0)).x() + 4);
    qInfo() << "[FIX:single-character-field] text viewport width" << input->width()
            << "glyph width" << glyphWidth;
}

void F4QuickViewSurfaceTests::dialogSeparatorsRenderOnPhysicalPixels()
{
    auto scene = shellScene();
    scene.insert("dialogs", QVariantList{QVariantMap{
        {"id", "find-file-separators"}, {"kind", "dialog"}, {"title", "Find File"},
        {"x", 12}, {"y", 4}, {"w", 76}, {"h", 16}, {"modal", true},
        {"children", QVariantList{
            QVariantMap{{"id", "find-mask"}, {"kind", "edit"}, {"text", "*.jpg"}, {"x", 14}, {"y", 5}, {"w", 72}, {"h", 1}},
            QVariantMap{{"id", "find-plain-rule"}, {"kind", "separator"}, {"x", 14}, {"y", 7}, {"w", 72}, {"h", 1}},
            QVariantMap{{"id", "find-current"}, {"kind", "text"}, {"text", "Scanning /Pictures"}, {"x", 14}, {"y", 9}, {"w", 72}, {"h", 1}},
            QVariantMap{{"id", "find-caption-rule"}, {"kind", "separator"}, {"text", "Found: 10 files"}, {"x", 14}, {"y", 11}, {"w", 72}, {"h", 1}},
            QVariantMap{{"id", "find-hidden-rule"}, {"kind", "separator"}, {"visible", false}, {"x", 14}, {"y", 13}, {"w", 72}, {"h", 1}}
        }}
    }});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *root = fixture.window->contentItem();
    QQuickItem *plain = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((plain = visualItemWithObjectName(root, "dialogWidget-find-plain-ruleSeparatorLine-0")), 1500);
    auto *left = visualItemWithObjectName(root, "dialogWidget-find-caption-ruleSeparatorLine-0");
    auto *right = visualItemWithObjectName(root, "dialogWidget-find-caption-ruleSeparatorLine-1");
    auto *caption = visualItemWithObjectName(root, "dialogWidget-find-caption-ruleSeparatorText");
    QVERIFY(left);
    QVERIFY(right);
    QVERIFY(caption);
    QVERIFY(plain->isVisible());
    QVERIFY(left->isVisible());
    QVERIFY(right->isVisible());
    QCOMPARE(caption->property("text").toString(), QString("Found: 10 files"));
    const qreal dpr = fixture.window->devicePixelRatio();
    for (auto *leaf : {plain, left, right, caption}) {
        const QPointF origin = leaf->mapToItem(root, QPointF{});
        QVERIFY2(qAbs(origin.x() * dpr - qRound64(origin.x() * dpr)) < 0.001,
                 qPrintable(leaf->objectName() + " x=" + QString::number(origin.x() * dpr)));
        QVERIFY2(qAbs(origin.y() * dpr - qRound64(origin.y() * dpr)) < 0.001,
                 qPrintable(leaf->objectName() + " y=" + QString::number(origin.y() * dpr)));
        QVERIFY(qAbs(leaf->width() * dpr - qRound64(leaf->width() * dpr)) < 0.001);
        QVERIFY(qAbs(leaf->height() * dpr - qRound64(leaf->height() * dpr)) < 0.001);
        QCOMPARE(leaf->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1));
    }
    QCOMPARE(plain->height() * dpr, qreal(1));
    QVERIFY(left->mapToScene(QPointF(left->width(), 0)).x()
            < caption->mapToScene(QPointF{}).x());
    QVERIFY(right->mapToScene(QPointF{}).x()
            > caption->mapToScene(QPointF(caption->width(), 0)).x());
    const QImage rendered = fixture.window->grabWindow();
    QVERIFY(!rendered.isNull());
    const QString capturePath = qEnvironmentVariable("F4_DIALOG_SEPARATOR_CAPTURE");
    if (!capturePath.isEmpty())
        QVERIFY(rendered.save(capturePath));
    for (auto *line : {plain, left, right}) {
        const QPointF origin = line->mapToItem(root, QPointF{});
        const QPoint sample(qRound((origin.x() + line->width() / 2) * dpr),
                            qRound(origin.y() * dpr));
        QVERIFY(rendered.rect().contains(sample));
        QCOMPARE(rendered.pixelColor(sample), line->property("color").value<QColor>());
    }
    auto *hidden = visualItemWithObjectName(root, "dialogWidget-find-hidden-ruleSeparatorLine-0");
    QVERIFY(!hidden || !hidden->isVisible());
    qInfo() << "[FIX:dialog-separators] DPR" << dpr
            << "plain rule physical origin" << plain->mapToScene(QPointF{}) * dpr
            << "caption physical origin" << caption->mapToScene(QPointF{}) * dpr;
}

void F4QuickViewSurfaceTests::titledMenuSeparatorsRenderAsHeadings()
{
    QVariantMap scene = shellScene({}, 0);
    scene.insert("menus", QVariantList{QVariantMap{
        {"id", "separator-test"}, {"kind", "menu"}, {"role", "vmenu"},
        {"x", 5}, {"y", 4}, {"w", 35}, {"h", 8}, {"selected", 1},
        {"viewHeight", 6}, {"items", QVariantList{
            QVariantMap{{"index", 0}, {"text", "Local volumes"}, {"separator", true}},
            QVariantMap{{"index", 1}, {"text", "Macintosh HD"}},
            QVariantMap{{"index", 2}, {"text", ""}, {"separator", true}},
            QVariantMap{{"index", 3}, {"text", "Plugins"}, {"separator", true}},
            QVariantMap{{"index", 4}, {"text", "Android"}},
        }}
    }});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *root = fixture.window->contentItem();
    QQuickItem *heading = nullptr;
    QTRY_VERIFY((heading = visualItemWithObjectName(root, "semanticMenuItemText-separator-test-0")));
    QTRY_VERIFY(heading->isVisible());
    QCOMPARE(heading->property("text").toString(), QString("Local volumes"));
    QVERIFY(heading->property("font").value<QFont>().bold());
    auto *row = visualItemWithObjectName(root, "semanticMenuItem-separator-test-0");
    auto *plain = visualItemWithObjectName(root, "semanticMenuItem-separator-test-2");
    QVERIFY(row);
    QVERIFY(plain);
    QVERIFY(row->height() > plain->height());
    QVERIFY(row->height() >= heading->implicitHeight());
    QCOMPARE(row->property("color").value<QColor>(), QColor(Qt::transparent));
    const auto position = heading->mapToScene(QPointF());
    const qreal dpr = fixture.window->devicePixelRatio();
    QVERIFY(qAbs(position.x() * dpr - qRound(position.x() * dpr)) < .001);
    QVERIFY(qAbs(position.y() * dpr - qRound(position.y() * dpr)) < .001);
    QCOMPARE(heading->property("horizontalAlignment").toInt(), int(Qt::AlignLeft));
    auto *leftRule = visualItemWithObjectName(root, "semanticMenuSeparator-separator-test-0-0");
    auto *rightRule = visualItemWithObjectName(root, "semanticMenuSeparator-separator-test-0-1");
    QVERIFY(leftRule);
    QVERIFY(rightRule);
    QVERIFY(rightRule->y() + rightRule->height() / 2 > row->height() / 2 + 2);
    const qreal captionLeft = position.x();
    const qreal captionRight = captionLeft + heading->implicitWidth();
    QCOMPARE(leftRule->width(), qreal(0));
    QVERIFY(rightRule->mapToScene(QPointF()).x() > captionRight);
    auto *emptyText = visualItemWithObjectName(root, "semanticMenuItemText-separator-test-2");
    QVERIFY(emptyText);
    QVERIFY(!emptyText->isVisible());
    fixture.shell.actions.clear();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                     row->mapToScene(QPointF(row->width() / 2, row->height() / 2)).toPoint());
    QTest::qWait(30);
    for (const auto &action : fixture.shell.actions) {
        QVERIFY(action.value("action").toString() != "menu.activate");
        QVERIFY(action.value("action").toString() != "menu.select");
    }
    qInfo() << "[FIX:titled-menu-separators] heading and plain separator heights"
            << row->height() << plain->height();
}

void F4QuickViewSurfaceTests::driveMenuIconsUseSemanticModelAndLiveTheme()
{
    QVariantMap scene = shellScene({}, 0);
    scene.insert(QStringLiteral("menus"), QVariantList{QVariantMap{
        {QStringLiteral("id"), QStringLiteral("drive-menu")},
        {QStringLiteral("kind"), QStringLiteral("menu")},
        {QStringLiteral("role"), QStringLiteral("vmenu")},
        {QStringLiteral("x"), 5},
        {QStringLiteral("y"), 4},
        {QStringLiteral("w"), 30},
        {QStringLiteral("h"), 6},
        {QStringLiteral("selected"), 0},
        {QStringLiteral("viewHeight"), 4},
        {QStringLiteral("items"), QVariantList{
             QVariantMap{
                 {QStringLiteral("index"), 0},
                 {QStringLiteral("text"), QStringLiteral("Other panel")},
                 {QStringLiteral("icon"), QStringLiteral("panels-top-left")},
                 {QStringLiteral("separator"), false},
                 {QStringLiteral("disabled"), false},
                 {QStringLiteral("checked"), false},
             },
             QVariantMap{
                 {QStringLiteral("index"), 1},
                 {QStringLiteral("text"), QStringLiteral("iCloud Drive")},
                 {QStringLiteral("icon"), QStringLiteral("folder")},
                 {QStringLiteral("separator"), false},
                 {QStringLiteral("disabled"), true},
                 {QStringLiteral("checked"), false},
             },
             QVariantMap{
                 {QStringLiteral("index"), 2},
                 {QStringLiteral("text"), QStringLiteral("Plain row")},
                 {QStringLiteral("separator"), false},
                 {QStringLiteral("disabled"), false},
                 {QStringLiteral("checked"), false},
             },
             QVariantMap{{"index", 3}, {"text", "D: Data"}, {"details", QVariantMap{
                 {"isDrive", "true"}, {"name", "D:"}, {"label", "Data"}, {"filesystem", "NTFS"},
                 {"free", "152.4 MiB"}, {"total", "931.4 GiB"}, {"usedFraction", 0.99}}}},
         }},
    }});

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    QFont menuFont("Segoe UI");
    menuFont.setPixelSize(14);
    fixture.window->setProperty("font", menuFont);
    QTest::qWait(100);
    QQuickItem *popup = nullptr;
    QQuickItem *selectedRow = nullptr;
    QQuickItem *normalIcon = nullptr;
    QQuickItem *disabledIcon = nullptr;
    QQuickItem *iconRowText = nullptr;
    QQuickItem *plainRowText = nullptr;
    QQuickItem *const visualRoot = fixture.window->contentItem();
    QTRY_VERIFY_WITH_TIMEOUT(
        (popup = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuPopup-drive-menu"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (selectedRow = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuItem-drive-menu-0"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (normalIcon = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuItemIcon-drive-menu-0"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (disabledIcon = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuItemIcon-drive-menu-1"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (iconRowText = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuItemText-drive-menu-0"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (plainRowText = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuItemText-drive-menu-2"))), 3000);

    QTRY_VERIFY_WITH_TIMEOUT(normalIcon->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(disabledIcon->isVisible(), 3000);
    QCOMPARE(normalIcon->property("semanticIconName").toString(),
             QStringLiteral("panels-top-left"));
    QCOMPARE(disabledIcon->property("semanticIconName").toString(),
             QStringLiteral("folder"));
    QVERIFY(normalIcon->property("semanticIconSource").toUrl().isValid());
    const QUrl normalGlyphSource = normalIcon->property("source").toUrl();
    QVERIFY2(normalGlyphSource.isValid(),
             "menu icon must expose its actual pixel-aligned image source");
    QVERIFY2(!normalIcon->property("smooth").toBool(),
             "menu icon must not smooth-filter a DPR-sized texture");
    QVERIFY2(!normalIcon->property("mipmap").toBool(),
             "menu icon must not mipmap a DPR-sized texture");
    QCOMPARE(normalIcon->property("sourceSize").toSize(), QSize(15, 15));
    QCOMPARE(iconRowText->x(), plainRowText->x());
    auto *filesystem = visualItemWithObjectName(visualRoot, "semanticMenuDetail-drive-menu-3-filesystem");
    QVERIFY(filesystem);
    qInfo() << "Filesystem column" << filesystem->width() << filesystem->implicitWidth();
    QVERIFY2(filesystem->width() >= filesystem->implicitWidth(), "NTFS must fit without elision");
    // The descender in "Other panel" must not pull the whole row upward.
    const auto ink = QFontMetricsF(iconRowText->property("font").value<QFont>()).tightBoundingRect("H");
    const qreal inkCenter = iconRowText->mapToScene(QPointF(0,
        iconRowText->property("baselineOffset").toReal() + ink.center().y())).y();
    const qreal rowCenter = selectedRow->mapToScene(QPointF(0, selectedRow->height() / 2)).y();
    qInfo() << "Menu text physical center" << inkCenter * fixture.window->devicePixelRatio()
            << "row center" << rowCenter * fixture.window->devicePixelRatio();
    QVERIFY2(qAbs(inkCenter - rowCenter) * fixture.window->devicePixelRatio() <= 1.0,
             "Menu label cap height must be vertically centered with its icon");
    const qreal menuDpr = fixture.window->devicePixelRatio();
    for (const auto &name : QStringList{
             "semanticMenuItemText-drive-menu-0", "semanticMenuItemText-drive-menu-1",
             "semanticMenuItemText-drive-menu-2", "semanticMenuItemIcon-drive-menu-0",
             "semanticMenuItemIcon-drive-menu-1", "semanticMenuItemIcon-drive-menu-3",
             "semanticMenuDetail-drive-menu-3-name", "semanticMenuDetail-drive-menu-3-capacity",
             "semanticMenuDetail-drive-menu-3-filesystem"}) {
        auto *leaf = visualItemWithObjectName(visualRoot, name);
        QVERIFY(leaf);
        const QPointF origin = leaf->mapToItem(visualRoot, QPointF{});
        const auto detail = QString("%1 physical=(%2,%3)").arg(name)
            .arg(origin.x() * menuDpr, 0, 'f', 6).arg(origin.y() * menuDpr, 0, 'f', 6);
        QVERIFY2(qAbs(origin.x() * menuDpr - qRound(origin.x() * menuDpr)) < 0.001, qPrintable(detail));
        QVERIFY2(qAbs(origin.y() * menuDpr - qRound(origin.y() * menuDpr)) < 0.001, qPrintable(detail));
        QCOMPARE(leaf->mapToItem(visualRoot, QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(visualRoot, QPointF(0, 1)) - origin, QPointF(0, 1));
    }
    auto *capacity = visualItemWithObjectName(visualRoot, "semanticMenuDetail-drive-menu-3-capacity");
    QVERIFY(capacity);
    QVERIFY(capacity->width() >= capacity->implicitWidth());
    const qreal columnGap = filesystem->mapToScene({}).x()
        - capacity->mapToScene(QPointF(capacity->width(), 0)).x();
    QVERIFY(columnGap >= 11 && columnGap <= 13);
    QTest::qWait(50);
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    // Compare painted glyphs with the folder in the same row. The line
    // box includes the font descent even when the label has no descenders.
    auto *cloud = visualItemWithObjectName(visualRoot, "semanticMenuItemText-drive-menu-1");
    QVERIFY(cloud);
    const auto paintedCenter = [&](QQuickItem *leaf) {
        const auto bounds = leaf->mapRectToScene(leaf->boundingRect());
        const QRect pixels = QRectF(bounds.topLeft() * menuDpr, bounds.size() * menuDpr)
            .toAlignedRect().intersected(capture.rect());
        int top = capture.height(), bottom = -1;
        for (int y = pixels.top(); y <= pixels.bottom(); ++y) {
            for (int x = pixels.left(); x <= pixels.right(); ++x) {
                if (qGray(capture.pixel(x, y)) < 110) continue;
                top = qMin(top, y);
                bottom = qMax(bottom, y);
                break;
            }
        }
        return bottom < top ? -1.0 : (top + bottom + 1) / 2.0;
    };
    const auto baselineInRow = [menuDpr](QQuickItem *text) {
        return (text->mapToScene(QPointF(0, text->property("baselineOffset").toReal())).y()
                - text->parentItem()->mapToScene(QPointF()).y()) * menuDpr;
    };
    QVERIFY(qAbs(baselineInRow(iconRowText) - baselineInRow(cloud)) <= 1.0);
    const auto folderCenter = paintedCenter(disabledIcon);
    const auto cloudCenter = paintedCenter(cloud);
    qInfo() << "iCloud Drive physical centers: folder" << folderCenter << "label" << cloudCenter;
    QVERIFY(folderCenter > 0 && cloudCenter > 0);
    QVERIFY(qAbs(folderCenter - cloudCenter) <= 1.0);
    const auto menuCapture = qEnvironmentVariable("F4_DRIVE_MENU_CAPTURE");
    if (!menuCapture.isEmpty()) QVERIFY(fixture.window->grabWindow().save(menuCapture));


    const QColor themedText(QStringLiteral("#ff31c48d"));
    const QColor themedMuted(QStringLiteral("#ff8a5cf5"));
    const QColor themedSelected(QStringLiteral("#ff9c3d26"));
    fixture.window->setProperty("textColor", themedText);
    fixture.window->setProperty("mutedText", themedMuted);
    fixture.window->setProperty("selectedBg", themedSelected);
    QTRY_COMPARE_WITH_TIMEOUT(
        normalIcon->property("semanticIconColor").value<QColor>(),
        themedText, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(
        disabledIcon->property("semanticIconColor").value<QColor>(),
        themedMuted, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(selectedRow->property("color").value<QColor>(),
                              themedSelected, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(
        QUrlQuery(normalIcon->property("source").toUrl())
            .queryItemValue(QStringLiteral("color")),
        themedText.name(QColor::HexArgb), 3000);

    const qreal dpr = fixture.window->devicePixelRatio();
    QCOMPARE(QUrlQuery(normalGlyphSource)
                 .queryItemValue(QStringLiteral("size")),
             QStringLiteral("15"));
    QCOMPARE(QUrlQuery(normalGlyphSource)
                 .queryItemValue(QStringLiteral("dpr")),
             QString::number(dpr, 'g', 12));
    const QPointF iconOrigin = normalIcon->mapToItem(
        fixture.window->contentItem(), QPointF{});
    QVERIFY(qAbs(iconOrigin.x() * dpr - qRound(iconOrigin.x() * dpr)) < 0.001);
    QVERIFY(qAbs(iconOrigin.y() * dpr - qRound(iconOrigin.y() * dpr)) < 0.001);
    QVERIFY(qAbs(normalIcon->width() * dpr
                 - qRound(normalIcon->width() * dpr)) < 0.001);
    QVERIFY(qAbs(normalIcon->height() * dpr
                 - qRound(normalIcon->height() * dpr)) < 0.001);

    fixture.window->requestUpdate();
    QImage rendered;
    QTRY_VERIFY_WITH_TIMEOUT(
        !(rendered = fixture.window->grabWindow()).isNull(), 3000);
    QVERIFY(imageContainsColor(rendered, themedSelected));
}

void F4QuickViewSurfaceTests::semanticMenuWheelScrollKeepsSelection()
{
    auto menu = titledUserMenu("User menu", true);
    QVariantList items;
    for (int i = 0; i < 80; ++i)
        items.append(QVariantMap{{"index", i}, {"text", QStringLiteral("Row %1").arg(i)}});
    menu["items"] = items;
    auto scene = shellScene();
    scene["menus"] = QVariantList{menu};
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *root = fixture.window->contentItem();
    QQuickItem *list = nullptr;
    QTRY_VERIFY((list = visualItemWithObjectName(root, "semanticMenuList-user-menu")));
    QTRY_VERIFY(list->property("contentHeight").toReal() > list->height());
    QTRY_COMPARE(list->property("currentIndex").toInt(), 0);
    const auto viewportPoint = list->mapToScene(QPointF(list->width() / 2, list->height() / 2)).toPoint();
    const auto initialY = list->property("contentY").toReal();

    fixture.shell.clearActions();
    sendPixelWheel(fixture.window, viewportPoint, -240);
    QTRY_VERIFY(list->property("contentY").toReal() > initialY + 100);
    const qreal afterPixelWheel = list->property("contentY").toReal();
    sendAngleWheel(fixture.window, viewportPoint, -120);
    QTRY_VERIFY(list->property("contentY").toReal() > afterPixelWheel + 50);
    QTest::qWait(250);
    QVERIFY(fixture.shell.actions.isEmpty());
    QCOMPARE(list->property("currentIndex").toInt(), 0);
}

void F4QuickViewSurfaceTests::userMenuHotkeysShareAlignedColumn()
{
    auto menu = titledUserMenu("User menu", true);
    menu["items"] = QVariantList{
        QVariantMap{{"index", 0}, {"text", "W     Build"}, {"hotkey", "W"},
                    {"details", QVariantMap{{"kind", "userMenu"}, {"name", "Build"}, {"binding", "W"}}}},
        QVariantMap{{"index", 1}, {"text", "      Build"},
                    {"details", QVariantMap{{"kind", "userMenu"}, {"name", "Build"}, {"binding", ""}}}},
        QVariantMap{{"index", 2}, {"text", "F12   Misc"}, {"shortcut", QString(QChar(0x25ba))},
                    {"details", QVariantMap{{"kind", "userMenu"}, {"name", "Misc"}, {"binding", "F12"}, {"submenu", "true"}}}},
    };
    auto scene = shellScene({}, 0);
    scene["menus"] = QVariantList{menu};
    F4IconSet icons(QStringLiteral("user-menu-icons"));
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    fixture.engine.addImageProvider(icons.providerId(), new F4IconProvider());
    QVERIFY(fixture.window->setProperty("iconProvider", QVariant::fromValue(&icons)));
    auto *root = fixture.window->contentItem();
    const qreal dpr = fixture.window->devicePixelRatio();
    if (qEnvironmentVariable("QT_SCALE_FACTOR") == "1.75")
        QCOMPARE(dpr, 1.75);
    QQuickItem *first = nullptr;
    QTRY_VERIFY((first = visualItemWithObjectName(root, "semanticMenuItemText-user-menu-0")));
    QTRY_COMPARE(first->property("text").toString(), QStringLiteral("Build"));

    const auto verifyLeaf = [&](QQuickItem *leaf) {
        QVERIFY(leaf->isVisible());
        const auto origin = leaf->mapToItem(root, QPointF{});
        for (qreal coordinate : {origin.x(), origin.y()})
            QVERIFY2(qAbs(coordinate * dpr - qRound(coordinate * dpr)) < 0.001,
                     qPrintable(QStringLiteral("%1 at %2 physical pixels").arg(leaf->objectName()).arg(coordinate * dpr)));
        QCOMPARE(leaf->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1));
    };
    for (int i = 0; i < 3; ++i) {
        QQuickItem *label = nullptr;
        QTRY_VERIFY((label = visualItemWithObjectName(root, QStringLiteral("semanticMenuItemText-user-menu-%1").arg(i))));
        QCOMPARE(label->property("text").toString(), i == 2 ? QStringLiteral("Misc") : QStringLiteral("Build"));
        QCOMPARE(label->mapToItem(root, QPointF{}).x(), first->mapToItem(root, QPointF{}).x());
        verifyLeaf(label);

        const auto name = QStringLiteral("semanticMenuItem-user-menu-%1UserBinding").arg(i);
        if (i == 1) {
            QVERIFY(!visualItemWithObjectName(root, name));
            continue;
        }
        QQuickItem *binding = nullptr;
        QTRY_VERIFY((binding = visualItemWithObjectName(root, name)));
        QCOMPARE(binding->property("text").toString(), i == 0 ? QStringLiteral("W") : QStringLiteral("F12"));
        QVERIFY(binding->mapToItem(root, QPointF(binding->width(), 0)).x()
                < label->mapToItem(root, QPointF{}).x());
        verifyLeaf(binding);
    }

    QQuickItem *chevron = nullptr;
    QTRY_VERIFY((chevron = visualItemWithObjectName(root, "semanticMenuItemChevron-user-menu-2")));
    QTRY_VERIFY(chevron->isVisible());
    QTRY_COMPARE(chevron->property("status").toInt(), 1); // Image.Ready
    QCOMPARE(chevron->width(), chevron->height());
    verifyLeaf(chevron);
    auto *shortcut = visualItemWithObjectName(root, "semanticMenuItemShortcut-user-menu-2");
    QVERIFY(shortcut);
    QVERIFY(shortcut->property("text").toString().isEmpty());

    auto *submenuRow = visualItemWithObjectName(root, "semanticMenuItem-user-menu-2");
    auto *submenuLabel = visualItemWithObjectName(root, "semanticMenuItemText-user-menu-2");
    QVERIFY(submenuRow && submenuLabel);
    QImage submenuCapture;
    QTRY_VERIFY(!(submenuCapture = fixture.window->grabWindow()).isNull());
    const auto rowRect = submenuRow->mapRectToItem(root, submenuRow->boundingRect());
    const qreal labelX = submenuLabel->mapToItem(root, QPointF{}).x();
    const int left = qFloor(labelX * dpr);
    const int right = qCeil((labelX + submenuLabel->property("contentWidth").toReal()) * dpr);
    int top = submenuCapture.height();
    int bottom = -1;
    for (int y = qCeil(rowRect.top() * dpr); y < qFloor(rowRect.bottom() * dpr); ++y) {
        for (int x = left; x < right; ++x) {
            if (qGray(submenuCapture.pixel(x, y)) >= 150) {
                top = qMin(top, y);
                bottom = qMax(bottom, y);
            }
        }
    }
    QVERIFY(bottom >= top);
    const qreal inkOffset = (top + bottom + 1) / 2.0 - rowRect.center().y() * dpr;
    QVERIFY2(qAbs(inkOffset) <= 1.5,
             qPrintable(QStringLiteral("Misc ink center is %1 physical pixels from row center").arg(inkOffset)));
    const auto menuCapturePath = qEnvironmentVariable("F4_USER_MENU_SUBMENU_CAPTURE");
    if (!menuCapturePath.isEmpty())
        QVERIFY(submenuCapture.save(menuCapturePath));

    const qreal wideLabelX = first->x();
    auto items = menu.value("items").toList();
    items.removeLast();
    menu["items"] = items;
    fixture.shell.setCommandMenus({menu});
    QTRY_VERIFY((first = visualItemWithObjectName(root, "semanticMenuItemText-user-menu-0")));
    QTRY_VERIFY(first->x() < wideLabelX);
    auto *unboundLabel = visualItemWithObjectName(root, "semanticMenuItemText-user-menu-1");
    QVERIFY(unboundLabel);
    QCOMPARE(first->mapToItem(root, QPointF{}).x(), unboundLabel->mapToItem(root, QPointF{}).x());
    verifyLeaf(first);
    verifyLeaf(unboundLabel);
    auto *letter = visualItemWithObjectName(root, "semanticMenuItem-user-menu-0UserBinding");
    QVERIFY(letter);
    verifyLeaf(letter);
    const auto letterGap = [&] {
        return first->mapToItem(root, QPointF{}).x()
            - letter->mapToItem(root, QPointF(letter->property("contentWidth").toReal(), 0)).x();
    };
    QTRY_VERIFY2(letterGap() > 0 && letterGap() <= 6,
                 qPrintable(QStringLiteral("Hot letter gap: %1 logical pixels").arg(letterGap())));

    QImage capture;
    QTRY_VERIFY(!(capture = fixture.window->grabWindow()).isNull());
    const auto path = qEnvironmentVariable("F4_USER_MENU_CAPTURE");
    if (!path.isEmpty())
        QVERIFY(capture.save(path));
}

void F4QuickViewSurfaceTests::standaloneMenuTitleKeepsEmptyMenuAndActionsUsable()
{
    QVariantMap menu = titledUserMenu(QStringLiteral(" Main menu "));
    QVariantMap scene = shellScene({}, 0);
    scene.insert(QStringLiteral("menus"), QVariantList{menu});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *root = fixture.window->contentItem();
    QQuickItem *popup = nullptr;
    QQuickItem *title = nullptr;
    QQuickItem *hint = nullptr;
    QQuickItem *list = nullptr;
    QTRY_VERIFY((popup = visualItemWithObjectName(root, QStringLiteral("semanticMenuPopup-user-menu"))));
    QTRY_VERIFY((title = visualItemWithObjectName(root, QStringLiteral("semanticMenuTitle-user-menu"))));
    QTRY_VERIFY((hint = visualItemWithObjectName(root, QStringLiteral("semanticMenuBottomHint-user-menu"))));
    QTRY_VERIFY((list = visualItemWithObjectName(root, QStringLiteral("semanticMenuList-user-menu"))));
    QTRY_VERIFY(title->isVisible());
    QTRY_VERIFY(hint->isVisible());
    QCOMPARE(title->property("text").toString(), QStringLiteral("Main menu"));
    QCOMPARE(title->property("horizontalAlignment").toInt(), int(Qt::AlignLeft));
    QCOMPARE(title->property("textFormat").toInt(), int(Qt::PlainText));
    QCOMPARE(list->property("count").toInt(), 0);
    const auto titleBottom = [&] {
        return title->mapToItem(popup, QPointF(0, title->height())).y();
    };
    QTRY_VERIFY(titleBottom() <= hint->mapToItem(popup, QPointF{}).y() + 0.01);
    QVERIFY(title->width() > 0 && title->height() > 0);
    QVERIFY(hint->mapToItem(popup, QPointF(0, hint->height())).y()
            <= popup->height() + 0.01);

    // Same-ID menu patches also carry the breadcrumb when F2 enters a level.
    menu = titledUserMenu(QStringLiteral(" Local menu -> Tools <docs> "), true);
    fixture.shell.setCommandMenus({menu});
    QTRY_COMPARE(title->property("text").toString(), QStringLiteral("Local menu -> Tools <docs>"));
    QTRY_COMPARE(list->property("count").toInt(), 2);
    QQuickItem *first = nullptr;
    QQuickItem *last = nullptr;
    QTRY_VERIFY((first = visualItemWithObjectName(root, QStringLiteral("semanticMenuItem-user-menu-0"))));
    QTRY_VERIFY((last = visualItemWithObjectName(root, QStringLiteral("semanticMenuItem-user-menu-1"))));
    QTRY_VERIFY(first->mapToItem(popup, QPointF{}).y() >= titleBottom() - 0.01);
    QVERIFY(last->mapToItem(popup, QPointF(0, last->height())).y()
            <= hint->mapToItem(popup, QPointF{}).y() + 0.01);
    const qreal titledHeight = popup->height();
    const qreal titledListY = list->y();

    fixture.shell.clearActions();
    const QPoint firstCenter = first->mapToScene(
        QPointF(first->width() / 2, first->height() / 2)).toPoint();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, firstCenter);
    QTRY_VERIFY(std::any_of(fixture.shell.actions.cbegin(), fixture.shell.actions.cend(),
                           [](const QVariantMap &action) {
        return action.value(QStringLiteral("action")) == QStringLiteral("menu.activate")
            && action.value(QStringLiteral("target")) == QStringLiteral("user-menu")
            && action.value(QStringLiteral("index")).toInt() == 0;
    }));

    menu.insert(QStringLiteral("title"), QStringLiteral("   "));
    fixture.shell.setCommandMenus({menu});
    QTRY_VERIFY(!title->isVisible());
    QTRY_VERIFY(popup->height() < titledHeight);
    QCOMPARE(list->property("count").toInt(), 2);
    QTRY_VERIFY(list->y() < titledListY);
}

void F4QuickViewSurfaceTests::attachedMenusDoNotShowStandaloneTitles_data()
{
    QTest::addColumn<QVariantMap>("traits");
    QTest::newRow("menu-bar") << QVariantMap{
        {QStringLiteral("menuBarSubmenu"), true},
    };
    QTest::newRow("nested") << QVariantMap{
        {QStringLiteral("parentId"), QStringLiteral("parent-menu")},
        {QStringLiteral("anchorIndex"), 0},
    };
    QTest::newRow("dropdown") << QVariantMap{
        {QStringLiteral("presentation"), QStringLiteral("dropdown")},
        {QStringLiteral("ownerId"), QStringLiteral("menu-owner")},
    };
}

void F4QuickViewSurfaceTests::attachedMenusDoNotShowStandaloneTitles()
{
    QFETCH(QVariantMap, traits);
    QVariantMap menu = titledUserMenu(QString(), true);
    menu.remove(QStringLiteral("bottomHint"));
    for (auto it = traits.cbegin(); it != traits.cend(); ++it)
        menu.insert(it.key(), it.value());
    QVariantList menus;
    if (traits.contains(QStringLiteral("parentId"))) {
        QVariantMap parent = titledUserMenu(QString(), true);
        parent.insert(QStringLiteral("id"), QStringLiteral("parent-menu"));
        menus.append(parent);
    }
    menus.append(menu);
    QVariantMap scene = shellScene({}, 0);
    scene.insert(QStringLiteral("menus"), menus);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *root = fixture.window->contentItem();
    QQuickItem *popup = nullptr;
    QQuickItem *title = nullptr;
    QQuickItem *list = nullptr;
    QTRY_VERIFY((popup = visualItemWithObjectName(root, QStringLiteral("semanticMenuPopup-user-menu"))));
    QTRY_VERIFY((title = visualItemWithObjectName(root, QStringLiteral("semanticMenuTitle-user-menu"))));
    QTRY_VERIFY((list = visualItemWithObjectName(root, QStringLiteral("semanticMenuList-user-menu"))));
    if (traits.contains(QStringLiteral("presentation"))) {
        // A dropdown waits for its owner to publish actual scene geometry.
        // Exercise the first usable row directly below the native caption.
        auto *anchor = new QQuickItem(root);
        anchor->setPosition(QPointF(64, fixture.window->property("menuTop").toReal()));
        anchor->setSize(QSizeF(220, 32));
        QVERIFY(QMetaObject::invokeMethod(fixture.window, "registerDropdownAnchor",
            Q_ARG(QVariant, traits.value("ownerId")), Q_ARG(QVariant, QVariant::fromValue(anchor))));
        QTRY_VERIFY(popup->parentItem()->property("dropdownOpenSettled").toBool());
    }
    QVERIFY(popup->mapToScene(QPointF()).y() >= fixture.window->property("menuTop").toReal() - .001);
    const QSizeF popupSize = popup->size();
    const QRectF listGeometry(list->position(), list->size());

    menu.insert(QStringLiteral("title"), QStringLiteral("Must not add a heading"));
    menus.last() = menu;
    fixture.shell.setCommandMenus(menus);
    QTRY_COMPARE(title->property("text").toString(), QStringLiteral("Must not add a heading"));
    QVERIFY(!title->isVisible());
    QTRY_COMPARE(popup->size(), popupSize);
    QTRY_COMPARE(QRectF(list->position(), list->size()), listGeometry);
}

void F4QuickViewSurfaceTests::standaloneMenuTitleLeavesStaySharpAt175Percent()
{
    QVariantMap scene = shellScene({}, 0);
    scene.insert(QStringLiteral("menus"), QVariantList{titledUserMenu(QStringLiteral("Main menu"))});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    if (qAbs(dpr - 1.75) > 0.001)
        QSKIP("175% DPR invocation required for menu title and footer leaves");
    auto *root = fixture.window->contentItem();

    // Cover the reported empty F2 menu and the rows displaced by its title,
    // including secondary shortcut/footer text, in two live palettes.
    for (int state = 0; state < 2; ++state) {
        const QColor background(state ? QStringLiteral("#213546") : QStringLiteral("#654321"));
        const QColor foreground(state ? QStringLiteral("#f0d0a0") : QStringLiteral("#b8e2fa"));
        const QColor secondary(state ? QStringLiteral("#9ab8d6") : QStringLiteral("#d8b0e0"));
        QVERIFY(fixture.window->setProperty("dialogHeaderBg", background));
        QVERIFY(fixture.window->setProperty("textColor", foreground));
        QVERIFY(fixture.window->setProperty("mutedText", secondary));
        fixture.shell.setCommandMenus({titledUserMenu(
            state ? QStringLiteral("Local menu -> Tools") : QStringLiteral("Main menu"), state != 0)});
        fixture.window->resize(state ? 937 : 900, 640);
        QCoreApplication::processEvents();
        QStringList leafNames{
            QStringLiteral("semanticMenuTitle-user-menu"),
            QStringLiteral("semanticMenuBottomHint-user-menu"),
        };
        if (state) {
            leafNames.append({QStringLiteral("semanticMenuItemText-user-menu-0"),
                              QStringLiteral("semanticMenuItemText-user-menu-1"),
                              QStringLiteral("semanticMenuItemShortcut-user-menu-1")});
        }
        QList<QQuickItem *> leaves;
        for (const QString &name : leafNames) {
            QQuickItem *leaf = nullptr;
            QTRY_VERIFY((leaf = visualItemWithObjectName(root, name)));
            QTRY_VERIFY(leaf->isVisible());
            QTRY_VERIFY(leaf->width() > 0 && leaf->height() > 0);
            QTRY_VERIFY(qAbs(leaf->mapToItem(root, QPointF{}).x() * dpr
                             - qRound(leaf->mapToItem(root, QPointF{}).x() * dpr)) < 0.001);
            QTRY_VERIFY(qAbs(leaf->mapToItem(root, QPointF{}).y() * dpr
                             - qRound(leaf->mapToItem(root, QPointF{}).y() * dpr)) < 0.001);
            const QPointF origin = leaf->mapToItem(root, QPointF{});
            const QPointF ux = leaf->mapToItem(root, QPointF(1, 0)) - origin;
            const QPointF uy = leaf->mapToItem(root, QPointF(0, 1)) - origin;
            QVERIFY((ux - QPointF(1, 0)).manhattanLength() < 0.001);
            QVERIFY((uy - QPointF(0, 1)).manhattanLength() < 0.001);
            if (name.contains(QStringLiteral("Title"))
                || name.contains(QStringLiteral("BottomHint"))) {
                QVERIFY(qAbs(leaf->width() * dpr - qRound(leaf->width() * dpr)) < 0.001);
                QVERIFY(qAbs(leaf->height() * dpr - qRound(leaf->height() * dpr)) < 0.001);
            }
            QCOMPARE(leaf->property("renderType").toInt(), int(QQuickWindow::NativeTextRendering));
            qInfo().noquote() << QStringLiteral("[FIX:menu-title] %1 physical=(%2,%3) DPR=%4")
                .arg(name).arg(origin.x() * dpr).arg(origin.y() * dpr).arg(dpr);
            leaves.append(leaf);
        }
        fixture.window->requestUpdate();
        QImage frame;
        QTRY_VERIFY_WITH_TIMEOUT(!(frame = fixture.window->grabWindow()).isNull(), 3000);
        for (QQuickItem *leaf : leaves) {
            const QPointF origin = leaf->mapToItem(root, QPointF{});
            const QRect crop(qRound(origin.x() * dpr), qRound(origin.y() * dpr),
                             qRound(leaf->width() * dpr), qRound(leaf->height() * dpr));
            QVERIFY(frame.rect().contains(crop));
            const QImage renderedLeaf = frame.copy(crop);
            const QColor expected = leaf->objectName().contains(QStringLiteral("BottomHint"))
                || leaf->objectName().contains(QStringLiteral("Shortcut")) ? secondary : foreground;
            QVERIFY2(imageContainsColor(renderedLeaf, expected), qPrintable(leaf->objectName()));
            if (leaf->objectName().contains(QStringLiteral("Title")))
                QVERIFY(imageContainsColor(renderedLeaf, background));
        }
        const QString capture = qEnvironmentVariable("F4_MENU_TITLE_TEST_CAPTURE");
        if (!capture.isEmpty())
            QVERIFY(frame.save(capture + QStringLiteral("-%1.png").arg(state)));
    }
}

void F4QuickViewSurfaceTests::historyFirstVisibleFrameHasFinalPosition()
{
    QuickViewFixture fixture(shellScene({}, 0));
    QVERIFY(fixture.window);
    QTest::qWait(50);
    auto *root = fixture.window->contentItem();
    QVariantList items;
    for (int i = 0; i < 100; ++i)
        items.append(QVariantMap{{"index", i}, {"text", QString("entry %1").arg(i)},
            {"details", QVariantMap{{"kind", "history"}, {"primary", QString("entry %1").arg(i)}}}});
    QVariantMap menu{{"id", "history-first"}, {"kind", "menu"}, {"role", "vmenu"},
        {"title", "History"}, {"x", 4}, {"y", 1}, {"w", 70}, {"h", 28},
        {"selected", 99}, {"top", 70}, {"viewHeight", 30}, {"items", items}};
    int frames = 0;
    QStringList errors;
    qreal firstOffset = 0;
    const auto inspectVisiblePosition = [&] {
        auto *list = visualItemWithObjectName(root, "semanticMenuList-history-first");
        if (!list || !list->isVisible() || list->opacity() == 0)
            return;
        const auto offset = list->property("contentY").toReal();
        if (frames++ == 0)
            firstOffset = offset;
        if (qAbs(offset - firstOffset) > .01)
            errors.append(QString("visible offset changed: %1 -> %2").arg(firstOffset).arg(offset));
        auto *last = visualItemWithObjectName(root, "semanticMenuItem-history-first-99");
        if (!last) {
            errors.append("selected row missing from visible frame");
            return;
        }
        const auto rect = last->mapRectToItem(list, QRectF(0, 0, last->width(), last->height()));
        if (rect.top() < -.01 || rect.bottom() > list->height() + .01)
            errors.append(QString("selected row outside first viewport: %1 / %2").arg(rect.bottom()).arg(list->height()));
    };
    const auto connection = QObject::connect(fixture.window, &QQuickWindow::afterAnimating, fixture.window, inspectVisiblePosition);
    fixture.shell.setCommandMenus({menu});
    inspectVisiblePosition();
    QTest::qWait(50);
    // The full semantic scene can follow the direct menu-open publication.
    fixture.shell.setScene([&] {
        auto scene = shellScene({}, 0);
        scene.insert("menus", QVariantList{menu});
        return scene;
    }());
    QTest::qWait(200);
    QObject::disconnect(connection);
    QVERIFY(frames > 0);
    qInfo() << "[FIX:history-first-frame]" << frames << "frames" << errors;
    QVERIFY2(errors.isEmpty(), qPrintable(errors.join('\n')));
}

void F4QuickViewSurfaceTests::historyLastRowFitsNativeViewport_data()
{
    QTest::addColumn<QString>("columns");
    QTest::addColumn<bool>("highlighted");
    QTest::newRow("command") << QString("command") << true;
    QTest::newRow("viewer-editor") << QString("dated") << true;
    QTest::newRow("command-plain") << QString("command") << false;
    QTest::newRow("folders-plain") << QString("dated") << false;
}

void F4QuickViewSurfaceTests::historyLastRowFitsNativeViewport()
{
    QFETCH(QString, columns);
    QFETCH(bool, highlighted);
    auto scene = shellScene({}, 0);
    QVariantList items;
    for (int i = 0; i < 100; ++i)
        items.append(QVariantMap{{"index", i},
            {"details", QVariantMap{{"kind", "history"}, {"columns", columns},
                {"primary", QString("echo <item> %1").arg(i)}, {"path", "/work/example"},
                {"date", "2026-09-13 12:34:56"}, {"primaryMatches", highlighted ? "1111" : ""}}}});
    QVariantMap menu{{"id", "history-fit"}, {"kind", "menu"}, {"role", "vmenu"},
        {"presentation", columns == "command" ? "fullWidth" : "window"},
        {"title", "Commands History"}, {"x", 4}, {"y", 1}, {"w", 70}, {"h", 28},
        {"bottomHint", "Enter Esc Ins Ctrl+T F3 Ctrl+F10 Ctrl+Left/Right F2 Ctrl+F2 Ctrl+Shift+Enter Ctrl+PgDn Shift+Del Del Ctrl+C/Ins"},
        {"selected", 99}, {"top", 70}, {"viewHeight", 30}, {"items", items}};
    scene.insert("menus", QVariantList{menu});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
#ifdef Q_OS_WIN
    // Monaco is the fixture's macOS default; use an installed Windows face.
    fixture.engine.rootContext()->setContextProperty("f4GuiFontFamily", "Consolas");
#endif
    fixture.window->resize(1000, 640);
    auto *root = fixture.window->contentItem();
    QQuickItem *list = nullptr;
    QTRY_VERIFY((list = visualItemWithObjectName(root, "semanticMenuList-history-fit")));
    QTest::qWait(100);
    if (columns == "command") {
        auto *popup = visualItemWithObjectName(root, "semanticMenuPopup-history-fit");
        QVERIFY(popup);
        QCOMPARE(popup->mapToItem(root, QPointF()).x(), 0.0);
        QCOMPARE(popup->width(), qreal(fixture.window->width()));
    }
    auto *hint = visualItemWithObjectName(root, "semanticMenuBottomHint-history-fit");
    auto *scrollBar = visualItemWithObjectName(root, "semanticMenuScrollBar-history-fit");
    QVERIFY(scrollBar && scrollBar->isVisible());
    QCOMPARE(scrollBar->property("thickness").toReal(), 16.0);
    auto *handle = visualItemWithObjectName(root, "semanticMenuScrollBar-history-fitHandle");
    QVERIFY(handle && handle->isVisible());
    const auto handlePhysical = handle->mapToItem(root, QPointF()) * fixture.window->devicePixelRatio();
    QVERIFY(qAbs(handlePhysical.x() - qRound64(handlePhysical.x())) < .02);
    QVERIFY(qAbs(handlePhysical.y() - qRound64(handlePhysical.y())) < .02);
    QVERIFY(hint && hint->isVisible());
    QCOMPARE(hint->property("text").toString(), menu.value("bottomHint").toString());
    const auto hintOrigin = hint->mapToItem(root, QPointF());
    const auto hintPhysical = hintOrigin * fixture.window->devicePixelRatio();
    QVERIFY(qAbs(hintPhysical.x() - qRound64(hintPhysical.x())) < .02);
    QVERIFY(qAbs(hintPhysical.y() - qRound64(hintPhysical.y())) < .02);
    QVERIFY(QLineF(hint->mapToItem(root, QPointF(1,0))-hintOrigin, QPointF(1,0)).length() < .0001);
    QVERIFY(QLineF(hint->mapToItem(root, QPointF(0,1))-hintOrigin, QPointF(0,1)).length() < .0001);
    QVERIFY(hintOrigin.y() >= list->mapToItem(root, QPointF(0,list->height())).y());
    QQuickItem *last = nullptr;
    QTRY_VERIFY((last = visualItemWithObjectName(root, "semanticMenuItem-history-fit-99")));
    const auto rowRect = last->mapRectToItem(list, QRectF(0, 0, last->width(), last->height()));
    qInfo() << "[FIX:history-viewport] last row" << rowRect << "viewport" << list->height();
    QVERIFY2(rowRect.top() >= -.01 && rowRect.bottom() <= list->height()+.01,
        qPrintable(QString("last bottom=%1 viewport=%2").arg(rowRect.bottom()).arg(list->height())));
    auto *text = visualItemWithObjectName(root, "semanticHistory-history-fit-99-primary");
    QVERIFY(text);
    const QPointF origin = text->mapToItem(root, QPointF());
    const QPointF physical = origin * fixture.window->devicePixelRatio();
    QVERIFY(qAbs(physical.x()-qRound64(physical.x())) < .02);
    QVERIFY(qAbs(physical.y()-qRound64(physical.y())) < .02);
    QVERIFY(QLineF(text->mapToItem(root, QPointF(1,0))-origin, QPointF(1,0)).length() < .0001);
    QVERIFY(QLineF(text->mapToItem(root, QPointF(0,1))-origin, QPointF(0,1)).length() < .0001);
    const bool styled = highlighted || columns == "command";
    QCOMPARE(text->property("text").toString().contains("<font color="), styled);
    QVERIFY(text->property("text").toString().contains(styled ? "&lt;item&gt;" : "<item>"));
    QCOMPARE(text->property("text").toString().contains("#75d977"), columns == "command" && !highlighted);
    qreal previousRight = text->mapToItem(root, QPointF(text->width(),0)).x();
    for (const auto &column : {QString("path"), QString("date")}) {
        auto *leaf = visualItemWithObjectName(root, "semanticHistory-history-fit-99-" + column);
        if (column == "path" && columns == "dated") {
            QVERIFY(!leaf);
            continue;
        }
        QVERIFY(leaf && leaf->isVisible());
        if (column == "date") {
            const QFontMetricsF metrics(leaf->property("font").value<QFont>());
            QVERIFY(qAbs(metrics.horizontalAdvance("i") - metrics.horizontalAdvance("W")) < .01);
        }
        const auto p = leaf->mapToItem(root, QPointF());
        QVERIFY(p.x() > previousRight);
        previousRight = p.x() + leaf->width();
        QVERIFY(previousRight <= scrollBar->mapToItem(root, QPointF()).x());
        const auto physical = p * fixture.window->devicePixelRatio();
        QVERIFY(qAbs(physical.x()-qRound64(physical.x())) < .02);
        QVERIFY(qAbs(physical.y()-qRound64(physical.y())) < .02);
        QVERIFY(QLineF(leaf->mapToItem(root,QPointF(1,0))-p,QPointF(1,0)).length() < .0001);
        QVERIFY(QLineF(leaf->mapToItem(root,QPointF(0,1))-p,QPointF(0,1)).length() < .0001);
        QVERIFY(leaf->property("color") != text->property("color"));
    }
    if (qEnvironmentVariableIsSet("F4_HISTORY_CAPTURE"))
        QVERIFY(fixture.window->grabWindow().save(qEnvironmentVariable("F4_HISTORY_CAPTURE") + "-" + columns + ".png"));
    // A scroll acknowledgement keeps the cursor unchanged, intentionally off
    // screen. A subsequent keyboard selection must become visible again.
    const qreal bottomOffset = list->property("contentY").toReal();
    fixture.shell.deliverCommandMenuStates({QVariantMap{{"id", "history-fit"}, {"selected",99}, {"top",70}}});
    QTest::qWait(30);
    QCOMPARE(list->property("contentY").toReal(), bottomOffset);
    for (int index = 98; index >= 94; --index) {
        fixture.shell.deliverCommandMenuStates({QVariantMap{{"id", "history-fit"}, {"selected",index}, {"top",70}}});
        QTest::qWait(30);
        qInfo() << "[FIX:history-keyboard-scroll] selected" << index
                << "offset" << list->property("contentY").toReal() << "expected" << bottomOffset;
        QCOMPARE(list->property("contentY").toReal(), bottomOffset);
    }
    fixture.shell.deliverCommandMenuStates({QVariantMap{{"id", "history-fit"}, {"selected",99}, {"top",70}}});
    QTest::qWait(30);
    QCOMPARE(list->property("contentY").toReal(), bottomOffset);
    fixture.shell.deliverCommandMenuStates({QVariantMap{{"id", "history-fit"}, {"selected",99}, {"top",20}}});
    QTRY_VERIFY(list->property("contentY").toReal() < bottomOffset - 100);
    fixture.shell.deliverCommandMenuStates({QVariantMap{{"id", "history-fit"}, {"selected",98}, {"top",69}}});
    QTest::qWait(50);
    auto *selected = visualItemWithObjectName(root, "semanticMenuItem-history-fit-98");
    QVERIFY(selected);
    const auto selectedRect = selected->mapRectToItem(list, QRectF(0,0,selected->width(),selected->height()));
    QVERIFY2(selectedRect.top() >= -.01 && selectedRect.bottom() <= list->height()+.01,
        qPrintable(QString("selection bottom=%1 viewport=%2 contentY=%3").arg(selectedRect.bottom()).arg(list->height()).arg(list->property("contentY").toReal())));
    const qreal hoverOffset = list->property("contentY").toReal();
    auto *overlay = list->parentItem()->parentItem();
    auto *hoveredRow = visualItemWithObjectName(root, "semanticMenuItem-history-fit-90");
    QVERIFY(hoveredRow);
    const QPoint pointer = hoveredRow->mapToItem(root, QPointF(80,hoveredRow->height()/2)).toPoint();
    moveNativePointer(fixture.window, pointer, 10);
    moveNativePointer(fixture.window, pointer + QPoint(5,0), 10);
    QTRY_COMPARE(overlay->property("pointerSelectedIndex").toInt(), 90);
    QTest::qWait(20);
    QCOMPARE(list->property("contentY").toReal(), hoverOffset);
    fixture.shell.deliverCommandMenuStates({QVariantMap{{"id","history-fit"},{"selected",90},{"top",69}}});
    QTest::qWait(30);
    QCOMPARE(list->property("contentY").toReal(), hoverOffset);

    auto *dialog = visualItemWithObjectName(root, "semanticDialog-history-fit");
    QVERIFY(dialog);
    auto *maximize = visualItemWithObjectName(dialog, "dialogMaximizeButton");
    auto *close = visualItemWithObjectName(dialog, "dialogCloseButton");
    QVERIFY(maximize && maximize->isVisible() && close && close->isVisible());
    const auto checkChrome = [&]() {
        for (auto *leaf : {visualItemWithObjectName(dialog, "semanticDialogTitle"),
                          visualItemWithObjectName(maximize, "titleBarButtonIcon"),
                          visualItemWithObjectName(close, "titleBarButtonIcon")}) {
            QVERIFY(leaf && leaf->isVisible());
            const auto origin = leaf->mapToItem(root, QPointF());
            for (qreal value : {origin.x(), origin.y()}) {
                const auto physical = value * fixture.window->devicePixelRatio();
                QVERIFY2(qAbs(physical-qRound64(physical)) < .02,
                    qPrintable(QString("%1: %2 physical px").arg(leaf->objectName()).arg(physical,0,'f',6)));
            }
            QCOMPARE(leaf->mapToItem(root,QPointF(1,0))-origin, QPointF(1,0));
            QCOMPARE(leaf->mapToItem(root,QPointF(0,1))-origin, QPointF(0,1));
        }
    };
    checkChrome();
    const auto clickControl = [&](QQuickItem *item) {
        const auto point = item->mapToItem(root, QPointF(item->width()/2,item->height()/2)).toPoint();
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, point);
    };
    const QSizeF restored(dialog->width(), dialog->height());
    clickControl(maximize);
    QTRY_VERIFY(dialog->property("maximized").toBool());
    QTest::qWait(30);
    checkChrome();
    clickControl(maximize);
    QTRY_VERIFY(!dialog->property("maximized").toBool());
    QCOMPARE(QSizeF(dialog->width(), dialog->height()), restored);
    auto *resize = visualItemWithObjectName(dialog, "dialogResizeBottomRight");
    QVERIFY(resize && resize->isVisible());
    const auto corner = resize->mapToItem(root, QPointF(resize->width()/2,resize->height()/2)).toPoint();
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, corner);
    moveNativePointer(fixture.window, corner-QPoint(70,50), 20);
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, corner-QPoint(70,50));
    QTRY_VERIFY(dialog->width() < restored.width() && dialog->height() < restored.height());
    QTest::qWait(30);
    checkChrome();
    fixture.shell.clearActions();
    clickControl(close);
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "menu.close");
    QCOMPARE(fixture.shell.actions.last().value("target").toString(), "history-fit");
}

void F4QuickViewSurfaceTests::menuScrollBarUsesNativeExtentAndCommitsMouseDrag()
{
    const auto menuWithRows = [](int count, bool withSeparators = false) {
        QVariantList items;
        items.reserve(count);
        for (int index = 0; index < count; ++index) {
            const bool separator = withSeparators && index > 0
                && index % 5 == 0;
            items.append(QVariantMap{
                {QStringLiteral("index"), index},
                {QStringLiteral("text"),
                 QStringLiteral("Language row %1").arg(index)},
                {QStringLiteral("separator"), separator},
                {QStringLiteral("disabled"), false},
            });
        }
        return QVariantMap{
            {QStringLiteral("id"), QStringLiteral("language-menu")},
            {QStringLiteral("kind"), QStringLiteral("menu")},
            {QStringLiteral("role"), QStringLiteral("vmenu")},
            {QStringLiteral("x"), 20},
            {QStringLiteral("y"), 4},
            {QStringLiteral("w"), 30},
            {QStringLiteral("h"), 4},
            {QStringLiteral("selected"), 0},
            // Deliberately contradict the native popup. The old indicator used
            // this console-derived value and appeared even though every row fit.
            {QStringLiteral("viewHeight"), 1},
            {QStringLiteral("top"), 0},
            {QStringLiteral("items"), items},
        };
    };

    QVariantMap scene = shellScene({}, 0);
    scene.insert(QStringLiteral("menus"),
                 QVariantList{menuWithRows(18, true)});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);

    QQuickItem *const visualRoot = fixture.window->contentItem();
    QQuickItem *popup = nullptr;
    QQuickItem *list = nullptr;
    QQuickItem *scrollBar = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (popup = visualItemWithObjectName(
             visualRoot, QStringLiteral("semanticMenuPopup-language-menu"))),
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (list = visualItemWithObjectName(
             visualRoot, QStringLiteral("semanticMenuList-language-menu"))),
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (scrollBar = visualItemWithObjectName(
             visualRoot,
             QStringLiteral("semanticMenuScrollBar-language-menu"))),
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(list->property("contentHeight").toReal() > 0,
                             3000);
    const qreal exactContentHeight = popup->parentItem()
        ->property("menuContentHeight").toReal();
    const QString extentDetails = QStringLiteral(
        "exact=%1, estimated=%2, list=%3, popup=%4")
        .arg(exactContentHeight)
        .arg(list->property("contentHeight").toReal())
        .arg(list->height())
        .arg(popup->height());
    QVERIFY2(!scrollBar->property("nativeOverflow").toBool(),
             qPrintable(extentDetails));
    QVERIFY2(!scrollBar->isVisible(),
             "a native popup that fits every item must not show a scrollbar");

    fixture.shell.setCommandMenus(QVariantList{menuWithRows(80)});
    QTRY_VERIFY_WITH_TIMEOUT(
        list->property("contentHeight").toReal() > list->height(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(scrollBar->isVisible(), 3000);
    QCOMPARE(scrollBar->property("thickness").toReal(), 8.0);
    const QPointF scrollBarRight = scrollBar->mapToItem(
        popup, QPointF(scrollBar->width(), 0));
    QVERIFY2(qAbs(scrollBarRight.x() - popup->width()) < 0.01,
             "menu scrollbar must be flush with the popup's right edge");

    const QColor themedHandle(QStringLiteral("#ff6a5acd"));
    QVERIFY(fixture.window->setProperty("galleryScrollBarHandleColor",
                                        themedHandle));
    QTRY_COMPARE_WITH_TIMEOUT(
        scrollBar->property("handleColor").value<QColor>(),
        themedHandle, 3000);

    const qreal dpr = fixture.window->devicePixelRatio();
    const QPointF scrollOrigin = scrollBar->mapToItem(visualRoot, QPointF{});
    for (const qreal coordinate : {scrollOrigin.x(), scrollOrigin.y(),
                                   scrollBar->width(), scrollBar->height()}) {
        QVERIFY2(qAbs(coordinate * dpr - qRound(coordinate * dpr)) < 0.001,
                 "menu scrollbar geometry must remain on physical pixels");
    }

    auto *const handle = qobject_cast<QQuickItem *>(
        scrollBar->property("contentItem").value<QObject *>());
    QVERIFY(handle);
    QTRY_VERIFY_WITH_TIMEOUT(handle->height() > 1, 3000);
    const QPoint start = handle->mapToScene(
        QPointF(handle->width() / 2, handle->height() / 2)).toPoint();
    const QPoint end = scrollBar->mapToScene(
        QPointF(scrollBar->width() / 2,
                scrollBar->height() - handle->height() / 2 - 2)).toPoint();

    fixture.shell.clearActions();
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, start);
    QTRY_VERIFY_WITH_TIMEOUT(scrollBar->property("pressed").toBool(), 1500);
    QTest::mouseMove(fixture.window, end, 30);
    QTRY_VERIFY_WITH_TIMEOUT(list->property("contentY").toReal() > 1, 1500);
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, end);
    QTRY_VERIFY_WITH_TIMEOUT(!scrollBar->property("pressed").toBool(), 1500);

    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 1500);
    const QVariantMap action = fixture.shell.actions.constFirst();
    QCOMPARE(action.value(QStringLiteral("target")).toString(),
             QStringLiteral("language-menu"));
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("menu.scroll"));
    QVERIFY(action.contains(QStringLiteral("top")));
    QVERIFY(action.value(QStringLiteral("top")).toInt() > 0);
    QVERIFY(!action.contains(QStringLiteral("delta")));

    // ListView's estimated contentHeight may lag or overshoot after replacing
    // a long uniform model with the real menu shape (short separators mixed
    // with normal rows). Visibility follows exact semantic row geometry.
    fixture.shell.setCommandMenus(
        QVariantList{menuWithRows(18, true)});
    QTRY_VERIFY_WITH_TIMEOUT(
        !scrollBar->property("nativeOverflow").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!scrollBar->isVisible(), 3000);

    // The larger Options-shaped menu also needs no scrollbar in a window
    // whose native body can present every row.
    fixture.window->resize(900, 1000);
    fixture.shell.setCommandMenus(
        QVariantList{menuWithRows(26, true)});
    QTRY_VERIFY_WITH_TIMEOUT(
        !scrollBar->property("nativeOverflow").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!scrollBar->isVisible(), 3000);
}

void F4QuickViewSurfaceTests::f9MenuOverlaysPathRowWithoutMovingContent()
{
    auto scene = shellScene({}, 0);
    QVariantMap bar{{"active", false}, {"items", QVariantList{
        QVariantMap{{"index", 0}, {"text", "Left"}},
        QVariantMap{{"index", 1}, {"text", "Files"}},
        QVariantMap{{"index", 2}, {"text", "Commands"}}}}};
    scene.insert("menuBar", bar);
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    QVERIFY(qAbs(dpr - 1.75) < .001);
    auto *menu = fixture.item("panelMenuBar");
    auto *header = fixture.item("panelHeader-0");
    auto *panel = fixture.item("galleryPanelContent-0");
    auto *title = fixture.item("titleBar");
    QVERIFY(menu && header && panel && title);
    QVERIFY(!menu->isVisible());
    const QPointF before = panel->mapToScene(QPointF());
    const QSizeF sizeBefore = panel->size();
    const QImage pathChrome = fixture.window->grabWindow();
    const int chromeX = qRound(menu->width() * .7 * dpr);
    const int chromeTop = qRound(header->mapToScene(QPointF()).y() * dpr);
    const int chromeBottom = qRound((header->mapToScene(QPointF()).y() + header->height()) * dpr) - 1;
    bar.insert("active", true);
    scene.insert("menuBar", bar);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(menu->isVisible());
    QCOMPARE(menu->mapToScene(QPointF()).y(), header->mapToScene(QPointF()).y());
    QCOMPARE(menu->height(), header->height());
    QCOMPARE(menu->width(), fixture.window->contentItem()->width());
    QVERIFY(menu->parentItem() != title);
    QCOMPARE(panel->mapToScene(QPointF()), before);
    QCOMPARE(panel->size(), sizeBefore);
    QTest::qWait(80);
    const QImage menuChrome = fixture.window->grabWindow();
    qInfo() << "[FIX:f9-path-chrome] background and separator pixels"
            << menuChrome.pixelColor(chromeX, chromeTop + 2)
            << menuChrome.pixelColor(chromeX, chromeBottom);
    QCOMPARE(menuChrome.pixelColor(chromeX, chromeTop + 2), pathChrome.pixelColor(chromeX, chromeTop + 2));
    QCOMPARE(menuChrome.pixelColor(chromeX, chromeBottom), pathChrome.pixelColor(chromeX, chromeBottom));
    auto *separator = fixture.item("panelMenuBarSeparator");
    QVERIFY(separator);
    const auto separatorOrigin = separator->mapToScene(QPointF());
    QCOMPARE(separatorOrigin.y() + separator->height(), header->mapToScene(QPointF()).y() + header->height());
    QVERIFY(qAbs(separatorOrigin.y() * dpr - qRound64(separatorOrigin.y() * dpr)) < .001);
    QVERIFY(qAbs(separator->height() * dpr - qRound64(separator->height() * dpr)) < .001);
    for (int index = 0; index < 3; ++index) {
        auto *text = visualItemWithObjectNamePrefix(menu, QString("semanticMenuBarLabel-%1").arg(index));
        QVERIFY2(text && text->isVisible(), qPrintable(QString("missing/hidden menu label %1").arg(index)));
        const auto origin = text->mapToScene(QPointF());
        const auto physical = origin * dpr;
        QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < .001
            && qAbs(physical.y() - qRound64(physical.y())) < .001,
            qPrintable(QString("menu leaf %1,%2 physical").arg(physical.x()).arg(physical.y())));
        QCOMPARE(text->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(text->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    }
    QVERIFY(fixture.window->grabWindow().save("/tmp/f4-f9-path-overlay-175.png"));
    bar.insert("active", false);
    scene.insert("menuBar", bar);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!menu->isVisible());
    QCOMPARE(panel->mapToScene(QPointF()), before);
    QCOMPARE(panel->size(), sizeBefore);
}

void F4QuickViewSurfaceTests::rightPanelFileIconsKeepNativeRasterAt175Percent_data()
{
    QTest::addColumn<QString>("asset");
    QTest::newRow("lucide") << QString();
    QTest::newRow("zoin-python") << QStringLiteral("python");
    QTest::newRow("zoin-folder") << QStringLiteral("folders");
}

void F4QuickViewSurfaceTests::rightPanelFileIconsKeepNativeRasterAt175Percent()
{
    QFETCH(QString, asset);
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    if (qAbs(dpr - 1.75) > .001)
        QSKIP("Requires a 175% display");
    class DiagnosticIconProvider final : public QQuickImageProvider {
    public:
        DiagnosticIconProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
        QImage requestImage(const QString &id, QSize *size, const QSize &requested) override {
            auto result = provider.requestImage(id, size, requested);
            rasterSizes.insert(id, result.size());
            ++requests[id];
            return result;
        }
        F4IconProvider provider;
        QMap<QString, QSize> rasterSizes;
        QMap<QString, int> requests;
    };
    F4IconSet icons(QStringLiteral("right-grid-icons"));
    auto *provider = new DiagnosticIconProvider();
    fixture.engine.addImageProvider(QStringLiteral("right-grid-icons"), provider);
    fixture.window->setProperty("iconProvider", QVariant::fromValue(static_cast<QObject *>(&icons)));
    ZoinGallery::RuntimeOptions options;
    options.persistentCache = false;
    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine, options);
    auto *session = runtime->createExternalSession("right-icon-grid-diagnostic");
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    QVariantMap style{{"iconKey", "folder"}};
    const QUrl assetSource(QStringLiteral("qrc:/F4QtHost/icons/zoin/%1.svg").arg(asset));
    const bool isFolder = asset != QStringLiteral("python");
    if (!asset.isEmpty()) {
        style = {{"icon", assetSource.toString()}, {"tintIcon", true},
                 {"color", "#499eea"}, {"marker", "*"}};
    }
    QVERIFY(session->applyExternalCatalog({QVariantMap{
        {"entryId", "icon"}, {"index", 0}, {"name", isFolder ? "Folder" : "1.py"},
        {"highlightStyle", style}, {"isDir", isFolder}}, QVariantMap{
        {"entryId", "second"}, {"index", 1}, {"name", "second.txt"}}}, 1));
    QVERIFY(session->applyExternalState("second", 1, {}, 1));
    fixture.gallery.showPanel(QUrl("qrc:/F4QtHost/qml/GalleryPanelHost.qml"), session);
    auto *panel = fixture.item("filePanel-1");
    QVERIFY(panel);
    QVariantMap descriptor = panel->property("panel").toMap();
    descriptor.insert("galleryLayoutMode", "details");
    fixture.shell.deliverCompactPresentation({{"side", 1}, {"panel", descriptor}});
    auto *content = fixture.item("galleryPanelContent-1");
    QVERIFY(content);
    QObject *loaded = nullptr;
    QTRY_VERIFY((loaded = content->property("item").value<QObject *>()));
    auto *view = qobject_cast<QQuickItem *>(loaded);
    QVERIFY(view);
    for (const int width : {1400, 1401, 1537, 2400}) {
        fixture.window->resize(width, 640);
        QTest::qWait(150);
        auto *icon = visualItemWithObjectName(view, "galleryFallbackIcon-0");
        QVERIFY(icon);
        QTRY_COMPARE(icon->property("status").toInt(), 1);
        const QPointF origin = icon->mapToScene(QPointF());
        qInfo() << "ICON-GRID" << width << "DPR" << dpr << "physical" << origin*dpr
                << "extent" << icon->size()*dpr << "source" << icon->property("source");
        QVERIFY2(qAbs(origin.x()*dpr-qRound64(origin.x()*dpr)) < .001
                 && qAbs(origin.y()*dpr-qRound64(origin.y()*dpr)) < .001,
                 qPrintable(QString("right icon physical origin %1,%2").arg(origin.x()*dpr).arg(origin.y()*dpr)));
        QCOMPARE(icon->mapToScene(QPointF(1,0))-origin, QPointF(1,0));
        QCOMPARE(icon->mapToScene(QPointF(0,1))-origin, QPointF(0,1));
        const QString route = F4IconProvider::routeId(icon->property("source").toUrl());
        const QSize extent(qRound(icon->width()*dpr), qRound(icon->height()*dpr));
        QTRY_VERIFY(provider->rasterSizes.contains(route));
        QCOMPARE(provider->rasterSizes.value(route), extent);
        QCOMPARE(provider->requests.value(route), 1);
        if (asset.isEmpty())
            continue;

        const QRect region((origin * dpr).toPoint(), extent);
        const QImage frame = fixture.window->grabWindow();
        QVERIFY(frame.rect().contains(region.adjusted(-1, 0, 0, 0)));
        const auto background = frame.pixelColor(region.topLeft() - QPoint(1, 0));
        const auto tint = icon->property("effectiveIconColor").value<QColor>();
        const QImage actual = frame.copy(region);
        const QImage expected = renderSvgReference(assetSource, extent, tint, background, true);
        const QString capture = qEnvironmentVariable("ZOIN_PIXEL_CAPTURE_DIR");
        if (!capture.isEmpty()) {
            const QString prefix = QDir(capture).filePath(QString("%1-%2").arg(asset).arg(width));
            QVERIFY(actual.save(prefix + "-actual.png"));
            QVERIFY(expected.save(prefix + "-reference.png"));
        }
        const auto difference = exactImageDifference(actual, expected);
        QVERIFY2(difference.isEmpty(), qPrintable(difference));
    }
}

void F4QuickViewSurfaceTests::workspaceSwitchRetainsGalleryViewAt175Percent()
{
    auto scene = shellScene({}, 0);
    QuickViewFixture fixture(scene, true);
    QVERIFY(fixture.window);
    ZoinGallery::RuntimeOptions options;
    options.persistentCache = false;
    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine, options);
    auto *session = runtime->createExternalSession("retained-panel-test");
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    QVERIFY(session->applyExternalCatalog({QVariantMap{
        {"entryId", "file"}, {"index", 0}, {"name", "Small secondary text.txt"},
        {"size", 1234}, {"isDir", false}}}, 1));
    fixture.gallery.showPanel(QUrl("qrc:/F4QtHost/qml/GalleryPanelHost.qml"), session);
    auto *content = fixture.item("galleryPanelContent-0");
    QVERIFY(content);
    QObject *first = nullptr;
    QTRY_VERIFY((first = content->property("item").value<QObject *>()));
    auto *root = fixture.item("filePanel-0");
    QVariantMap original = root->property("panel").toMap();
    QVariantMap next = original;
    next.insert("id", "second-panel");
    next.insert("path", "C:/second-panel");
    next.insert("galleryLayoutMode", "details");
    next.insert("galleryColumns", QVariantList{
        QVariantMap{{"id", "name"}, {"role", "name"}, {"title", "Name"}, {"width", 50}},
        QVariantMap{{"id", "size"}, {"role", "size"}, {"title", "Size"}, {"width", 14}}});
    fixture.shell.deliverCompactPresentation({{"side", 0}, {"panel", next}});
    QObject *second = nullptr;
    QTRY_VERIFY((second = content->property("item").value<QObject *>()));
    QVERIFY(second != first);
    QVERIFY(!qobject_cast<QQuickItem *>(first)->isVisible());
    QCOMPARE(first->property("panel").toMap().value("id"), original.value("id"));
    QCOMPARE(second->property("panel").toMap().value("id"), next.value("id"));
    QCOMPARE(root->property("registeredGalleryPanelHost").value<QObject *>(), second);
    QTest::qWait(80);
    int leaves = 0;
    const auto visit = [&](auto &&self, QQuickItem *item) -> void {
        if (!item->isVisible()) return;
        const QString type = item->metaObject()->className();
        if (type.startsWith("QQuickText") || type.startsWith("QQuickImage")) {
            if (item->width() > 0 && item->height() > 0) {
                QVERIFY2(!item->objectName().isEmpty(), qPrintable(type));
                const QPointF origin = item->mapToScene(QPointF());
                const QPointF physical = origin * fixture.window->devicePixelRatio();
                QVERIFY2(qAbs(physical.x()-qRound64(physical.x())) < .001
                    && qAbs(physical.y()-qRound64(physical.y())) < .001, qPrintable(item->objectName()+" "+QString::number(physical.x())+","+QString::number(physical.y())));
                QCOMPARE(item->mapToScene(QPointF(1,0))-origin, QPointF(1,0));
                QCOMPARE(item->mapToScene(QPointF(0,1))-origin, QPointF(0,1));
                ++leaves;
            }
        }
        for (auto *child : item->childItems()) self(self, child);
    };
    visit(visit, qobject_cast<QQuickItem *>(second));
    QVERIFY(leaves > 0);
    QVERIFY(fixture.window->grabWindow().save("/tmp/f4-retained-details-175.png"));
    fixture.shell.deliverCompactPresentation({{"side", 0}, {"panel", original}});
    QTRY_COMPARE(content->property("item").value<QObject *>(), first);
    QTest::qWait(80);
    leaves = 0;
    visit(visit, qobject_cast<QQuickItem *>(first));
    QVERIFY(leaves > 0);
    QVERIFY(fixture.window->grabWindow().save("/tmp/f4-retained-panel-175.png"));
    QCOMPARE(root->property("registeredGalleryPanelHost").value<QObject *>(), first);

    QPointer<QObject> originalHost(first);
    for (int index = 0; index < 9; ++index) {
        QVariantMap replacement = original;
        const QString identity = QString("cache-limit-panel-%1").arg(index);
        replacement.insert("id", identity);
        replacement.insert("path", "C:/" + identity);
        fixture.shell.deliverCompactPresentation({{"side", 0}, {"panel", replacement}});
        QObject *current = nullptr;
        QTRY_VERIFY((current = content->property("item").value<QObject *>()));
        QTRY_COMPARE(current->property("panel").toMap().value("id").toString(), identity);
        int retainedCount = 0;
        for (auto *child : content->findChildren<QObject *>()) {
            if (child->objectName().startsWith("retainedGalleryPanel-"))
                ++retainedCount;
        }
        QVERIFY(retainedCount <= 8);
        QCOMPARE(root->property("registeredGalleryPanelHost").value<QObject *>(), current);
    }
    QTRY_VERIFY(originalHost.isNull());
}

void F4QuickViewSurfaceTests::shellSnapshotDoesNotRestorePreviousPanelDescriptor()
{
    auto scene = shellScene({}, 0);
    QuickViewFixture fixture(scene, true);
    QVERIFY(fixture.window);
    auto *panel = fixture.item("filePanel-0");
    QVERIFY(panel);
    QVariantMap nextPanel = panel->property("panel").toMap();
    nextPanel.insert("id", "next-workspace-left");
    nextPanel.insert("path", "C:/next-workspace");
    fixture.shell.deliverCompactPresentation({{"side", 0}, {"panel", nextPanel}});
    QCoreApplication::processEvents();
    QCOMPARE(panel->property("panel").toMap().value("id").toString(), QString("next-workspace-left"));
    QSignalSpy changes(panel, SIGNAL(panelChanged()));
    QVariantMap shell = scene.value("shell").toMap();
    QVariantList panels = shell.value("panels").toList();
    panels[0] = nextPanel;
    shell.insert("panels", panels);
    scene.insert("shell", shell);
    fixture.shell.setScene(scene);
    QCoreApplication::processEvents();
    QCOMPARE(panel->property("panel").toMap().value("id").toString(), QString("next-workspace-left"));
    QVERIFY2(changes.count() <= 1, "Clearing the compact override restored the old descriptor before the new shell");
}

void F4QuickViewSurfaceTests::appIconMenuUsesSemanticCategoriesAndCommands()
{
    auto scene = shellScene({}, 0);
    const QVariantList commands{
        QVariantMap{{"index", 4}, {"text", "Inspect"}, {"shortcut", "F3"}, {"icon", "images"}},
        QVariantMap{{"index", 5}, {"text", "Unavailable"}, {"disabled", true}}};
    const QVariantList categories{
        QVariantMap{{"index", 2}, {"text", "Files"}, {"items", commands}}};
    scene.insert("menuBar", QVariantMap{{"active", false}, {"items", categories}});
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    auto *hiddenPopup = fixture.window->findChild<QObject *>("applicationMenuPopup");
    QVERIFY(hiddenPopup);
    QCOMPARE(hiddenPopup->property("count").toInt(), 0);
    // A hidden menu must use the latest semantic commands when it opens.
    QVariantList updatedCommands = commands;
    QVariantMap updatedCommand = updatedCommands[0].toMap();
    updatedCommand.insert("index", 6);
    updatedCommands[0] = updatedCommand;
    scene.insert("menuBar", QVariantMap{{"active", false}, {"items", QVariantList{
        QVariantMap{{"index", 2}, {"text", "Files"}, {"items", updatedCommands}}}}});
    fixture.shell.setScene(scene);
    QCoreApplication::processEvents();
    QCOMPARE(hiddenPopup->property("count").toInt(), 0);
    auto *icon = fixture.item("appIconButton");
    QVERIFY(icon);
    // Exercise the non-macOS entrypoint with the shared QML on the macOS CI host.
    icon->setVisible(true);
    QCoreApplication::processEvents();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        icon->mapToScene(QPointF(icon->width()/2, icon->height()/2)).toPoint());
    auto *popup = fixture.window->findChild<QObject *>("applicationMenuPopup");
    QVERIFY(popup);
    QTRY_VERIFY(popup->property("visible").toBool());
    QCOMPARE(popup->property("count").toInt(), 1);
    auto *submenu = fixture.window->findChild<QObject *>("applicationSubmenu-2");
    QVERIFY(submenu);
    QCOMPARE(submenu->property("count").toInt(), 2);
    QVERIFY(QMetaObject::invokeMethod(submenu, "open"));
    QTRY_VERIFY(submenu->property("visible").toBool());
    QTest::qWait(100);
    const qreal dpr = fixture.window->devicePixelRatio();
    for (const auto &name : {"applicationMenuEntry-Files-text", "applicationMenuEntry-Files-marker",
                            "applicationMenuEntry-Inspect-text", "applicationMenuEntry-Inspect-shortcut",
                            "applicationMenuEntry-Inspect-icon",
                            "applicationMenuEntry-Unavailable-text", "appIconImage"}) {
        auto *leaf = fixture.item(name);
        QVERIFY(leaf && leaf->isVisible());
        const auto origin = leaf->mapToScene(QPointF());
        const auto physical = origin * dpr;
        QVERIFY(qAbs(physical.x() - qRound64(physical.x())) < .001);
        QVERIFY(qAbs(physical.y() - qRound64(physical.y())) < .001);
        QCOMPARE(leaf->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    }
    QVERIFY(fixture.window->grabWindow().save("/tmp/f4-app-menu-175.png"));
    auto *entry = fixture.item("applicationMenuEntry-Inspect");
    QVERIFY(entry);
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        entry->mapToScene(QPointF(entry->width()/2, entry->height()/2)).toPoint());
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), QString("menuBar.itemActivate"));
    QCOMPARE(fixture.shell.actions.last().value("menuIndex").toInt(), 2);
    QCOMPARE(fixture.shell.actions.last().value("index").toInt(), 6);
}

void F4QuickViewSurfaceTests::menuBarPopupStartsUnderClickedItem()
{
    const QVariantMap menuBar = QVariantMap{
        {QStringLiteral("id"), QStringLiteral("main-menu")},
        {QStringLiteral("kind"), QStringLiteral("menu")},
        {QStringLiteral("role"), QStringLiteral("menuBar")},
        {QStringLiteral("active"), true},
        {QStringLiteral("selected"), 2},
        {QStringLiteral("items"), QVariantList{
             QVariantMap{
                 {QStringLiteral("index"), 0},
                 {QStringLiteral("text"), QStringLiteral("Left")},
             },
             QVariantMap{
                 {QStringLiteral("index"), 1},
                 {QStringLiteral("text"), QStringLiteral("Files")},
             },
             QVariantMap{
                 {QStringLiteral("index"), 2},
                 {QStringLiteral("text"), QStringLiteral("Options")},
             },
         }},
    };
    const QVariantMap optionsMenu = QVariantMap{
        {QStringLiteral("id"), QStringLiteral("options-menu")},
        {QStringLiteral("kind"), QStringLiteral("menu")},
        {QStringLiteral("role"), QStringLiteral("vmenu")},
        {QStringLiteral("menuBarSubmenu"), true},
        {QStringLiteral("selected"), 0},
        {QStringLiteral("items"), QVariantList{QVariantMap{
             {QStringLiteral("index"), 0},
             {QStringLiteral("text"), QStringLiteral("Panel settings")},
             {QStringLiteral("separator"), false},
             {QStringLiteral("disabled"), false},
         }}},
    };
    QVariantMap scene = shellScene({}, 0);
    scene.insert(QStringLiteral("menus"), QVariantList{optionsMenu});

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    // Simulate the pointer preview selecting Options while the asynchronous
    // menu-bar state is still being installed. The popup is already alive
    // when the model arrives, which is the production race.
    fixture.window->setProperty("menuBarPreviewIndex", 2);
    scene.insert(QStringLiteral("menuBar"), menuBar);
    fixture.shell.setScene(scene);

    QQuickItem *popup = nullptr;
    QQuickItem *menuItem = nullptr;
    QQuickItem *const visualRoot = fixture.window->contentItem();
    QTRY_VERIFY_WITH_TIMEOUT(
        (popup = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuPopup-options-menu"))),
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (menuItem = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuBarItem-2"))),
        3000);

    const qreal popupX = popup->mapToItem(visualRoot, QPointF{}).x();
    const qreal menuItemX = menuItem->mapToItem(visualRoot, QPointF{}).x();
    QVERIFY2(qAbs(popupX - menuItemX) < 0.5,
             qPrintable(QStringLiteral(
                 "popup x=%1, menu item x=%2")
                            .arg(popupX, 0, 'f', 3)
                            .arg(menuItemX, 0, 'f', 3)));

    // The semantic menu stays open until explicit input. Its one-shot hover
    // synchronization may run during construction, but an untouched open
    // menu must not keep Qt Quick's render loop alive.
    QTest::qWait(200);
    QSignalSpy idleMenuFrames(fixture.window, &QQuickWindow::frameSwapped);
    QVERIFY(idleMenuFrames.isValid());
    QTest::qWait(160);
    QCOMPARE(idleMenuFrames.size(), 0);
}

void F4QuickViewSurfaceTests::nestedMenuAnchorsHeadersTagsAndChevronsOnPhysicalPixels()
{
    const QVariantMap parentMenu = {
        {QStringLiteral("id"), QStringLiteral("drive-menu")},
        {QStringLiteral("kind"), QStringLiteral("menu")},
        {QStringLiteral("role"), QStringLiteral("vmenu")},
        {QStringLiteral("x"), 67},
        {QStringLiteral("y"), 5},
        {QStringLiteral("w"), 24},
        {QStringLiteral("h"), 4},
        {QStringLiteral("selected"), 0},
        {QStringLiteral("viewHeight"), 2},
        {QStringLiteral("items"), QVariantList{
             QVariantMap{
                 {QStringLiteral("index"), 0},
                 {QStringLiteral("id"), QStringLiteral("macos-locations")},
                 {QStringLiteral("text"), QStringLiteral("macOS Locations")},
                 {QStringLiteral("icon"), QStringLiteral("folder")},
                 {QStringLiteral("hasSubmenu"), true},
                 {QStringLiteral("separator"), false},
                 {QStringLiteral("disabled"), false},
             },
             QVariantMap{
                 {QStringLiteral("index"), 1},
                 {QStringLiteral("id"), QStringLiteral("local-drive")},
                 {QStringLiteral("text"), QStringLiteral("C: Local")},
                 {QStringLiteral("icon"), QStringLiteral("hard-drive")},
                 {QStringLiteral("separator"), false},
                 {QStringLiteral("disabled"), false},
             },
         }},
    };
    const QVariantMap childMenu = {
        {QStringLiteral("id"), QStringLiteral("locations-menu")},
        {QStringLiteral("kind"), QStringLiteral("menu")},
        {QStringLiteral("role"), QStringLiteral("vmenu")},
        {QStringLiteral("parentId"), QStringLiteral("drive-menu")},
        {QStringLiteral("anchorIndex"), 0},
        {QStringLiteral("x"), 0},
        {QStringLiteral("y"), 0},
        {QStringLiteral("w"), 25},
        {QStringLiteral("h"), 7},
        {QStringLiteral("selected"), 1},
        {QStringLiteral("viewHeight"), 4},
        {QStringLiteral("items"), QVariantList{
             QVariantMap{
                 {QStringLiteral("index"), 0},
                 {QStringLiteral("id"), QStringLiteral("tags-header")},
                 {QStringLiteral("text"), QStringLiteral("Tags")},
                 {QStringLiteral("header"), true},
                 {QStringLiteral("disabled"), true},
                 {QStringLiteral("separator"), false},
             },
             QVariantMap{
                 {QStringLiteral("index"), 1},
                 {QStringLiteral("id"), QStringLiteral("red")},
                 {QStringLiteral("text"), QStringLiteral("Red")},
                 {QStringLiteral("shortcut"), QStringLiteral("Ctrl+R")},
                 {QStringLiteral("icon"), QStringLiteral("tag-dot")},
                 {QStringLiteral("iconColor"), QStringLiteral("#ff453a")},
                 {QStringLiteral("disabled"), false},
                 {QStringLiteral("separator"), false},
             },
             QVariantMap{
                 {QStringLiteral("index"), 2},
                 {QStringLiteral("text"), QStringLiteral("Network")},
                 {QStringLiteral("icon"), QStringLiteral("network")},
                 {QStringLiteral("hasSubmenu"), true},
                 {QStringLiteral("disabled"), false},
                 {QStringLiteral("separator"), false},
             },
         }},
    };
    QVariantMap scene = shellScene({}, 0);
    auto pending = childMenu;
    pending["items"] = QVariantList{QVariantMap{{"index", 0}, {"id", "locations-loading"},
                                               {"icon", "loader-circle"}, {"disabled", true},
                                               {"text", "Loading…"}}};
    scene.insert(QStringLiteral("menus"), QVariantList{parentMenu, pending});

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *const visualRoot = fixture.window->contentItem();
    QTRY_VERIFY(visualItemWithObjectName(visualRoot, "semanticMenuPopup-drive-menu"));
    QTest::qWait(50);
    QVERIFY(!visualItemWithObjectName(visualRoot, "semanticMenuPopup-locations-menu"));
    fixture.shell.setCommandMenus({parentMenu, childMenu});
    QTRY_VERIFY(visualItemWithObjectName(visualRoot, "semanticMenuItemColor-locations-menu-1"));
    QTest::qWait(50);
    QQuickItem *parentPopup = nullptr;
    QQuickItem *childPopup = nullptr;
    QQuickItem *parentRow = nullptr;
    QQuickItem *secondParentRow = nullptr;
    QQuickItem *headerText = nullptr;
    QQuickItem *tagDot = nullptr;
    QQuickItem *parentChevron = nullptr;
    QQuickItem *childChevron = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (parentPopup = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuPopup-drive-menu"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (childPopup = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuPopup-locations-menu"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (parentRow = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuItem-drive-menu-0"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (secondParentRow = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuItem-drive-menu-1"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (headerText = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuItemText-locations-menu-0"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (tagDot = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuItemColor-locations-menu-1"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (parentChevron = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuItemChevron-drive-menu-0"))), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        (childChevron = visualItemWithObjectNamePrefix(
             visualRoot, QStringLiteral("semanticMenuItemChevron-locations-menu-2"))), 3000);

    QVERIFY(childPopup->isVisible());
    QVERIFY(parentChevron->isVisible());
    QVERIFY(childChevron->isVisible());
    QVERIFY(tagDot->isVisible());
    QCOMPARE(tagDot->property("color").value<QColor>(), QColor("#ff453a"));
    QVERIFY(headerText->property("font").value<QFont>().bold());
    // The heading's inset is relative to the popup edge, including its content
    // inset. Its local x is not the final scene-space placement.
    const qreal headingInset = headerText->mapToItem(visualRoot, QPointF()).x()
        - childPopup->mapToItem(visualRoot, QPointF()).x();
    QVERIFY(qAbs(headingInset - 12) <= 1 / fixture.window->devicePixelRatio());
    QVERIFY(headerText->y() > 0);

    const QPointF parentOrigin = parentPopup->mapToItem(visualRoot, QPointF{});
    const QPointF childOrigin = childPopup->mapToItem(visualRoot, QPointF{});
    const QPointF rowOrigin = parentRow->mapToItem(visualRoot, QPointF{});
    QVERIFY2(childOrigin.x() < parentOrigin.x(),
             "child menu should flip to the left at the right screen edge");
    QVERIFY(qAbs(childOrigin.y() - rowOrigin.y()) < 1.0);

    const qreal dpr = fixture.window->devicePixelRatio();
    QList<QQuickItem *> pixelItems = {parentPopup, childPopup, tagDot,
                                     parentChevron, childChevron, headerText};
    for (const QString &name : {
             QStringLiteral("semanticMenuItemText-drive-menu-0"),
             QStringLiteral("semanticMenuItemText-drive-menu-1"),
             QStringLiteral("semanticMenuItemText-locations-menu-1"),
             QStringLiteral("semanticMenuItemText-locations-menu-2"),
             QStringLiteral("semanticMenuItemShortcut-locations-menu-1")}) {
        auto *leaf = visualItemWithObjectNamePrefix(visualRoot, name);
        QVERIFY2(leaf, qPrintable(name));
        pixelItems.append(leaf);
    }
    for (QQuickItem *item : pixelItems) {
        const QPointF origin = item->mapToItem(visualRoot, QPointF{});
        QVERIFY(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < 0.001);
        QVERIFY2(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < 0.001,
                 qPrintable(QString("%1 physical y=%2").arg(item->objectName()).arg(origin.y() * dpr)));
        QVERIFY2(qAbs(item->width() * dpr - qRound(item->width() * dpr)) < 0.001,
                 qPrintable(QString("%1 origin=(%2,%3) physical size=(%4,%5)").arg(item->objectName()).arg(origin.x()*dpr).arg(origin.y()*dpr).arg(item->width()*dpr).arg(item->height()*dpr)));
        QVERIFY(qAbs(item->height() * dpr - qRound(item->height() * dpr)) < 0.001);
        const QPointF ux = item->mapToItem(visualRoot, QPointF(1, 0)) - origin;
        const QPointF uy = item->mapToItem(visualRoot, QPointF(0, 1)) - origin;
        QVERIFY((ux - QPointF(1, 0)).manhattanLength() < 0.001);
        QVERIFY((uy - QPointF(0, 1)).manhattanLength() < 0.001);
    }
    QVERIFY(!fixture.window->property("font").value<QFont>().bold());
    if (qEnvironmentVariableIsSet("F4_MENU_PIXEL_GRID_CAPTURE")) {
        const QImage capture = fixture.window->grabWindow();
        QVERIFY(!capture.isNull());
        QVERIFY(capture.save(qEnvironmentVariable("F4_MENU_PIXEL_GRID_CAPTURE")));
    }

    // A nested popup must not install another full-window backdrop above its
    // parent. The second parent row remains clickable while the child is open.
    fixture.shell.clearActions();
    const QPoint secondParentCenter = secondParentRow->mapToScene(
        QPointF(secondParentRow->width() / 2,
                secondParentRow->height() / 2)).toPoint();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      secondParentCenter);
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 1500);
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("target")).toString(),
             QStringLiteral("drive-menu"));
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("menu.activate"));
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("index")).toInt(), 1);

    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      QPoint(2, fixture.window->height() / 2));
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 1500);
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("target")).toString(),
             QStringLiteral("drive-menu"));
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("menu.closeChain"));
}

void F4QuickViewSurfaceTests::nestedMenuHoverUsesDelayedSubmenuAction() {
  QVariantMap scene = shellScene({}, 0);
  scene.insert(
      QStringLiteral("menus"),
      QVariantList{QVariantMap{
          {QStringLiteral("id"), QStringLiteral("drive-menu")},
          {QStringLiteral("kind"), QStringLiteral("menu")},
          {QStringLiteral("role"), QStringLiteral("vmenu")},
          {QStringLiteral("x"), 8},
          {QStringLiteral("y"), 5},
          {QStringLiteral("w"), 28},
          {QStringLiteral("h"), 4},
          {QStringLiteral("selected"), 0},
          {QStringLiteral("viewHeight"), 1},
          {QStringLiteral("items"),
           QVariantList{QVariantMap{
               {QStringLiteral("index"), 0},
               {QStringLiteral("id"), QStringLiteral("macos-locations")},
               {QStringLiteral("text"), QStringLiteral("macOS Locations")},
               {QStringLiteral("hasSubmenu"), true},
               {QStringLiteral("separator"), false},
               {QStringLiteral("disabled"), false},
           }}},
      }});

  QuickViewFixture fixture(scene);
  QVERIFY(fixture.window);
  QQuickItem *row = nullptr;
  QTRY_VERIFY_WITH_TIMEOUT(
      (row = visualItemWithObjectNamePrefix(
           fixture.window->contentItem(),
           QStringLiteral("semanticMenuItem-drive-menu-0"))),
      3000);
  fixture.shell.clearActions();
  moveNativePointer(fixture.window, QPoint(2, 2));
  moveNativePointer(
      fixture.window,
      row->mapToScene(QPointF(row->width() / 2, row->height() / 2)).toPoint());
  QTest::qWait(90);
  QCOMPARE(fixture.shell.actions.size(), 1);
  QCOMPARE(fixture.shell.actions.constFirst().value("action").toString(), QString("menu.select"));
  QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 2, 1000);
  const QVariantMap action = fixture.shell.actions.last();
  QCOMPARE(action.value(QStringLiteral("target")).toString(),
           QStringLiteral("drive-menu"));
  QCOMPARE(action.value(QStringLiteral("action")).toString(),
           QStringLiteral("menu.openSubmenu"));
  QCOMPARE(action.value(QStringLiteral("index")).toInt(), 0);
}

void F4QuickViewSurfaceTests::compactMenuStructureTransfersFocusWithoutSceneRebind()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);

    auto *const grid = fixture.item<TestGrid>(QStringLiteral("vtuiGrid"));
    auto *const leftLoader = fixture.item(
        QStringLiteral("galleryPanelContent-0"));
    QVERIFY(grid);
    QVERIFY(leftLoader);
    QTRY_VERIFY_WITH_TIMEOUT(leftLoader->property("item").value<QObject *>(),
                             3000);
    QObject *const leftHost = leftLoader->property("item").value<QObject *>();
    QTRY_VERIFY_WITH_TIMEOUT(leftHost->property("activeFocus").toBool(), 3000);

    const QVariantMap menu = {
        {QStringLiteral("id"), QStringLiteral("drive-menu")},
        {QStringLiteral("kind"), QStringLiteral("menu")},
        {QStringLiteral("role"), QStringLiteral("vmenu")},
        {QStringLiteral("x"), 5},
        {QStringLiteral("y"), 4},
        {QStringLiteral("w"), 30},
        {QStringLiteral("h"), 6},
        {QStringLiteral("selected"), 0},
        {QStringLiteral("viewHeight"), 3},
        {QStringLiteral("items"), QVariantList{QVariantMap{
             {QStringLiteral("index"), 0},
             {QStringLiteral("text"), QStringLiteral("C: Local")},
             {QStringLiteral("icon"), QStringLiteral("hard-drive")},
             {QStringLiteral("separator"), false},
             {QStringLiteral("disabled"), false},
         }, QVariantMap{{"index", 1}, {"text", "Other drive"}}}},
    };
    QSignalSpy sceneChanged(&fixture.shell, &TestShell::sceneChanged);

    // This mirrors a validated compact scene_patch that changes only menus.
    // Keyboard ownership must move before the signal delivery returns, so the
    // first Down cannot reach the still-loaded Gallery underneath the popup.
    fixture.shell.setCommandMenus(QVariantList{menu});
    QVERIFY(grid->hasActiveFocus());
    QVERIFY(!leftHost->property("activeFocus").toBool());
    QCOMPARE(sceneChanged.size(), 0);

    QQuickItem *popup = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (popup = visualItemWithObjectNamePrefix(
             fixture.window->contentItem(),
             QStringLiteral("semanticMenuPopup-drive-menu"))), 3000);
    QCOMPARE(sceneChanged.size(), 0);

    // Up/Down uses the state-only signal and must neither rebind the scene nor
    // churn focus after the popup has taken keyboard ownership.
    auto *overlay = fixture.item(QStringLiteral("semanticOverlayHost"));
    QVERIFY(overlay);
    QSignalSpy framesChanged(overlay, SIGNAL(framesChanged()));
    for (int i = 0; i < 40; ++i) {
        QVariantMap moved = menu;
        moved.insert(QStringLiteral("selected"), (i + 1) % 2);
        fixture.shell.overlayState()->applyMenuState(
            {{"menus", QVariantList{moved}}},
            fixture.shell.overlayState()->menuRevision() + 1, true);
    }
    QCOMPARE(framesChanged.size(), 0);
    QVERIFY(grid->hasActiveFocus());
    QCOMPARE(sceneChanged.size(), 0);

    fixture.shell.setCommandMenus({});
    QVERIFY(leftHost->property("activeFocus").toBool());
    QVERIFY(!grid->hasActiveFocus());
    QCOMPARE(sceneChanged.size(), 0);
}

void F4QuickViewSurfaceTests::menuKeyboardSelectionSurvivesStationaryPointerPatch()
{
    QVariantMap scene = shellScene({}, 0);
    const auto menuWithSelection = [](int selected) {
        QVariantList items;
        for (int index = 0; index < 30; ++index) {
            items.push_back(QVariantMap{
                {QStringLiteral("index"), index},
                {QStringLiteral("text"),
                 QStringLiteral("Drive row %1").arg(index)},
                {QStringLiteral("separator"), false},
                {QStringLiteral("disabled"), false},
            });
        }
        return QVariantMap{
            {QStringLiteral("id"), QStringLiteral("drive-menu")},
            {QStringLiteral("kind"), QStringLiteral("menu")},
            {QStringLiteral("role"), QStringLiteral("vmenu")},
            {QStringLiteral("x"), 5},
            {QStringLiteral("y"), 4},
            {QStringLiteral("w"), 30},
            {QStringLiteral("h"), 6},
            {QStringLiteral("selected"), selected},
            {QStringLiteral("viewHeight"), 3},
            {QStringLiteral("items"), items},
        };
    };
    scene.insert(QStringLiteral("menus"),
                 QVariantList{menuWithSelection(0)});

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    QQuickItem *rowZero = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (rowZero = visualItemWithObjectNamePrefix(
             fixture.window->contentItem(),
             QStringLiteral("semanticMenuItem-drive-menu-0"))), 3000);

    const QPoint pointer = rowZero->mapToScene(
        QPointF(rowZero->width() / 2, rowZero->height() / 2)).toPoint();
    // The first local event establishes a stable window-coordinate baseline.
    // A real second move owns the menu selection.
    moveNativePointer(fixture.window, pointer - QPoint(2, 0));
    moveNativePointer(fixture.window, pointer);
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 1500);
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("menu.select"));
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("index")).toInt(), 0);

    fixture.shell.clearActions();
    fixture.shell.deliverCommandMenuStates(QVariantList{QVariantMap{
        {QStringLiteral("id"), QStringLiteral("drive-menu")},
        {QStringLiteral("selected"), 20},
        {QStringLiteral("top"), 17},
    }});

    QQuickItem *rowTwenty = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (rowTwenty = visualItemWithObjectNamePrefix(
             fixture.window->contentItem(),
             QStringLiteral("semanticMenuItem-drive-menu-20"))), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(
        rowTwenty->property("color").value<QColor>(),
        fixture.window->property("selectedBg").value<QColor>(), 3000);
    QCOMPARE(visualItemWithObjectNamePrefix(
                 fixture.window->contentItem(),
                 QStringLiteral("semanticMenuItem-drive-menu-0")),
             rowZero);
    QTest::qWait(100);
    QCOMPARE(fixture.shell.actions.size(), 0);
}

void F4QuickViewSurfaceTests::fullBreadcrumbWidthsStayFixedOnHover_data()
{
    QTest::addColumn<bool>("compact");
    QTest::newRow("compact") << true;
    QTest::newRow("full") << false;
}

void F4QuickViewSurfaceTests::fullBreadcrumbWidthsStayFixedOnHover()
{
    QFETCH(bool, compact);
    auto scene = shellScene({}, 0);
    auto shell = scene["shell"].toMap();
    auto panels = shell["panels"].toList();
    auto left = panels[0].toMap();
    left["path"] = "C:/workspace/CozyPets-iOS/media/videos";
    left["title"] = left["path"];
    panels[0] = left;
    shell["panels"] = panels;
    scene["shell"] = shell;
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    fixture.window->resize(2400, 640);
    fixture.window->setProperty("compactBreadcrumbs", compact);
    auto *control = fixture.item("panelPathTitle-0");
    QVERIFY(control);
    QTest::mouseMove(fixture.window, QPoint(40, 400));
    QTest::qWait(300);
    QCOMPARE(control->property("pathHoveredColor").value<QColor>(),
             control->property("pathItemHoveredColor").value<QColor>());
    QList<QQuickItem *> crumbs;
    QList<qreal> widths;
    QList<QQuickItem *> leaves;
    QList<QPointF> origins;
    const qreal dpr = fixture.window->devicePixelRatio();
    for (int index = -1; index < 4; ++index) {
        const QString name = index < 0 ? QString("pathBreadcrumbRoot") : QString("pathBreadcrumb-%1").arg(index);
        auto *crumb = visualItemWithObjectName(control, name);
        QVERIFY(crumb);
        QVERIFY(crumb->width() >= crumb->property("naturalWidth").toReal());
        crumbs.append(crumb);
        widths.append(crumb->width());
        for (const auto &suffix : {"-text", "-separator", "-slash"}) {
            auto *leaf = visualItemWithObjectName(control, name + suffix);
            if (leaf && leaf->isVisible()) {
                leaves.append(leaf);
                origins.append(leaf->mapToScene(QPointF()));
            }
        }
    }
    QTemporaryDir captures;
    QVERIFY(captures.isValid());
    QVERIFY(fixture.window->grabWindow().save(pixelCapturePath(&captures, "breadcrumbs-full-before-" + QString::number(compact) + ".png")));
    for (auto *hovered : crumbs) {
        QTest::mouseMove(fixture.window, hovered->mapToScene(QPointF(hovered->width()/2, hovered->height()/2)).toPoint());
        QTest::qWait(300);
        for (int index = 0; index < crumbs.size(); ++index) {
            QVERIFY2(qAbs(crumbs[index]->width() - widths[index]) < .001,
                qPrintable(QString("%1 physical width before=%2 after=%3")
                    .arg(crumbs[index]->objectName()).arg(widths[index]*dpr).arg(crumbs[index]->width()*dpr)));
        }
        for (int index = 0; index < leaves.size(); ++index) {
            auto *leaf = leaves[index];
            const auto origin = leaf->mapToScene(QPointF());
            QCOMPARE(origin, origins[index]);
            QVERIFY2(qAbs(origin.x()*dpr - qRound64(origin.x()*dpr)) < .001
                     && qAbs(origin.y()*dpr - qRound64(origin.y()*dpr)) < .001, qPrintable(leaf->objectName()));
            QCOMPARE(leaf->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
            QCOMPARE(leaf->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
        }
    }
    QVERIFY(fixture.window->grabWindow().save(pixelCapturePath(&captures, "breadcrumbs-full-hover-" + QString::number(compact) + ".png")));
}

void F4QuickViewSurfaceTests::panelHeaderDropTargets()
{
    auto scene = shellScene({}, 0);
    auto shell = scene["shell"].toMap();
    auto panels = shell["panels"].toList();
    auto right = panels[1].toMap();
    right["path"] = "/Users/alex/test/deep";
    right["title"] = "~/test/deep";
    right["canGoUp"] = true;
    panels[1] = right;
    shell["panels"] = panels;
    scene["shell"] = shell;
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    fixture.window->resize(1400, 640);
    QTest::qWait(150);
    auto *header = fixture.item("panelHeader-1");
    auto *control = fixture.item("panelPathTitle-1");
    auto *up = fixture.item("panel.goUp-1");
    QVERIFY(header && control && up);
    const auto check = [&](QQuickItem *item, int levels) {
        QVERIFY(item);
        QVariant hit;
        const auto point = item->mapToItem(header, item->boundingRect().center());
        QVERIFY(QMetaObject::invokeMethod(header, "headerDropHit", Q_RETURN_ARG(QVariant, hit),
                                          Q_ARG(QVariant, QVariant::fromValue(point))));
        const auto result = hit.toMap();
        QCOMPARE(result.value("valid").toBool(), levels >= 0);
        if (levels < 0) return;
        QCOMPARE(result.value("path"), right["path"]);
        QCOMPARE(result.value("dropLevels").toInt(), levels);
        QVariant target;
        QVERIFY(QMetaObject::invokeMethod(header, "headerDropTarget", Q_RETURN_ARG(QVariant, target),
                                          Q_ARG(QVariant, item == up ? -2 : levels)));
        QCOMPARE(target.value<QQuickItem *>(), item == up ? item : item->parentItem());
        QCOMPARE(result.value("onUp").toBool(), item == up);
    };
    auto *root = visualItemWithObjectNamePrefix(control, "pathBreadcrumbRoot-visual");
    check(root, 2);
    check(visualItemWithObjectNamePrefix(control, "pathBreadcrumb-0-visual"), 1);
    check(visualItemWithObjectNamePrefix(control, "pathBreadcrumb-1-visual"), 0);
    check(up, 1);
    check(fixture.item("panelDriveButton-1"), -1);
    up->setEnabled(false);
    check(up, -1);
    QVERIFY(control->setProperty("editMode", true));
    check(root, -1);
}

void F4QuickViewSurfaceTests::panelNavigationButtons()
{
    auto scene = shellScene({}, 0);
    auto shell = scene["shell"].toMap();
    auto panels = shell["panels"].toList();
    for (int side : {0, 1}) {
        auto model = panels[side].toMap();
        model["canGoBack"] = side == 0;
        model["canGoForward"] = side == 1;
        model["canGoUp"] = side == 1;
        panels[side] = model;
    }
    shell["panels"] = panels;
    scene["shell"] = shell;
    F4IconSet icons(QStringLiteral("navigation-icons"));
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    fixture.engine.addImageProvider(icons.providerId(), new F4IconProvider());
    QVERIFY(fixture.window->setProperty("iconProvider", QVariant::fromValue(&icons)));
    fixture.window->resize(1400, 640);
    QTest::qWait(150);
    const auto dpr = fixture.window->devicePixelRatio();
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    // Compare painted edges, including the transparent borders inside the SVGs.
    const auto inkEdge = [&](QQuickItem *icon, bool left) {
        const auto origin = (icon->mapToScene(QPointF()) * dpr).toPoint();
        const auto size = (icon->size() * dpr).toSize();
        const auto background = capture.pixelColor(origin);
        for (int i = 0; i < size.width(); ++i) {
            const int x = origin.x() + (left ? i : size.width() - 1 - i);
            for (int y = origin.y(); y < origin.y() + size.height(); ++y) {
                if (qAbs(qGray(capture.pixel(x, y)) - qGray(background.rgb())) > 4)
                    return x;
            }
        }
        return -1;
    };
    auto *back = fixture.item("panel.historyBack-1Icon");
    auto *split = fixture.item("panelSplitterLine");
    QVERIFY(back && split);
    const int start = qRound(split->mapToScene(QPointF(split->width(), 0)).x() * dpr);
    const int reference = inkEdge(back, true) - start;
    QVERIFY(reference > 0);
    for (int side : {0, 1}) {
        const auto suffix = "-" + QString::number(side);
        auto *drive = fixture.item("panelDriveButton" + suffix);
        auto *driveIcon = fixture.item("panelDriveButtonIcon" + suffix);
        auto *separator = fixture.item("panelNavigationSeparator" + suffix);
        auto *sortSeparator = fixture.item("panelSortSeparator" + suffix);
        auto *sort = fixture.item("panelSortButton" + suffix);
        QVERIFY(sort && sortSeparator && sortSeparator->isVisible());
        QVERIFY(drive && driveIcon && separator && separator->isVisible());
        QCOMPARE(separator->height(), driveIcon->height());
        QCOMPARE(sortSeparator->size(), separator->size());
        QCOMPARE(sortSeparator->mapToScene(QPointF()).y(), separator->mapToScene(QPointF()).y());
        QVERIFY(sortSeparator->x() + sortSeparator->width() < sort->x());
        const auto sortCenter = sortSeparator->mapToScene(sortSeparator->boundingRect().center()) * dpr;
        const QPoint sortLine(qFloor(sortCenter.x()), qFloor(sortCenter.y()));
        QVERIFY(capture.pixel(sortLine) != capture.pixel(sortLine - QPoint(2, 0)));
        auto *up = fixture.item("panel.goUp" + suffix + "Icon");
        QVERIFY(up);
        const int divider = qRound(separator->mapToScene(QPointF()).x() * dpr);
        const int before = divider - inkEdge(up, false) - 1;
        const int after = inkEdge(driveIcon, true) - divider - qRound(separator->width() * dpr);
        qInfo() << "Navigation gaps (px)" << reference << before << after;
        const int tolerance = qFuzzyCompare(dpr, 2.0) ? 0 : 1;
        QVERIFY2(qAbs(before - reference) <= tolerance && qAbs(after - reference) <= tolerance,
                 qPrintable(QString("DPR %1, visual gaps %2 / %3 / %4 px")
                            .arg(dpr).arg(reference).arg(before).arg(after)));
        const auto center = (separator->mapToScene(separator->boundingRect().center()) * dpr);
        const QPoint line(qFloor(center.x()), qFloor(center.y()));
        QVERIFY(capture.pixel(line) != capture.pixel(line - QPoint(2, 0)));
        for (const QString &action : {QString("panel.historyBack"), QString("panel.historyForward"),
                                      QString("panel.goUp")}) {
            const QString name = action + "-" + QString::number(side);
            auto *button = fixture.item(name);
            auto *icon = fixture.item(name + "Icon");
            QVERIFY(button && icon && icon->isVisible());
            const bool available = action == "panel.historyBack" ? side == 0 : side == 1;
            QCOMPARE(button->isEnabled(), available);
            QCOMPARE(button->property("hoverEnabled").toBool(), available);
            if (!available) {
                QCOMPARE(button->opacity(), 0.25);
                moveNativePointer(fixture.window, button->mapToScene(button->boundingRect().center()).toPoint());
                QVERIFY(!button->property("hovered").toBool());
                auto *background = button->property("background").value<QQuickItem *>();
                QVERIFY(background);
                QCOMPARE(background->property("color").value<QColor>().alpha(), 0);
            } else {
                QCOMPARE(button->opacity(), 1.0);
            }
            QCOMPARE(button->size(), QSizeF(drive->height(), drive->height()));
            QCOMPARE(icon->size(), driveIcon->size());
            QVERIFY(button->x() + button->width() < separator->x());
            QVERIFY(button->property("glyph").toString().startsWith("arrow-"));
            for (auto *item : {button, icon, separator, sortSeparator}) {
                const auto origin = item->mapToScene(QPointF());
                for (qreal value : {origin.x(), origin.y(), item->width(), item->height()})
                    QVERIFY2(qAbs(value*dpr - qRound64(value*dpr)) < .001, qPrintable(name));
                QCOMPARE(item->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
                QCOMPARE(item->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
            }
            const auto pixels = capture.copy(QRect((icon->mapToScene(QPointF()) * dpr).toPoint(),
                                                  (icon->size() * dpr).toSize()));
            int ink = 0;
            for (int y = 0; y < pixels.height(); ++y)
                for (int x = 0; x < pixels.width(); ++x)
                    ink += pixels.pixel(x, y) != pixels.pixel(0, 0);
            QVERIFY2(ink > 5, qPrintable(name));
            fixture.shell.clearActions();
            QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                              button->mapToScene(button->boundingRect().center()).toPoint());
            QCOMPARE(fixture.shell.actions.size(), available ? 1 : 0);
            if (available) {
                QCOMPARE(fixture.shell.actions.first().value("action").toString(), action);
                QCOMPARE(fixture.shell.actions.first().value("side").toInt(), side);
            }
            fixture.shell.clearActions();
            QTest::mouseClick(fixture.window, Qt::RightButton, Qt::NoModifier,
                              button->mapToScene(button->boundingRect().center()).toPoint());
            QCOMPARE(fixture.shell.actions.size(), available ? 1 : 0);
            if (available) {
                const auto request = fixture.shell.actions.first();
                QCOMPARE(request.value("action").toString(), QString("panel.navigationMenu"));
                QCOMPARE(request.value("command").toString(), action);
                QCOMPARE(request.value("side").toInt(), side);
                QVERIFY(request.value("y").toInt() > 0);
            }
        }
    }
}

void F4QuickViewSurfaceTests::pathLeadingSpacingEntersEditMode()
{
    auto scene = shellScene({}, 0);
    auto shell = scene["shell"].toMap();
    auto panels = shell["panels"].toList();
    auto left = panels[0].toMap();
    left["path"] = "C:/workspace/very-long-directory-name/another-long-directory/media/videos";
    left["title"] = left["path"];
    panels[0] = left;
    shell["panels"] = panels;
    scene["shell"] = shell;
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    fixture.window->resize(1400, 640);
    auto *control = fixture.item("panelPathTitle-0");
    auto *drive = fixture.item("panelDriveButton-0");
    QVERIFY(control);
    QVERIFY(drive);
    QTest::qWait(150);
    const auto driveRight = drive->mapToScene(QPointF(drive->width(), 0));
    const auto controlLeft = control->mapToScene(QPointF());
    QCOMPARE(controlLeft.x(), driveRight.x());
    const qreal dpr = fixture.window->devicePixelRatio();
    const auto verifyLeaf = [dpr](QQuickItem *leaf) {
        QVERIFY(leaf);
        const auto origin = leaf->mapToScene(QPointF());
        QVERIFY2(qAbs(origin.x()*dpr - qRound64(origin.x()*dpr)) < .001
                 && qAbs(origin.y()*dpr - qRound64(origin.y()*dpr)) < .001,
                 qPrintable(leaf->objectName()));
        QCOMPARE(leaf->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    };
    verifyLeaf(fixture.item("panelDriveButtonIcon-0"));
    for (int index = -1; index < 5; ++index) {
        const auto name = index < 0 ? QString("pathBreadcrumbRoot") : QString("pathBreadcrumb-%1").arg(index);
        for (const auto &suffix : {"-text", "-separator", "-slash"}) {
            auto *leaf = visualItemWithObjectName(control, name + suffix);
            if (leaf && leaf->isVisible())
                verifyLeaf(leaf);
        }
    }
    const auto gapPoint = control->mapToScene(QPointF(2, control->height()/2)).toPoint();
    QTest::mouseMove(fixture.window, gapPoint);
    auto *background = visualItemWithObjectName(control, "pathBackground");
    QVERIFY(background);
    QTRY_COMPARE(background->property("color").value<QColor>(),
                 control->property("pathHoveredColor").value<QColor>());
    QVERIFY(fixture.window->grabWindow().save("/tmp/f4-path-leading-spacing-175.png"));
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, gapPoint);
    QTRY_VERIFY(control->property("editMode").toBool());
    QCOMPARE(fixture.shell.actions.size(), 0);
    // The newly visible field receives its pixel correction during polish.
    QVERIFY(fixture.window->grabWindow().save("/tmp/f4-path-leading-spacing-edit-175.png"));
    verifyLeaf(visualItemWithObjectName(control, "pathField"));
    QTest::keyClick(fixture.window, Qt::Key_Escape);
    QTRY_VERIFY(!control->property("editMode").toBool());
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        drive->mapToScene(QPointF(drive->width()/2, drive->height()/2)).toPoint());
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions[0].value("action").toString(), QString("panel.driveMenu"));
}

void F4QuickViewSurfaceTests::pathEditorFollowsWorkspacePanel_data()
{
    QTest::addColumn<int>("side");
    QTest::newRow("left") << 0;
    QTest::newRow("right") << 1;
}

void F4QuickViewSurfaceTests::pathEditorFollowsWorkspacePanel()
{
    QFETCH(int, side);
    auto scene = shellScene({}, side);
    const auto tabs = [](int active) {
        QVariantList items;
        for (int i = 0; i < 2; ++i)
            items.append(QVariantMap{{"id", QString("address-tab-%1").arg(i)},
                {"index", i}, {"text", QString("Workspace %1").arg(i + 1)},
                {"action", "workspace.activate"}, {"active", active == i}, {"surfaceKind", "panels"}});
        return QVariantMap{{"visible", true}, {"activeIndex", active}, {"tabs", items}};
    };
    scene["workspaceTabs"] = tabs(0);
    QuickViewFixture fixture(scene, true, true);
    auto *window = fixture.window;
    QVERIFY(window);
    window->resize(1400, 640);
    auto *control = fixture.item(QString("panelPathTitle-%1").arg(side));
    QVERIFY(control);
    auto *field = visualItemWithObjectName(control, "pathField");
    QVERIFY(field);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
        control->mapToScene(QPointF(2, control->height() / 2)).toPoint());
    QTRY_VERIFY(field->hasActiveFocus());
    QCOMPARE(field->property("text").toString(), QString("/tmp/side-%1").arg(side));
    QTest::keyClick(window, Qt::Key_X);
    QCOMPARE(field->property("text").toString(), "x");

    auto *tab = visualItemWithObjectName(window->contentItem(), "address-tab-1");
    QVERIFY(tab && tab->isVisible());
    fixture.shell.clearActions();
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                      tab->mapToScene(tab->boundingRect().center()).toPoint());
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("action").toString(), "workspace.activate");
    fixture.shell.clearActions();

    // The host reuses the same controls when another workspace occupies a side.
    // Two different canonical addresses may have identical display titles.
    auto shell = scene["shell"].toMap();
    auto panels = shell["panels"].toList();
    auto next = panels.at(side).toMap();
    next["id"] = "other-workspace-panel";
    next["path"] = "android://second/Photos";
    panels[side] = next;
    shell["panels"] = panels;
    scene["shell"] = shell;
    scene["workspaceTabs"] = tabs(1);
    fixture.shell.setScene(scene);
    QTRY_COMPARE(control->property("navigationPath").toString(), next["path"].toString());
    QCOMPARE(field->property("text").toString(), next["path"].toString());
    QVERIFY(field->hasActiveFocus());
    QCOMPARE(field->property("selectedText").toString(), next["path"].toString());

    const auto refresh = [&] {
        fixture.shell.deliverCompactPresentation({{"type", "scene_patch"}, {"side", side}, {"panel", next}});
    };
    next.remove("entries");
    QTest::keyClick(window, Qt::Key_Y);
    next["title"] = "android://Friendly device/Photos";
    next["loading"] = true;
    refresh();
    QCOMPARE(field->property("text").toString(), "y");
    QCOMPARE(field->property("cursorPosition").toInt(), 1);
    // A different panel at the very same location must not inherit the draft.
    next["id"] = "another-panel";
    refresh();
    QCOMPARE(field->property("text").toString(), next["path"].toString());
    next["path"] = "android://third/Photos";
    refresh();
    QCOMPARE(field->property("text").toString(), next["path"].toString());
    next["path"] = "D:\\Media\\Current";
    next["title"] = "Current";
    refresh();
    QCOMPARE(field->property("text").toString(), next["path"].toString());
    QVERIFY(fixture.shell.actions.isEmpty());
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    const auto action = fixture.shell.actions.first();
    QCOMPARE(action.value("action").toString(), "panel.navigatePath");
    QCOMPARE(action.value("side").toInt(), side);
    QCOMPARE(action.value("path").toString(), next["path"].toString());
    QVERIFY(action.value("typed").toBool());
    QVERIFY(!control->property("editMode").toBool());
}

void F4QuickViewSurfaceTests::pathEditingKeepsHoverBackground()
{
    QuickViewFixture fixture(shellScene({}, 0), true, true);
    QVERIFY(fixture.window);
    fixture.window->resize(1400, 640);
    auto *control = fixture.item("panelPathTitle-0");
    QVERIFY(control);
    auto *background = visualItemWithObjectName(control, "pathBackground");
    auto *field = visualItemWithObjectName(control, "pathField");
    QVERIFY(background);
    QVERIFY(field);
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        control->mapToScene(QPointF(control->width() - 10, control->height()/2)).toPoint());
    QTRY_VERIFY(control->property("editMode").toBool());
    QTest::mouseMove(fixture.window, QPoint(40, 400));
    QTest::qWait(300);
    QCOMPARE(background->property("color").value<QColor>(),
             control->property("pathItemHoveredColor").value<QColor>());
    const qreal dpr = fixture.window->devicePixelRatio();
    const QPointF origin = field->mapToScene(QPointF());
    QVERIFY(qAbs(origin.x()*dpr - qRound64(origin.x()*dpr)) < .001);
    QVERIFY(qAbs(origin.y()*dpr - qRound64(origin.y()*dpr)) < .001);
    QCOMPARE(field->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
    QCOMPARE(field->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    QTemporaryDir captures;
    QVERIFY(captures.isValid());
    QVERIFY(fixture.window->grabWindow().save(pixelCapturePath(&captures, "path-edit-highlight.png")));
    QTest::keyClick(fixture.window, Qt::Key_Escape);
    QTRY_VERIFY(!control->property("editMode").toBool());
    QTRY_COMPARE(background->property("color").value<QColor>().alpha(), 0);
}

void F4QuickViewSurfaceTests::pathBreadcrumbsCompressAndExpandOnHover()
{
    auto scene = shellScene({}, 0);
    auto shell = scene.value("shell").toMap();
    auto panels = shell.value("panels").toList();
    auto panel = panels[0].toMap();
    const QString path = "/Users/zoin/.codex/worktrees/qt-run-current/f4/qt/host/build-qt-run2/bin/RelWithDebInfo/f4-qt-host.app";
    panel.insert("path", path);
    panel.insert("title", path);
    panels[0] = panel;
    shell.insert("panels", panels);
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    fixture.window->resize(1400, 640);
    auto *control = fixture.item("panelPathTitle-0");
    QVERIFY(control);
    QQuickItem *first = nullptr;
    QQuickItem *last = nullptr;
    QTRY_VERIFY((first = visualItemWithObjectNamePrefix(control, "pathBreadcrumb-0-text")));
    QTRY_VERIFY((last = visualItemWithObjectNamePrefix(control, "pathBreadcrumb-11-visual")));
    QTest::qWait(200);
    auto *rootSeparator = visualItemWithObjectNamePrefix(control, "pathBreadcrumbRoot-separator");
    auto *childSeparator = visualItemWithObjectNamePrefix(control, "pathBreadcrumb-0-separator");
    QVERIFY(rootSeparator);
    QVERIFY(childSeparator);
    auto *rootSlash = visualItemWithObjectNamePrefix(control, "pathBreadcrumbRoot-slash");
    QVERIFY(rootSlash);
    QVERIFY(rootSlash->isVisible());
    QVERIFY(!rootSeparator->isVisible());
    QCOMPARE(rootSlash->property("text").toString(), QStringLiteral("/"));
    auto *rootVisual = visualItemWithObjectNamePrefix(control, "pathBreadcrumbRoot-visual");
    QVERIFY(rootVisual);
    const qreal slashLeft = rootSlash->mapToItem(rootVisual, QPointF{}).x();
    QVERIFY(qAbs(slashLeft - (rootVisual->width() - slashLeft - rootSlash->width())) < 0.01);
    QCOMPARE(childSeparator->property("source").toUrl(), control->property("breadcrumbSeparatorIconSource").toUrl());
    QCOMPARE(rootSeparator->size(), childSeparator->size());
    QVERIFY(last->mapToItem(control, QPointF{}).x() + last->width() <= control->width() + 1);
    auto *scroll = visualItemWithObjectNamePrefix(control, "pathDynamicPart");
    auto *lastFade = visualItemWithObjectNamePrefix(control, "pathBreadcrumb-11-fade");
    QVERIFY(scroll);
    QVERIFY(lastFade);
    QVERIFY(!lastFade->isVisible());
    auto *trailingFade = visualItemWithObjectNamePrefix(control, "pathTrailingFade");
    QVERIFY(trailingFade);
    QVERIFY(!trailingFade->isVisible());
    QCOMPARE(last->width(), last->parentItem()->property("naturalWidth").toReal());
    scroll->setProperty("contentX", 0);
    // Let the pixel grid settle after the programmatic scroll before
    // measuring how far the breadcrumb moves during hover.
    QTest::qWait(50);
    auto *visual = visualItemWithObjectNamePrefix(control, "pathBreadcrumb-4-visual");
    auto *fade = visualItemWithObjectNamePrefix(control, "pathBreadcrumb-4-fade");
    QVERIFY(visual);
    QVERIFY(fade);
    QVERIFY(fade->isVisible());
    const qreal collapsed = visual->width();
    auto *next = visualItemWithObjectNamePrefix(control, "pathBreadcrumb-5-visual");
    QVERIFY(next);
    const qreal nextBefore = next->mapToItem(control, QPointF{}).x();
    const qreal hoveredBefore = visual->mapToItem(control, QPointF{}).x();
    QVERIFY(fade->property("fadeColor").value<QColor>().alphaF() > 0.99);
    QTest::mouseMove(fixture.window, visual->mapToScene(QPointF(collapsed / 2, visual->height() / 2)).toPoint());
    QTest::qWait(80);
    QVERIFY(visual->width() > collapsed);
    QVERIFY(visual->width() < visual->parentItem()->property("naturalWidth").toReal() - 1);
    QTRY_VERIFY(visual->width() > collapsed + 10);
    QTRY_VERIFY(!fade->isVisible());
    QTRY_VERIFY(qAbs(next->mapToItem(control, QPointF{}).x() - nextBefore
                     - (visual->width() - collapsed)) < 1);
    QCOMPARE(visual->mapToItem(control, QPointF{}).x(), hoveredBefore);
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        visual->mapToScene(QPointF(visual->width() / 2, visual->height() / 2)).toPoint());
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions[0].value("path").toString(),
             QString("/Users/zoin/.codex/worktrees/qt-run-current"));
    const qreal expandedWidth = visual->width();
    QTest::mouseMove(fixture.window, QPoint(700, 500));
    QTest::qWait(80);
    QVERIFY(visual->width() > collapsed + 1);
    QVERIFY(visual->width() < expandedWidth);
    QTRY_VERIFY(qAbs(visual->width() - collapsed) < 1);
    QTRY_VERIFY(qAbs(next->mapToItem(control, QPointF{}).x() - nextBefore) < 1);
    QVERIFY(fade->isVisible());
    fixture.window->resize(1100, 640);
    QTest::qWait(250);
    QVERIFY(last->mapToItem(control, QPointF{}).x() + last->width() <= control->width() + 1);
    auto *leadingFade = visualItemWithObjectNamePrefix(control, "pathLeadingFade");
    QVERIFY(leadingFade);
    QVERIFY(leadingFade->isVisible());
    const qreal endOffset = scroll->property("contentX").toReal();
    QVERIFY(endOffset > 0);
    const QPoint wheelPoint = scroll->mapToScene(QPointF(scroll->width() / 2, scroll->height() / 2)).toPoint();
    QWheelEvent horizontal(wheelPoint, fixture.window->mapToGlobal(wheelPoint),
                           QPoint(80, 0), {}, Qt::NoButton, Qt::NoModifier,
                           Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(fixture.window, &horizontal);
    QTRY_VERIFY(scroll->property("contentX").toReal() < endOffset);
    const qreal horizontalOffset = scroll->property("contentX").toReal();
    sendAngleWheel(fixture.window, wheelPoint, 120);
    QTRY_VERIFY(scroll->property("contentX").toReal() < horizontalOffset);
    sendPixelWheel(fixture.window, wheelPoint, -10000);
    QTRY_VERIFY(qAbs(scroll->property("contentX").toReal() - endOffset) < 1);
    QVERIFY(fixture.window->property("compactBreadcrumbs").toBool());
    const qreal compactWidth = scroll->property("contentWidth").toReal();
    fixture.window->setProperty("compactBreadcrumbs", false);
    QTRY_VERIFY(!control->property("compactBreadcrumbs").toBool());
    QTRY_VERIFY(scroll->property("contentWidth").toReal() > compactWidth);
    QTRY_VERIFY(!fade->isVisible());
    fixture.window->setProperty("compactBreadcrumbs", true);
    QTRY_VERIFY(qAbs(scroll->property("contentWidth").toReal() - compactWidth) < 1);
}

void F4QuickViewSurfaceTests::longBreadcrumbNavigationIsStableFromFirstFrame_data()
{
    QTest::addColumn<bool>("compact");
    QTest::newRow("compact") << true;
    QTest::newRow("full") << false;
}

void F4QuickViewSurfaceTests::longBreadcrumbNavigationIsStableFromFirstFrame()
{
    QFETCH(bool, compact);
    const auto sceneWithPath = [](const QString &path) {
        auto scene = shellScene({}, 0);
        auto shell = scene.value("shell").toMap();
        auto panels = shell.value("panels").toList();
        auto panel = panels[0].toMap();
        panel.insert("path", path);
        panel.insert("title", path);
        panels[0] = panel;
        shell.insert("panels", panels);
        scene.insert("shell", shell);
        return scene;
    };
    const QString parent = "/Users/zoin/.codex/worktrees/qt-run-current/f4/qt/host/build-qt-run2/bin/RelWithDebInfo/f4-qt-host.app";
    QuickViewFixture fixture(sceneWithPath(parent), true, true);
    QVERIFY(fixture.window);
    fixture.window->resize(1100, 640);
    fixture.window->setProperty("compactBreadcrumbs", compact);
    QTest::mouseMove(fixture.window, QPoint(700, 500));
    QTest::qWait(300);
    auto *control = fixture.item("panelPathTitle-0");
    QVERIFY(control);
    auto *scroll = visualItemWithObjectNamePrefix(control, "pathDynamicPart");
    QVERIFY(scroll);
    const qreal dpr = fixture.window->devicePixelRatio();
    const QPointF origin = control->mapToScene(QPointF{});
    const QRect crop(qRound(origin.x() * dpr), qRound(origin.y() * dpr),
                     qRound(control->width() * dpr), qRound(control->height() * dpr));
    for (int cycle = 0; cycle < 6; ++cycle) {
        const QString path = cycle % 2 ? parent : parent + "/Contents";
        // A new path must reveal its end, even after manual ancestor scrolling.
        scroll->setProperty("contentX", 0);
        fixture.shell.setScene(sceneWithPath(path));
        QCOMPARE(control->property("text").toString(), path);
        const QImage first = fixture.window->grabWindow();
        QVERIFY(!first.isNull());
        const qreal end = scroll->property("contentWidth").toReal() - scroll->width();
        QVERIFY(end > 0);
        const qreal offset = scroll->property("contentX").toReal();
        QVERIFY2(qAbs(offset - end) < 0.01,
                 qPrintable(QString("cycle %1 first-frame offset %2, expected %3")
                            .arg(cycle).arg(offset).arg(end)));
        QList<QQuickItem *> items{control};
        while (!items.isEmpty()) {
            auto *item = items.takeLast();
            items.append(item->childItems());
            const QString name = item->objectName();
            if (!item->isVisible() || item->width() <= 0
                || !(name.endsWith("-text") || name.endsWith("-separator")
                     || name.endsWith("-slash")))
                continue;
            const QPointF origin = item->mapToScene(QPointF{});
            QVERIFY2(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < 0.001,
                     qPrintable(QString("%1 physical x = %2").arg(name).arg(origin.x() * dpr)));
            QVERIFY2(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < 0.001,
                     qPrintable(QString("%1 physical y = %2").arg(name).arg(origin.y() * dpr)));
            QCOMPARE(item->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
            QCOMPARE(item->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
        }
        QTest::qWait(300);
        const QImage settled = fixture.window->grabWindow();
        QCOMPARE(first.copy(crop), settled.copy(crop));
        if (cycle == 0)
            QVERIFY(first.copy(crop).save(QDir(QDir::tempPath()).filePath(
                QString("f4-path-first-frame-%1.png").arg(compact ? "compact" : "full"))));
    }
}

void F4QuickViewSurfaceTests::pathBreadcrumbTextStaysFixedWhenNavigatingDeeper()
{
    const QFont previousFont = QGuiApplication::font();
    const auto restoreFont = qScopeGuard([previousFont]() {
        QGuiApplication::setFont(previousFont);
    });
    QFont appFont(QStringLiteral("Consolas"));
    appFont.setPixelSize(18);
    QGuiApplication::setFont(appFont);

    const auto sceneWithPath = [](const QString &path) {
        QVariantMap scene = shellScene({}, 0);
        QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
        QVariantList panels = shell.value(QStringLiteral("panels")).toList();
        QVariantMap leftPanel = panels.at(0).toMap();
        leftPanel.insert(QStringLiteral("path"), path);
        leftPanel.insert(QStringLiteral("title"), path);
        panels[0] = leftPanel;
        shell.insert(QStringLiteral("panels"), panels);
        scene.insert(QStringLiteral("shell"), shell);
        return scene;
    };

    QuickViewFixture fixture(sceneWithPath(
                                 QStringLiteral("C:\\WINDOWS\\system32")),
                             true, true);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    if (qAbs(dpr - 1.75) >= 0.001 && qAbs(dpr - 2.0) >= 0.001)
        QSKIP("175% or 200% scale invocation required");
    fixture.window->resize(1800, 640);
    QCoreApplication::processEvents();
    QTest::qWait(50);

    QQuickItem *const rootItem = fixture.window->contentItem();
    QQuickItem *const pathControl = fixture.item(
        QStringLiteral("panelPathTitle-0"));
    QVERIFY(rootItem);
    QVERIFY(pathControl);

    QQuickItem *system32Before = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (system32Before = visualItemWithObjectNamePrefix(
             pathControl,
             QStringLiteral("pathBreadcrumb-1-text"))) != nullptr,
        3000);
    QTest::qWait(50);
    const QPointF beforeOrigin = system32Before->mapToItem(
        rootItem, QPointF{});
    const auto verifyPhysicalOrigin = [dpr](const QPointF &origin,
                                             const QString &state) {
        const qreal physicalX = origin.x() * dpr;
        const qreal physicalY = origin.y() * dpr;
        const QString details = QStringLiteral(
            "%1 system32 text origin is (%2, %3) physical px")
                                    .arg(state)
                                    .arg(physicalX, 0, 'f', 6)
                                    .arg(physicalY, 0, 'f', 6);
        QVERIFY2(qAbs(physicalX - qRound(physicalX)) < 0.001,
                 qPrintable(details));
        QVERIFY2(qAbs(physicalY - qRound(physicalY)) < 0.001,
                 qPrintable(details));
    };
    verifyPhysicalOrigin(beforeOrigin, QStringLiteral("before navigation"));
    QImage frameBefore;
    QTRY_VERIFY_WITH_TIMEOUT(
        !(frameBefore = fixture.window->grabWindow()).isNull(), 3000);
    const auto physicalRect = [rootItem, dpr](QQuickItem *item) {
        const QPointF topLeft = item->mapToItem(rootItem, QPointF{});
        const int left = qFloor(topLeft.x() * dpr);
        const int top = qFloor(topLeft.y() * dpr);
        const int right = qCeil((topLeft.x() + item->width()) * dpr);
        const int bottom = qCeil((topLeft.y() + item->height()) * dpr);
        return QRect(left, top, right - left, bottom - top);
    };
    const QRect beforeRect = physicalRect(system32Before);
    const QImage beforeText = frameBefore.copy(beforeRect);

    fixture.shell.setScene(sceneWithPath(
        QStringLiteral("C:\\WINDOWS\\system32\\az")));
    QTRY_COMPARE_WITH_TIMEOUT(pathControl->property("text").toString(),
                              QStringLiteral("C:\\WINDOWS\\system32\\az"),
                              3000);
    QTest::qWait(100);
    QCoreApplication::processEvents();

    QQuickItem *system32After = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (system32After = visualItemWithObjectNamePrefix(
             pathControl,
             QStringLiteral("pathBreadcrumb-1-text"))) != nullptr,
        3000);
    const QPointF afterOrigin = system32After->mapToItem(
        rootItem, QPointF{});
    verifyPhysicalOrigin(afterOrigin, QStringLiteral("after navigation"));
    const qreal shiftPhysical = (afterOrigin.x() - beforeOrigin.x()) * dpr;
    QVERIFY2(qAbs(shiftPhysical) < 0.001,
             qPrintable(QStringLiteral(
                 "system32 breadcrumb moved by %1 physical px")
                            .arg(shiftPhysical, 0, 'f', 6)));

    QImage frameAfter;
    QTRY_VERIFY_WITH_TIMEOUT(
        !(frameAfter = fixture.window->grabWindow()).isNull(), 3000);
    const QRect afterRect = physicalRect(system32After);
    QCOMPARE(afterRect, beforeRect);
    const QString difference = exactImageDifference(
        frameAfter.copy(afterRect), beforeText);
    QVERIFY2(difference.isEmpty(), qPrintable(difference));

    pathControl->setProperty("editMode", true);
    QCoreApplication::processEvents();
    QTest::qWait(20);
    QQuickItem *const pathField = fixture.item(QStringLiteral("pathField"));
    QQuickItem *const dynamicPart = visualItemWithObjectNamePrefix(
        pathControl, QStringLiteral("pathDynamicPart"));
    QVERIFY(pathField);
    QVERIFY(dynamicPart);
    QCOMPARE(pathField->property("font").value<QFont>(),
             system32After->property("font").value<QFont>());
    QVERIFY(pathField->property("visible").toBool());
    QVERIFY(!dynamicPart->property("visible").toBool());
    QVERIFY(!system32After->isVisible());
}

void F4QuickViewSurfaceTests::commandLineUsesOriginalSemanticRendererAndCursor()
{
    QVariantMap scene = shellScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    const QString text(180, QLatin1Char('x'));
    const QString promptIdentity = QStringLiteral("zoin@host");
    const QString promptLocation = QStringLiteral(":/path$ ");
    const QString prompt = promptIdentity + promptLocation;
    const QColor identityColor(QStringLiteral("#8ae234"));
    const QColor locationColor(QStringLiteral("#d3d7cf"));
    const QVariantList promptRuns{
        QVariantMap{
            {QStringLiteral("text"), promptIdentity},
            {QStringLiteral("foreground"), identityColor.name()},
            {QStringLiteral("background"), QStringLiteral("#555753")},
        },
        QVariantMap{
            {QStringLiteral("text"), promptLocation},
            {QStringLiteral("foreground"), locationColor.name()},
            {QStringLiteral("background"), QStringLiteral("#555753")},
        },
    };
    const QVariantList renderedRuns{QVariantMap{
        {QStringLiteral("text"), prompt + text},
        {QStringLiteral("foreground"), QStringLiteral("#e8edf2")},
        {QStringLiteral("background"), QStringLiteral("#000000")},
    }};
    shell.insert(QStringLiteral("commandLine"), QVariantMap{
        {QStringLiteral("visible"), true},
        {QStringLiteral("prompt"), prompt},
        {QStringLiteral("promptRuns"), promptRuns},
        {QStringLiteral("text"), text},
        {QStringLiteral("cursorPosition"), text.size()},
        {QStringLiteral("runs"), renderedRuns},
        {QStringLiteral("cursorPrefixRuns"), renderedRuns},
        {QStringLiteral("cursorShape"), QStringLiteral("underline")},
        {QStringLiteral("cursorVisible"), true},
    });
    scene.insert(QStringLiteral("shell"), shell);

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    fixture.window->setProperty("commandLineGraphicalCursor", false);
    auto *presentation = fixture.item(QStringLiteral("commandLinePresentation"));
    auto *commandLineView = fixture.item(QStringLiteral("commandLineView"));
    auto *promptItem = fixture.item(QStringLiteral("commandLinePrompt"));
    auto *inputItem = fixture.item(QStringLiteral("commandLineInput"));
    auto *cursor = fixture.item(QStringLiteral("commandLineCursor"));
    QVERIFY(presentation);
    QVERIFY(commandLineView);
    QVERIFY(promptItem);
    QVERIFY(inputItem);
    QVERIFY(cursor);
    const QColor defaultCommandLineBackground(QStringLiteral("#141921"));
    QCOMPARE(fixture.window->property("commandLineBg").value<QColor>(),
             defaultCommandLineBackground);
    QCOMPARE(commandLineView->property("color").value<QColor>(),
             defaultCommandLineBackground);
    const QColor themedCommandLineBackground(QStringLiteral("#264653"));
    QVERIFY(fixture.window->setProperty("commandLineBg",
                                        themedCommandLineBackground));
    QTRY_COMPARE_WITH_TIMEOUT(
        commandLineView->property("color").value<QColor>(),
        themedCommandLineBackground, 1000);
    QVERIFY(fixture.window->setProperty("commandLineBg",
                                        QColor(Qt::transparent)));
    QTRY_COMPARE_WITH_TIMEOUT(
        commandLineView->property("color").value<QColor>(),
        QColor(Qt::transparent), 1000);
    QVERIFY2(presentation->width() > fixture.window->width() * 0.90,
             "the restored semantic command renderer must use the full row");
    QCOMPARE(presentation->x(), 16.0);
    QCOMPARE(cursor->height(), qRound(2.0 * fixture.window->devicePixelRatio())
                              / fixture.window->devicePixelRatio());
    QVERIFY(cursor->width() > 2.0);
    QVERIFY(cursor->isVisible());
    QCOMPARE(cursor->property("color").value<QColor>(), QColor(Qt::white));
    cursor->setProperty("blinkOn", false);
    auto *grid = fixture.window->findChild<TestGrid *>();
    QVERIFY(grid);
    emit grid->keyboardActivity();
    QTRY_VERIFY_WITH_TIMEOUT(cursor->property("blinkOn").toBool(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(cursor->x() > presentation->x(), 1000);

    QVariantMap updatedScene = scene;
    QVariantMap updatedShell = updatedScene.value(QStringLiteral("shell")).toMap();
    QVariantMap updatedCommandLine = updatedShell
        .value(QStringLiteral("commandLine")).toMap();
    updatedCommandLine.insert(QStringLiteral("text"), text + QStringLiteral("x"));
    updatedCommandLine.insert(QStringLiteral("cursorPosition"), text.size() + 1);
    updatedShell.insert(QStringLiteral("commandLine"), updatedCommandLine);
    updatedScene.insert(QStringLiteral("shell"), updatedShell);
    fixture.shell.setScene(updatedScene);
    QTRY_COMPARE_WITH_TIMEOUT(cursor->property("textPosition").toInt(),
                              text.size() + 1, 1000);

    updatedCommandLine.insert(QStringLiteral("text"), QStringLiteral("a"));
    updatedCommandLine.insert(QStringLiteral("cursorPosition"), 1);
    updatedShell.insert(QStringLiteral("commandLine"), updatedCommandLine);
    updatedScene.insert(QStringLiteral("shell"), updatedShell);
    fixture.shell.setScene(updatedScene);
    QTRY_COMPARE_WITH_TIMEOUT(cursor->property("textPosition").toInt(), 1, 1000);
    const qreal cursorBeforeTyping = cursor->x();

    updatedCommandLine.insert(QStringLiteral("text"), QStringLiteral("ab"));
    updatedCommandLine.insert(QStringLiteral("cursorPosition"), 2);
    updatedShell.insert(QStringLiteral("commandLine"), updatedCommandLine);
    updatedScene.insert(QStringLiteral("shell"), updatedShell);
    fixture.shell.setScene(updatedScene);
    QTRY_COMPARE_WITH_TIMEOUT(cursor->property("textPosition").toInt(), 2, 1000);
    QTRY_VERIFY_WITH_TIMEOUT(cursor->x() > cursorBeforeTyping, 1000);

    QVERIFY2(promptItem->width() <= presentation->width() * 0.5 + 0.5,
             "the prompt may consume at most half of the command row");
    QVERIFY(promptItem->property("ignoreRunBackground").toBool());
    bool foundIdentityRun = false;
    bool foundLocationRun = false;
    QList<QQuickItem *> promptChildren = promptItem->childItems();
    for (qsizetype index = 0; index < promptChildren.size(); ++index) {
        QQuickItem *child = promptChildren.at(index);
        promptChildren.append(child->childItems());
        const QString childText = child->property("text").toString();
        const QColor childColor = child->property("color").value<QColor>();
        if (childText == promptIdentity && childColor == identityColor) {
            foundIdentityRun = true;
            QCOMPARE(child->parentItem()->property("color").value<QColor>().alpha(),
                     0);
        }
        if (childText == promptLocation && childColor == locationColor) {
            foundLocationRun = true;
            QCOMPARE(child->parentItem()->property("color").value<QColor>().alpha(),
                     0);
        }
    }
    QVERIFY2(foundIdentityRun,
             "the user/host prompt run must preserve its semantic foreground");
    QVERIFY2(foundLocationRun,
             "the path/suffix prompt run must preserve its semantic foreground");
    QCOMPARE(inputItem->property("text").toString(), QStringLiteral("ab"));
    QVERIFY2(inputItem->width() >= presentation->width() * 0.5 - 0.5,
             "the command input must retain at least half of the row");

    auto *backdrop = fixture.item(QStringLiteral("terminalBackdrop"));
    auto *commandLine = fixture.item(QStringLiteral("commandLineView"));
    QVERIFY(backdrop);
    QVERIFY(commandLine);
    const QColor terminalColor = backdrop->property("color").value<QColor>();
    const QColor commandLineColor =
        commandLine->property("color").value<QColor>();
    QCOMPARE(terminalColor.alphaF(), 0.0);
    QCOMPARE(commandLineColor.alphaF(), 0.0);
}

void F4QuickViewSurfaceTests::commandLineHeightChangesOncePerEdit()
{
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    QVariantMap command{{"visible",true},{"multiline",true},{"wordWrap",true},{"text","one"}};
    shell.insert("commandLine",command); scene.insert("shell",shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *box = fixture.item("commandLineView");
    QVERIFY(box);
    QTest::qWait(50);
    QSignalSpy changes(box,&QQuickItem::heightChanged);
    for (const QString &text : {QString("one\ntwo\nthree"),QString("one"),QString("one\n"),QString("app -a -b -c")}) {
        changes.clear();
        command.insert("text",text);
        command.insert("cursorPosition",text.size());
        fixture.shell.setCommandLine(command);
        QTest::qWait(30);
        qInfo() << "command height updates" << text << changes.count();
        QVERIFY2(changes.count() <= 1, "one edit triggered repeated panel relayouts");
    }
}

void F4QuickViewSurfaceTests::commandLineGraphicalCaretIsOptionalAndPersisted()
{
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    QVariantMap command{{"visible",true},{"multiline",true},{"text","first\nsecond"},
                        {"cursorPosition",8},{"cursorVisible",true},{"cursorShape","underline"}};
    shell.insert("commandLine", command);
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *cursor = fixture.item("commandLineCursor");
    auto *input = fixture.item("commandLineInput");
    QVERIFY(cursor && input);
    QTest::qWait(50);
    QVERIFY(fixture.window->property("commandLineGraphicalCursor").toBool());
    QVERIFY(cursor->height() > cursor->width()*2);
    const qreal dpr = fixture.window->devicePixelRatio();
    QCOMPARE(cursor->width(), qRound(2*dpr)/dpr);
    for (bool graphical : {false,true}) {
        fixture.window->setProperty("commandLineGraphicalCursor", graphical);
        QTest::qWait(30);
        QVERIFY(graphical ? cursor->height() > cursor->width() : cursor->width() > cursor->height());
        const auto origin = cursor->mapToItem(fixture.window->contentItem(), QPointF());
        for (const auto point : {origin, origin + QPointF(cursor->width(),cursor->height())}) {
            QVERIFY(qAbs(point.x()*dpr-qRound(point.x()*dpr)) < 0.01);
            QVERIFY(qAbs(point.y()*dpr-qRound(point.y()*dpr)) < 0.01);
        }
        QCOMPARE(cursor->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
        QCOMPARE(cursor->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
    }
    QVERIFY(fixture.window->grabWindow().save(".diagnostics/command-graphical-caret-175.png"));
    fixture.window->setProperty("commandLineGraphicalCursor", false);
    QVERIFY(QMetaObject::invokeMethod(fixture.window,"saveThemeToPersistence"));
    QCOMPARE(fixture.themePersistence.theme().value("commandLineGraphicalCursor").toBool(), false);
    fixture.window->setProperty("commandLineGraphicalCursor", true);
    QVERIFY(QMetaObject::invokeMethod(fixture.window,"loadThemeFromPersistence"));
    QCOMPARE(fixture.window->property("commandLineGraphicalCursor").toBool(), false);
    fixture.themePersistence.setTheme({{"showSelectionBorders",true}});
    QVERIFY(QMetaObject::invokeMethod(fixture.window,"loadThemeFromPersistence"));
    QCOMPARE(fixture.window->property("commandLineGraphicalCursor").toBool(), true);
    command.insert("cursorShape", "block");
    fixture.shell.setCommandLine(command);
    QTRY_VERIFY(cursor->width() > qRound(2*dpr)/dpr);
    QVERIFY(cursor->height() > 2);
}

void F4QuickViewSurfaceTests::commandLineClickPositionsCaret()
{
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    const QString text = QString::fromUtf8("a😀bc -option value");
    QVariantMap command{{"visible", true}, {"multiline", true}, {"wordWrap", true},
                        {"text", text}, {"cursorPosition", text.size()}};
    shell.insert("commandLine", command);
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *input = fixture.item("commandLineInput");
    QVERIFY(input);
    QTRY_VERIFY(input->property("lineCount").toInt() > 1);
    // The inserted argument break adds a display position, not a source byte.
    for (const auto pair : {QPair<int, int>(3, 3), QPair<int, int>(8, 7)}) {
        QRectF rect;
        QVERIFY(QMetaObject::invokeMethod(input, "positionToRectangle",
                Q_RETURN_ARG(QRectF, rect), Q_ARG(int, pair.first)));
        fixture.shell.clearActions();
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                         input->mapToScene(rect.center()).toPoint());
        QTRY_COMPARE(fixture.shell.actions.size(), 1);
        const auto action = fixture.shell.actions.last();
        QCOMPARE(action.value("action").toString(), "commandLine.focus");
        QVERIFY(action.contains("cursorPosition"));
        QCOMPARE(action.value("cursorPosition").toInt(), pair.second);
    }
}

void F4QuickViewSurfaceTests::commandLineMultilineScrollAndSelection()
{
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    QStringList lines;
    for (int i = 0; i < 80; ++i)
        lines << QStringLiteral("row%1 alpha beta").arg(i);
    const QString text = lines.join(QLatin1Char('\n'));
    QVariantMap command{{"visible", true}, {"focused", true}, {"ownsNavigation", true},
                        {"multiline", true}, {"wordWrap", false},
                        {"text", text}, {"cursorPosition", text.size()}};
    shell.insert("commandLine", command);
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *box = fixture.item("commandLineView");
    auto *input = fixture.item("commandLineInput");
    auto *bar = fixture.item("commandLineScrollBar");
    QVERIFY(box && input && bar);
    QTRY_VERIFY(bar->isVisible());
    QTRY_VERIFY(box->property("scrollTop").toDouble() > 0);
    const qreal maxScroll = box->property("maxScrollTop").toDouble();
    QVERIFY(maxScroll > 0);
    QVERIFY(QMetaObject::invokeMethod(box, "setScrollTop", Q_ARG(QVariant, 0.0)));
    QTRY_VERIFY(qAbs(bar->property("position").toDouble()) < 0.002);
    QVERIFY(QMetaObject::invokeMethod(box, "setScrollTop", Q_ARG(QVariant, maxScroll)));
    QTRY_VERIFY(qAbs(bar->property("position").toDouble()
                     + bar->property("size").toDouble() - 1.0) < 0.002);
    const qreal top = box->property("scrollTop").toDouble();
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Up);
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "commandLine.cursor");
    QTest::qWait(30);
    QCOMPARE(box->property("scrollTop").toDouble(), top);

    const QRectF caret = input->property("cursorRectangle").toRectF();
    const QPoint point = input->mapToScene(QPointF(12, caret.y() + caret.height() / 2)).toPoint();
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, point);
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, point);
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "commandLine.select");
    QVERIFY(fixture.shell.actions.last().value("cursorPosition").toInt()
            > fixture.shell.actions.last().value("anchor").toInt());
    QVERIFY(input->property("selectionEnd").toInt()
            > input->property("selectionStart").toInt());

    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, point);
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "commandLine.select");
    const int paragraphStart = fixture.shell.actions.last().value("anchor").toInt();
    const int paragraphEnd = fixture.shell.actions.last().value("cursorPosition").toInt();
    QVERIFY(paragraphStart >= 0 && paragraphEnd > paragraphStart);
    QCOMPARE(paragraphStart, text.lastIndexOf('\n', paragraphStart - 1) + 1);
    const int nextBreak = text.indexOf('\n', paragraphStart);
    QCOMPARE(paragraphEnd, nextBreak < 0 ? text.size() : nextBreak);

    fixture.shell.clearActions();
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, point);
    QTest::mouseMove(fixture.window, point + QPoint(60, 0));
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier,
                        point + QPoint(60, 0));
    QVERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "commandLine.select");
    QVERIFY(fixture.shell.actions.last().value("cursorPosition").toInt()
            > fixture.shell.actions.last().value("anchor").toInt());

    QTest::qWait(450);
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, point);
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, point);
    QTest::mouseMove(fixture.window, point + QPoint(95, 0));
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier,
                        point + QPoint(95, 0));
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    const auto wordDrag = fixture.shell.actions.last();
    QCOMPARE(wordDrag.value("action").toString(), "commandLine.select");
    const int wordStart = wordDrag.value("anchor").toInt();
    const int wordEnd = wordDrag.value("cursorPosition").toInt();
    QVERIFY(wordEnd > wordStart);
    QVERIFY(wordStart == 0 || text.at(wordStart - 1).isSpace());
    QVERIFY(wordEnd == text.size() || text.at(wordEnd).isSpace());
}

void F4QuickViewSurfaceTests::commandLineAltDragUsesRectangularSelection()
{
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    const QString text = QStringLiteral("abcdef\n123456\nuvwxyz");
    QVariantMap command{{"visible", true}, {"focused", true},
                        {"ownsNavigation", true}, {"multiline", true},
                        {"wordWrap", false}, {"text", text},
                        {"cursorPosition", 0}};
    shell.insert("commandLine", command);
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *input = fixture.item(QStringLiteral("commandLineInput"));
    QVERIFY(input);
    QTRY_COMPARE(input->property("lineCount").toInt(), 3);

    QRectF anchorRect;
    QRectF focusRect;
    QVERIFY(QMetaObject::invokeMethod(
        input, "positionToRectangle", Q_RETURN_ARG(QRectF, anchorRect),
        Q_ARG(int, 1)));
    QVERIFY(QMetaObject::invokeMethod(
        input, "positionToRectangle", Q_RETURN_ARG(QRectF, focusRect),
        Q_ARG(int, 18)));
    const QPoint anchor = input->mapToScene(anchorRect.center()).toPoint();
    const QPoint focus = input->mapToScene(focusRect.center()).toPoint();

    fixture.shell.clearActions();
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::AltModifier, anchor);
    QTest::mouseMove(fixture.window, focus, 20);
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, focus);
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.shell.actions.isEmpty(), 1000);
    const QVariantMap action = fixture.shell.actions.constLast();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("commandLine.select"));
    QVERIFY(action.value(QStringLiteral("block")).toBool());
    QCOMPARE(action.value(QStringLiteral("anchor")).toInt(), 1);
    QCOMPARE(action.value(QStringLiteral("cursorPosition")).toInt(), 20);

    auto wrappedScene = shellScene();
    auto wrappedShell = wrappedScene.value("shell").toMap();
    const QString wrappedText = QStringLiteral("tool ")
        + QString(600, QLatin1Char('x')) + QStringLiteral(" -alpha tail");
    QVariantMap wrappedCommand{{"visible", true}, {"focused", true},
                               {"ownsNavigation", true}, {"multiline", true},
                               {"wordWrap", true}, {"text", wrappedText},
                               {"cursorPosition", 0}};
    wrappedShell.insert("commandLine", wrappedCommand);
    wrappedScene.insert("shell", wrappedShell);
    QuickViewFixture wrappedFixture(wrappedScene);
    QVERIFY(wrappedFixture.window);
    auto *wrappedInput = wrappedFixture.item(QStringLiteral("commandLineInput"));
    auto *wrappedBox = wrappedFixture.item(QStringLiteral("commandLineView"));
    QVERIFY(wrappedInput && wrappedBox);
    QTRY_VERIFY(wrappedInput->property("lineCount").toInt() > 3);

    QRectF zeroRect;
    QRectF oneRect;
    QVERIFY(QMetaObject::invokeMethod(
        wrappedInput, "positionToRectangle", Q_RETURN_ARG(QRectF, zeroRect),
        Q_ARG(int, 0)));
    QVERIFY(QMetaObject::invokeMethod(
        wrappedInput, "positionToRectangle", Q_RETURN_ARG(QRectF, oneRect),
        Q_ARG(int, 1)));
    const qreal cellWidth = oneRect.x() - zeroRect.x();
    QVERIFY(cellWidth > 0);
    const qreal lineHeight = wrappedBox->property("textLineHeight").toReal();
    QVERIFY(lineHeight > 0);
    const QPoint wrappedAnchor = wrappedInput->mapToScene(
        QPointF(2.5 * cellWidth, lineHeight / 2)).toPoint();

    wrappedFixture.shell.clearActions();
    QTest::mousePress(wrappedFixture.window, Qt::LeftButton, Qt::AltModifier,
                      wrappedAnchor);
    QCoreApplication::processEvents();
    const QPoint wrappedFocus = wrappedInput->mapToScene(
        QPointF(7.5 * cellWidth, 2.5 * lineHeight)).toPoint();
    QTest::mouseMove(wrappedFixture.window, wrappedFocus, 20);
    auto *overlay = wrappedFixture.item(QStringLiteral("commandLineBlockSelectionOverlay"));
    QVERIFY(overlay);
    QElapsedTimer feedbackTimer;
    feedbackTimer.start();
    QTest::qWait(100); // No Go response is supplied by this fixture.
    QVERIFY2(overlay->isVisible(), "drag feedback must not wait for a Go round trip");
    QCOMPARE(overlay->property("lastRow").toInt(), 2);
    qInfo() << "ALT_DRAG delayed-backend feedback visible after" << feedbackTimer.elapsed() << "ms";
    auto *focusArea = wrappedFixture.item(QStringLiteral("commandLineFocusArea"));
    QVERIFY(focusArea);
    wrappedFixture.shell.clearActions();
    qint64 total = 0, worst = 0;
    for (int i = 0; i < 500; ++i) {
        const int column = 6 + i % 2;
        feedbackTimer.start();
        QVERIFY(QMetaObject::invokeMethod(focusArea, "selectAt", Qt::DirectConnection,
            Q_ARG(QVariant, 3), Q_ARG(QVariant, 150), Q_ARG(QVariant, true),
            Q_ARG(QVariant, 0), Q_ARG(QVariant, 2), Q_ARG(QVariant, 2), Q_ARG(QVariant, column)));
        QCOMPARE(overlay->property("lastColumn").toInt(), column);
        const auto elapsed = feedbackTimer.nsecsElapsed();
        total += elapsed;
        worst = qMax(worst, elapsed);
    }
    qInfo() << "ALT_COMMAND mouse-to-selection synchronous us average" << total / 500.0 / 1000
            << "max" << worst / 1000.0;
    QCOMPARE(wrappedFixture.shell.actions.size(), 0);
    QTest::mouseRelease(wrappedFixture.window, Qt::LeftButton, Qt::NoModifier,
                        wrappedFocus);
    QTRY_VERIFY_WITH_TIMEOUT(!wrappedFixture.shell.actions.isEmpty(), 1000);
    QCOMPARE(wrappedFixture.shell.actions.size(), 1);
    const QVariantMap wrappedAction = wrappedFixture.shell.actions.constLast();
    QVERIFY(wrappedAction.value(QStringLiteral("block")).toBool());
    QVERIFY2(wrappedAction.contains(QStringLiteral("blockAnchorRow")),
             "block selection must carry the rendered Qt row coordinates");
    QCOMPARE(wrappedAction.value(QStringLiteral("blockAnchorRow")).toInt(), 0);
    QCOMPARE(wrappedAction.value(QStringLiteral("blockAnchorColumn")).toInt(), 2);
    QCOMPARE(wrappedAction.value(QStringLiteral("blockFocusRow")).toInt(), 2);
    QCOMPARE(wrappedAction.value(QStringLiteral("blockFocusColumn")).toInt(), 7);
    QVERIFY(wrappedAction.value(QStringLiteral("blockWrapWidth")).toInt() > 1);
    for (const auto &key : {"blockAnchorRow", "blockAnchorColumn", "blockFocusRow", "blockFocusColumn"})
        wrappedCommand.insert(QString::fromLatin1(key), wrappedAction.value(QString::fromLatin1(key)));
    wrappedCommand.insert("blockSelection", true);
    wrappedShell.insert("commandLine", wrappedCommand);
    wrappedScene.insert("shell", wrappedShell);
    wrappedFixture.shell.setScene(wrappedScene);
    QCoreApplication::processEvents();
    wrappedCommand.insert("blockSelection", false);
    wrappedShell.insert("commandLine", wrappedCommand);
    wrappedScene.insert("shell", wrappedShell);
    wrappedFixture.shell.setScene(wrappedScene);
    QTRY_VERIFY(!overlay->isVisible());
}

void F4QuickViewSurfaceTests::commandLineArrowsNavigateVisualLinesBeforeHistory_data()
{
    QTest::addColumn<bool>("wordWrap");
    QTest::addColumn<int>("start");
    QTest::newRow("plain-column") << false << 9;
    QTest::newRow("plain-end") << false << 12;
    QTest::newRow("rich-column") << true << 9;
    QTest::newRow("rich-end") << true << 12;
}

void F4QuickViewSurfaceTests::commandLineArrowsNavigateVisualLinesBeforeHistory()
{
    QFETCH(bool, wordWrap);
    QFETCH(int, start);
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    QVariantMap command{{"visible", true}, {"focused", true}, {"ownsNavigation", true},
                        {"multiline", true}, {"text", "abc\nx\nabcdef"},
                        {"wordWrap", wordWrap}, {"cursorPosition", start}, {"cursorVisible", true}};
    shell.insert("commandLine", command);
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *input = fixture.item("commandLineInput");
    QVERIFY(input);
    QTRY_COMPARE(input->property("cursorPosition").toInt(), start);
    for (const auto step : {QPair<Qt::Key, int>(Qt::Key_Up, 5),
                           QPair<Qt::Key, int>(Qt::Key_Up, 3),
                           QPair<Qt::Key, int>(Qt::Key_Down, 5),
                           QPair<Qt::Key, int>(Qt::Key_Down, start)}) {
        fixture.shell.clearActions();
        QTest::keyClick(fixture.window, step.first);
        QTRY_COMPARE(fixture.shell.actions.size(), 1);
        const auto action = fixture.shell.actions.last();
        QCOMPARE(action.value("action").toString(), "commandLine.cursor");
        QCOMPARE(action.value("cursorPosition").toInt(), step.second);
        command.insert("cursorPosition", step.second);
        fixture.shell.setCommandLine(command);
        QTRY_COMPARE(input->property("cursorPosition").toInt(), step.second);
    }
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Down);
    QCOMPARE(fixture.shell.actions.size(), 0);
    QCOMPARE(input->property("cursorPosition").toInt(), start);
}

void F4QuickViewSurfaceTests::commandLineArrowsUseWrappedGeometry()
{
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    const QString text = "tool -alpha value -beta value";
    const int start = text.indexOf("-beta") + 4;
    QVariantMap command{{"visible", true}, {"focused", true}, {"ownsNavigation", true},
                        {"multiline", true}, {"wordWrap", true}, {"text", text},
                        {"cursorPosition", start}, {"cursorVisible", true}};
    shell.insert("commandLine", command);
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *input = fixture.item("commandLineInput");
    QVERIFY(input);
    QTRY_COMPARE(input->property("lineCount").toInt(), 3);
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Up);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.last().value("cursorPosition").toInt(), text.indexOf("-alpha") + 4);
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "commandLine.cursor");

    const QString wrapped(500, QLatin1Char('x'));
    command.insert("wordWrap", false);
    command.insert("text", wrapped);
    command.insert("cursorPosition", wrapped.size() - 5);
    fixture.shell.setCommandLine(command);
    QTRY_COMPARE(input->property("cursorPosition").toInt(), wrapped.size() - 5);
    QTRY_VERIFY(input->property("lineCount").toInt() > 2);
    const QRectF previous = input->property("cursorRectangle").toRectF();
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Up);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "commandLine.cursor");
    const QRectF current = input->property("cursorRectangle").toRectF();
    QVERIFY(qAbs(current.y() - (previous.y() - previous.height())) < 0.1);
    QVERIFY(qAbs(current.x() - previous.x()) < 1.0);
    QVERIFY(fixture.shell.actions.last().value("cursorPosition").toInt() < wrapped.size() - 5);
    QString displayed;
    QVERIFY(QMetaObject::invokeMethod(input, "getText", Q_RETURN_ARG(QString, displayed),
                                     Q_ARG(int, 0), Q_ARG(int, wrapped.size())));
    QCOMPARE(displayed, wrapped);

    const qreal dpr = fixture.window->devicePixelRatio();
    for (auto *leaf : {input, fixture.item("commandLineCursor")}) {
        QVERIFY(leaf);
        const QPointF origin = leaf->mapToScene(QPointF());
        QVERIFY(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < 0.01);
        QVERIFY(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < 0.01);
        QCOMPARE(leaf->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    }
}

void F4QuickViewSurfaceTests::commandLineClickTransfersFocus()
{
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    QVariantMap command{{"visible",true},{"ownsNavigation",false}};
    shell.insert("commandLine", command);
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *box = fixture.item("commandLineView");
    QVERIFY(box);
    const auto colors = [&]() { return qmlObjectProperties(fixture.window->property("galleryThemePalette")); };
    const auto active = colors().value("cursor").value<QColor>();
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                     box->mapToScene(QPointF(box->width()/2,box->height()/2)).toPoint());
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "commandLine.focus");
    command.insert("ownsNavigation", true);
    fixture.shell.setCommandLine(command);
    QTest::qWait(50);
    for (const QString &key : {QString("cursor"),QString("cursorBackground"),QString("cursorBorder"),QString("cardCursorBorder")}) {
        const QColor inactive = colors().value(key).value<QColor>();
        QVERIFY(inactive.isValid());
        QCOMPARE(inactive.red(), inactive.green());
        QCOMPARE(inactive.green(), inactive.blue());
    }
    QVERIFY(colors().value("cursor").value<QColor>() != active);
    for (int side : {0,1}) {
        auto *panel = visualItemWithObjectName(fixture.window->contentItem(), "filePanel-" + QString::number(side));
        QVERIFY(panel);
        auto *path = fixture.item("panelPathTitle-" + QString::number(side));
        QVERIFY(path);
        // Test body and path chrome, not the expansion button now overlaid
        // at (10,10), whose separate purpose is to change panel visibility.
        const QPointF chromePoint = path->mapToItem(panel,
            QPointF(path->width()-4, path->height()/2));
        for (const QPointF point : {QPointF(panel->width()/2,panel->height()/2), chromePoint}) {
            fixture.shell.clearActions();
            moveNativePointer(fixture.window, panel->mapToScene(point).toPoint());
            QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, panel->mapToScene(point).toPoint());
            bool returnedFocus = false;
            for (const auto &action : fixture.shell.actions)
                returnedFocus |= action.value("action").toString() == "panel.activate" && action.value("side").toInt() == side;
            if (!returnedFocus)
                qInfo() << "[FIX:command-focus] actions" << fixture.shell.actions;
            QVERIFY2(returnedFocus, qPrintable(QString(
                "panel %1 click (%2,%3), actions=%4")
                .arg(side).arg(point.x()).arg(point.y())
                .arg(fixture.shell.actions.size())));
        }
    }
    command.insert("ownsNavigation", false);
    fixture.shell.setCommandLine(command);
    QTRY_COMPARE(colors().value("cursor").value<QColor>(), active);
}

void F4QuickViewSurfaceTests::commandLineDropOutlineMatchesPanels()
{
    auto scene = shellScene();
    auto shell = scene.value(QStringLiteral("shell")).toMap();
    shell.insert(QStringLiteral("commandLine"), QVariantMap{{QStringLiteral("visible"), true}});
    scene.insert(QStringLiteral("shell"), shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *box = fixture.item(QStringLiteral("commandLineView"));
    auto *outline = fixture.item(QStringLiteral("commandLineDropOutline"));
    QVERIFY(box && outline);
    QVERIFY(!outline->isVisible());
    box->setProperty("dropHovered", true);
    QTRY_VERIFY(outline->isVisible());
    QCOMPARE(outline->property("color").value<QColor>(), QColor(Qt::transparent));
    const qreal dpr = fixture.window->devicePixelRatio();
    const auto border = QQmlProperty(outline, QStringLiteral("border.width")).read().toReal();
    QCOMPARE(border*dpr, 2.0);
    QCOMPARE(QQmlProperty(outline, QStringLiteral("border.color")).read().value<QColor>(),
             fixture.window->property("gallerySelectionColor").value<QColor>());
    const auto origin = outline->mapToItem(fixture.window->contentItem(), QPointF());
    for (const QPointF point : {origin, origin+QPointF(outline->width(),outline->height())}) {
        QVERIFY(qAbs(point.x()*dpr-qRound(point.x()*dpr)) < 0.01);
        QVERIFY(qAbs(point.y()*dpr-qRound(point.y()*dpr)) < 0.01);
    }
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    QVERIFY(imageContainsColor(capture, fixture.window->property("gallerySelectionColor").value<QColor>()));
    QVERIFY(capture.save(QStringLiteral(".diagnostics/command-drop-outline-175.png")));
    box->setProperty("dropHovered", false);
    QTRY_VERIFY(!outline->isVisible());
}

void F4QuickViewSurfaceTests::commandLineEmptyBaseline()
{
    for (bool rich : {false, true}) {
        auto scene = shellScene();
        auto shell = scene.value(QStringLiteral("shell")).toMap();
        QVariantMap command{{"visible", true}, {"multiline", rich}, {"wordWrap", rich},
                            {"prompt", "> "}, {"text", "abc"},
                            {"cursorPosition", 0}, {"cursorVisible", true}};
        shell.insert("commandLine", command);
        scene.insert("shell", shell);
        QuickViewFixture fixture(scene);
        auto *input = fixture.item(QStringLiteral("commandLineInput"));
        auto *cursor = fixture.item(QStringLiteral("commandLineCursor"));
        QVERIFY(input && cursor);
        QTest::qWait(100);
        const auto baseline = input->mapToScene(QPointF(0, input->baselineOffset())).y();
        const auto caretY = cursor->mapToScene(QPointF()).y();
        for (const QString &text : {QString(), QStringLiteral("abc"), QString()}) {
            command.insert("text", text);
            shell.insert("commandLine", command);
            scene.insert("shell", shell);
            fixture.shell.setScene(scene);
            QTest::qWait(100);
            qInfo() << "[FIX:command-baseline] rich" << rich << "text" << text
                    << "baseline" << input->mapToScene(QPointF(0, input->baselineOffset())).y()
                    << "expected" << baseline << "height" << input->property("contentHeight");
            QCOMPARE(input->mapToScene(QPointF(0, input->baselineOffset())).y(), baseline);
            QCOMPARE(cursor->mapToScene(QPointF()).y(), caretY);
            for (auto *leaf : {input, cursor}) {
                const auto origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
                const auto physical = origin * fixture.window->devicePixelRatio();
                QVERIFY(qAbs(physical.x()-qRound(physical.x())) < 0.01);
                QVERIFY(qAbs(physical.y()-qRound(physical.y())) < 0.01);
                QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
                QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
            }
            QVERIFY(fixture.window->grabWindow().save(QStringLiteral("/tmp/f4-command-%1-%2.png")
                    .arg(rich).arg(text.isEmpty() ? "empty" : "text")));
        }
    }
}

void F4QuickViewSurfaceTests::commandLineFontBaselineCaretAndCompactHeight_data()
{
    QTest::addColumn<QString>("family");
    QTest::newRow("configured-default") << QStringLiteral("Monaco");
    QTest::newRow("configured-consolas") << QStringLiteral("Consolas");
}

void F4QuickViewSurfaceTests::commandLineFontBaselineCaretAndCompactHeight()
{
    QFETCH(QString, family);
    QVariantMap scene = shellScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    const QString text = QStringLiteral("pwd\nladalsdl\nasd");
    QVariantMap command{
        {QStringLiteral("visible"), true},
        {QStringLiteral("multiline"), true},
        {QStringLiteral("wordWrap"), true},
        {QStringLiteral("promptRuns"), QVariantList{QVariantMap{
            {QStringLiteral("text"), QStringLiteral("xs@HC D:\\Code\\f4-zoin>")},
            {QStringLiteral("foreground"), QStringLiteral("#8ae234")}}}},
        {QStringLiteral("text"), text},
        {QStringLiteral("cursorPosition"), text.size()},
        {QStringLiteral("cursorVisible"), true},
    };
    shell.insert(QStringLiteral("commandLine"), command);
    scene.insert(QStringLiteral("shell"), shell);
    QuickViewFixture fixture(scene);
    fixture.engine.rootContext()->setContextProperty(QStringLiteral("f4GuiFontFamily"), family);
    QVERIFY(fixture.window);
    auto *input = fixture.item(QStringLiteral("commandLineInput"));
    auto *cursor = fixture.item(QStringLiteral("commandLineCursor"));
    auto *box = fixture.item(QStringLiteral("commandLineView"));
    auto *presentation = fixture.item(QStringLiteral("commandLinePresentation"));
    QVERIFY(input && cursor && box && presentation);
    QTRY_COMPARE(input->property("cursorPosition").toInt(), text.size());
    QTest::qWait(50);
    auto *quickDocument = qvariant_cast<QQuickTextDocument *>(input->property("textDocument"));
    QVERIFY(quickDocument);
    auto *document = quickDocument->textDocument();
    const auto fragment = document->begin().begin().fragment();
    const QFont actualFont = fragment.charFormat().font().resolve(document->defaultFont());
    const QFont expectedFont = input->property("font").value<QFont>();
    const QRectF caret = input->property("cursorRectangle").toRectF();
    const QPointF caretBottom = input->mapToItem(box, caret.bottomLeft());
    const qreal contentHeight = input->property("contentHeight").toReal();
    qInfo() << "font" << actualFont << "expected" << expectedFont
            << "caret bottom" << caretBottom << "cursor bottom" << cursor->y()+cursor->height()
            << "presentation height" << presentation->height() << "text height" << contentHeight;
    QCOMPARE(actualFont.families(), expectedFont.families());
    const qreal pixel = 1.0 / fixture.window->devicePixelRatio();
    QVERIFY(qAbs(cursor->y()+cursor->height()-caretBottom.y()) <= pixel);
    QVERIFY(presentation->height() <= contentHeight +
            qMax(0.0, fixture.window->property("ch").toReal()
                -contentHeight/input->property("lineCount").toInt()) + pixel + 0.01);
    QList<QQuickItem *> items = box->childItems();
    bool checkedPrompt = false;
    for (qsizetype i=0; i<items.size(); ++i) {
        auto *leaf=items.at(i);
        items.append(leaf->childItems());
        if (leaf->objectName() == QStringLiteral("commandLineInput")
                || leaf->objectName() == QStringLiteral("commandLinePromptRun0")) {
            const QPointF origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
            const QPointF physical = origin / pixel;
            qInfo() << leaf->objectName() << "physical origin" << physical;
            QVERIFY(qAbs(physical.x()-qRound(physical.x())) < 0.01);
            QVERIFY(qAbs(physical.y()-qRound(physical.y())) < 0.01);
            QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
            QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
        }
        if (leaf->objectName() != QStringLiteral("commandLinePromptRun0")) continue;
        const qreal promptBaseline = leaf->mapToItem(box, QPointF(0,leaf->baselineOffset())).y();
        const qreal inputBaseline = input->mapToItem(box, QPointF(0,input->baselineOffset())).y();
        qInfo() << "baselines" << promptBaseline << inputBaseline;
        QVERIFY(qAbs(promptBaseline-inputBaseline) <= pixel + 0.01);
        checkedPrompt = true;
    }
    QVERIFY(checkedPrompt);
    QVERIFY(fixture.window->grabWindow().save(QStringLiteral(".diagnostics/command-line-metrics-175.png")));
}

void F4QuickViewSurfaceTests::commandLinePanelToggleIsImmediate()
{
    QVariantMap scene = shellScene();
    QVariantMap shell = scene.value("shell").toMap();
    QVariantMap command{{"visible",false},{"autoHide",true},{"prompt","> "},{"text","retained"}};
    shell["commandLine"] = command;
    scene["shell"] = shell;
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *box = fixture.item("commandLineView");
    QVERIFY(box);
    auto *panel = fixture.item("filePanel-0");
    QVERIFY(panel);
    auto *terminal = fixture.item("terminalBackdrop");
    QVERIFY(terminal);
    QTest::qWait(180);
    const qreal panelHeight = panel->height();
    for (int cycle=0; cycle<3; ++cycle) {
        command["visible"] = true;
        command["autoHide"] = false;
        shell["commandLine"] = command;
        shell["showPanels"] = false;
        shell["terminalActive"] = true;
        scene["shell"] = shell;
        fixture.shell.setScene(scene);
        QCoreApplication::processEvents();
        QCOMPARE(fixture.window->property("commandLineReveal").toReal(), 1.0);
        QVERIFY(box->height() > 0);
        QVERIFY(terminal->isVisible());
        QCOMPARE(panel->height(), panelHeight);
        if (cycle == 0) {
            for (const auto name : {"commandLinePromptFallback", "commandLineInput"}) {
                const auto *leaf = fixture.item(name);
                QVERIFY2(leaf && leaf->isVisible(), name);
                const auto *content = fixture.window->contentItem();
                const auto physicalOrigin = [&] {
                    return leaf->mapToItem(content, QPointF()) * fixture.window->devicePixelRatio();
                };
                const auto aligned = [&] {
                    const QPointF point = physicalOrigin();
                    return qAbs(point.x() - qRound(point.x())) < 0.01
                        && qAbs(point.y() - qRound(point.y())) < 0.01;
                };
                QTRY_VERIFY2(aligned(), qPrintable(QStringLiteral("%1 at %2,%3")
                    .arg(QLatin1String(name)).arg(physicalOrigin().x()).arg(physicalOrigin().y())));
                const QPointF origin = leaf->mapToItem(content, QPointF());
                QCOMPARE(leaf->mapToItem(content, QPointF(1, 0)) - origin, QPointF(1, 0));
                QCOMPARE(leaf->mapToItem(content, QPointF(0, 1)) - origin, QPointF(0, 1));
            }
            const QString capture = qEnvironmentVariable("F4_ESC_TOGGLE_CAPTURE");
            if (!capture.isEmpty())
                QVERIFY(fixture.window->grabWindow().save(capture));
        }
        QCOMPARE(terminal->mapToItem(fixture.window->contentItem(),
            QPointF(0, terminal->height())).y(),
            box->mapToItem(fixture.window->contentItem(), QPointF()).y());
        command["visible"] = false;
        command["autoHide"] = true;
        shell["commandLine"] = command;
        shell["showPanels"] = true;
        shell["terminalActive"] = false;
        scene["shell"] = shell;
        fixture.shell.setScene(scene);
        QCoreApplication::processEvents();
        QCOMPARE(fixture.window->property("commandLineReveal").toReal(), 0.0);
        QCOMPARE(box->height(), 0.0);
    }
}

void F4QuickViewSurfaceTests::dialogOnlyWorkspaceRetainsCommandLineLayout()
{
    for (bool visible : {false, true}) {
        QVariantMap scene = shellScene();
        QVariantMap shell = scene.value("shell").toMap();
        const QVariantMap command{{"visible", visible}, {"prompt", "> "}, {"text", "retained"}};
        shell["commandLine"] = command;
        scene["shell"] = shell;
        QuickViewFixture fixture(scene);
        QVERIFY(fixture.window);
        auto *box = fixture.item("commandLineView");
        auto *panel = fixture.item("filePanel-0");
        QVERIFY(box);
        QVERIFY(panel);
        QTest::qWait(180);
        const qreal commandHeight = box->height();
        const qreal panelHeight = panel->height();
        scene.remove("shell");
        for (const QString &title : {QStringLiteral("Searching..."), QStringLiteral("Search results")}) {
            scene["dialogs"] = QVariantList{QVariantMap{
                {"id", "find-file"}, {"kind", "dialog"}, {"title", title},
                {"x", 10}, {"y", 5}, {"w", 50}, {"h", 10}, {"children", QVariantList{}}
            }};
            fixture.shell.setScene(scene);
            QTest::qWait(180);
            QCOMPARE(box->height(), commandHeight);
            QCOMPARE(panel->height(), panelHeight);
            QCOMPARE(box->property("commandLine").toMap(), command);
        }
        fixture.shell.setScene(shellScene());
        QTRY_COMPARE(box->height(), 0.0);
    }
}

void F4QuickViewSurfaceTests::commandLineAutoHideRevealsUpward()
{
    QVariantMap scene = shellScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantMap command{
        {QStringLiteral("visible"), false}, {QStringLiteral("autoHide"), true},
        {QStringLiteral("prompt"), QStringLiteral("> ")},
        {QStringLiteral("text"), QStringLiteral("retained command")},
        {QStringLiteral("cursorPosition"), 16},
        {QStringLiteral("cursorVisible"), true}
    };
    shell.insert(QStringLiteral("commandLine"), command);
    scene.insert(QStringLiteral("shell"), shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *box = fixture.item(QStringLiteral("commandLineView"));
    auto *input = fixture.item(QStringLiteral("commandLineInput"));
    QVERIFY(box);
    QVERIFY(input);
    QTRY_COMPARE(box->height(), 0.0);
    QVERIFY(!box->isVisible());
    const qreal bottom = box->y();
    QSignalSpy heights(box, &QQuickItem::heightChanged);
    command.insert(QStringLiteral("visible"), true);
    command.insert(QStringLiteral("ownsNavigation"), true);
    fixture.shell.setCommandLine(command);
    QTest::qWait(220);
    QVERIFY(box->isVisible());
    QVERIFY(box->height() > 0);
    QVERIFY(heights.count() > 2);
    QVERIFY(box->y() < bottom);
    QVERIFY(qAbs(box->y() + box->height() - bottom) < 0.01);
    QCOMPARE(input->property("text").toString(), QStringLiteral("retained command"));
    const qreal dpr = fixture.window->devicePixelRatio();
    QList<QQuickItem *> leaves = box->childItems();
    int checked = 0;
    for (qsizetype i = 0; i < leaves.size(); ++i) {
        auto *leaf = leaves.at(i);
        leaves.append(leaf->childItems());
        if (!leaf->isVisible() || !(leaf->objectName() == QStringLiteral("commandLineInput")
            || leaf->objectName().startsWith(QStringLiteral("commandLinePromptRun"))
            || leaf->objectName() == QStringLiteral("commandLinePromptFallback")
            || leaf->objectName().startsWith(QStringLiteral("commandLineWrapMarker"))))
            continue;
        ++checked;
        const QPointF origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
        const QPointF physical = origin * dpr;
        qInfo() << leaf->objectName() << "physical origin" << physical;
        QVERIFY(qAbs(physical.x() - qRound(physical.x())) < 0.01);
        QVERIFY(qAbs(physical.y() - qRound(physical.y())) < 0.01);
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
    }
    QVERIFY(checked >= 2);
    const auto capture = qEnvironmentVariable("F4_COMMAND_REVEAL_CAPTURE");
    if (!capture.isEmpty())
        QVERIFY(fixture.window->grabWindow().save(capture));
    command.insert(QStringLiteral("visible"), false);
    fixture.shell.setCommandLine(command);
    QTest::qWait(220);
    QCOMPARE(box->height(), 0.0);
    QVERIFY(!box->isVisible());
    QCOMPARE(input->property("text").toString(), QStringLiteral("retained command"));
    // An interrupted transition must settle at the latest focus state.
    command.insert(QStringLiteral("visible"), true);
    fixture.shell.setCommandLine(command);
    QTest::qWait(30);
    command.insert(QStringLiteral("visible"), false);
    fixture.shell.setCommandLine(command);
    QTest::qWait(220);
    QCOMPARE(box->height(), 0.0);
    command.insert(QStringLiteral("autoHide"), false);
    command.insert(QStringLiteral("visible"), true);
    fixture.shell.setCommandLine(command);
    QTRY_VERIFY(box->height() > 0);
}

void F4QuickViewSurfaceTests::commandLineMultilineWrapAndPixelGrid()
{
    QVariantMap scene = shellScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantMap command{
        {QStringLiteral("visible"), true},
        {QStringLiteral("multiline"), true},
        {QStringLiteral("wordWrap"), true},
        {QStringLiteral("prompt"), QStringLiteral("> ")},
        {QStringLiteral("text"), QStringLiteral("app -arg\nsecond line\nthird")},
        {QStringLiteral("cursorPosition"), 27},
        {QStringLiteral("cursorVisible"), true},
    };
    shell.insert(QStringLiteral("commandLine"), command);
    scene.insert(QStringLiteral("shell"), shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *input = fixture.item(QStringLiteral("commandLineInput"));
    auto *box = fixture.item(QStringLiteral("commandLineView"));
    QVERIFY(input);
    QVERIFY(box);
    QTRY_COMPARE(input->property("lineCount").toInt(), 4);
    QTRY_COMPARE(fixture.window->property("commandLineContentHeight").toDouble(),
                 box->property("inputContentHeight").toDouble());
    const qreal threeRowsHeight = box->height();
    command.insert(QStringLiteral("text"), QStringLiteral("app ") + QStringLiteral("-argument ").repeated(150));
    command.insert(QStringLiteral("cursorPosition"), 1504);
    fixture.shell.setCommandLine(command);
    QTRY_VERIFY(input->property("lineCount").toInt() > 3);
    QTRY_VERIFY(box->height() > threeRowsHeight);
    QVERIFY(box->height() < fixture.window->height() * 0.6);
    command.insert(QStringLiteral("text"), QStringLiteral("app -arg\nsecond line\nthird"));
    command.insert(QStringLiteral("cursorPosition"), 26);
    fixture.shell.setCommandLine(command);
    QTRY_COMPARE(input->property("lineCount").toInt(), 4);
    QTest::qWait(50);
    const qreal dpr = fixture.window->devicePixelRatio();
    const auto verifyLeaves = [&]() {
    QList<QQuickItem *> leaves = box->childItems();
    for (qsizetype i = 0; i < leaves.size(); ++i) {
        auto *leaf = leaves.at(i);
        leaves.append(leaf->childItems());
        if (!leaf->isVisible() || !(leaf->objectName() == QStringLiteral("commandLineInput")
            || leaf->objectName().startsWith(QStringLiteral("commandLinePromptRun"))
            || leaf->objectName() == QStringLiteral("commandLinePromptFallback")
            || leaf->objectName().startsWith(QStringLiteral("commandLineWrapMarker"))))
            continue;
        const QPointF origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
        const QPointF physical = origin * dpr;
        qInfo() << leaf->objectName() << "physical origin" << physical;
        QVERIFY(qAbs(physical.x() - qRound(physical.x())) < 0.01);
        QVERIFY(qAbs(physical.y() - qRound(physical.y())) < 0.01);
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
    }
    };
    verifyLeaves();
    command.insert(QStringLiteral("promptRuns"), QVariantList{
        QVariantMap{{QStringLiteral("text"), QStringLiteral("user@host ")},
                    {QStringLiteral("foreground"), QStringLiteral("#8ae234")}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral("D:/work> ")},
                    {QStringLiteral("foreground"), QStringLiteral("#d3d7cf")}}
    });
    fixture.shell.setCommandLine(command);
    QTest::qWait(50);
    verifyLeaves();
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    capture.save(QStringLiteral(".diagnostics/command-line-multiline-175.png"));
    command.insert(QStringLiteral("multiline"), false);
    fixture.shell.setCommandLine(command);
    QTRY_VERIFY(box->height() < threeRowsHeight);
}

void F4QuickViewSurfaceTests::commandLineCursorTracksFirstTextPatch()
{
    QVariantMap scene = shellScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantMap commandLine{
        {QStringLiteral("visible"), true},
        {QStringLiteral("prompt"), QStringLiteral("> ")},
        {QStringLiteral("text"), QString()},
        {QStringLiteral("cursorPosition"), 0},
        {QStringLiteral("cursorShape"), QStringLiteral("underline")},
        {QStringLiteral("cursorVisible"), true},
    };
    shell.insert(QStringLiteral("commandLine"), commandLine);
    scene.insert(QStringLiteral("shell"), shell);

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *input = fixture.item(QStringLiteral("commandLineInput"));
    auto *cursor = fixture.item(QStringLiteral("commandLineCursor"));
    QVERIFY(input);
    QVERIFY(cursor);
    QTRY_COMPARE_WITH_TIMEOUT(input->property("cursorPosition").toInt(), 0,
                              1000);
    const qreal initialCursorX = cursor->x();

    // Production delivers typing as a dedicated command_line patch: the
    // scene does not change, while text and cursorPosition change together.
    commandLine.insert(QStringLiteral("text"), QStringLiteral("a"));
    commandLine.insert(QStringLiteral("cursorPosition"), 1);
    fixture.shell.setCommandLine(commandLine);
    QTRY_COMPARE_WITH_TIMEOUT(input->property("text").toString(),
                              QStringLiteral("a"), 1000);
    QTRY_COMPARE_WITH_TIMEOUT(input->property("cursorPosition").toInt(), 1,
                              1000);
    QTRY_VERIFY_WITH_TIMEOUT(cursor->x() > initialCursorX, 1000);

    commandLine.insert(QStringLiteral("text"), QStringLiteral("ab"));
    commandLine.insert(QStringLiteral("cursorPosition"), 2);
    fixture.shell.setCommandLine(commandLine);
    QTRY_COMPARE_WITH_TIMEOUT(input->property("cursorPosition").toInt(), 2,
                              1000);

    // Cursor-only patches model Left/Right, and subsequent typing must remain
    // synchronized rather than depending on that first navigation gesture.
    commandLine.insert(QStringLiteral("cursorPosition"), 1);
    fixture.shell.setCommandLine(commandLine);
    QTRY_COMPARE_WITH_TIMEOUT(input->property("cursorPosition").toInt(), 1,
                              1000);
    commandLine.insert(QStringLiteral("text"), QStringLiteral("acb"));
    commandLine.insert(QStringLiteral("cursorPosition"), 2);
    fixture.shell.setCommandLine(commandLine);
    QTRY_COMPARE_WITH_TIMEOUT(input->property("cursorPosition").toInt(), 2,
                              1000);
}

void F4QuickViewSurfaceTests::panelCursorBlinkSettlesAndBlockingMenuStopsIt()
{
    QVariantMap scene = shellScene({}, 0);
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    QVariantList panels = shell.value(QStringLiteral("panels")).toList();
    QVariantMap leftPanel = panels.at(0).toMap();
    leftPanel.insert(QStringLiteral("fastFind"), true);
    leftPanel.insert(QStringLiteral("fastFindText"), QStringLiteral("needle"));
    panels[0] = leftPanel;
    shell.insert(QStringLiteral("panels"), panels);
    shell.insert(QStringLiteral("commandLine"), QVariantMap{
        {QStringLiteral("visible"), true},
        {QStringLiteral("prompt"), QStringLiteral("> ")},
        {QStringLiteral("text"), QStringLiteral("find needle")},
        {QStringLiteral("cursorPosition"), 11},
        {QStringLiteral("cursorShape"), QStringLiteral("underline")},
        {QStringLiteral("cursorVisible"), true},
    });
    scene.insert(QStringLiteral("shell"), shell);

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window->isActive(), 3000);
    auto *commandCursor = fixture.item(QStringLiteral("commandLineCursor"));
    auto *fastFindCursor = fixture.item(
        QStringLiteral("panelFastFindCursor-0"));
    QVERIFY(commandCursor);
    QVERIFY(fastFindCursor);
    QTRY_VERIFY_WITH_TIMEOUT(commandCursor->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(fastFindCursor->isVisible(), 3000);
    QVERIFY(commandCursor->setProperty("blinkInterval", 20));
    QVERIFY(fastFindCursor->setProperty("blinkInterval", 20));
    QVERIFY(QMetaObject::invokeMethod(commandCursor, "restartBlink"));
    QVERIFY(QMetaObject::invokeMethod(fastFindCursor, "restartBlink"));
    QTRY_VERIFY_WITH_TIMEOUT(
        commandCursor->property("blinkTimerRunning").toBool(), 500);
    QTRY_VERIFY_WITH_TIMEOUT(
        fastFindCursor->property("blinkTimerRunning").toBool(), 500);
    QTRY_VERIFY_WITH_TIMEOUT(
        !commandCursor->property("blinkTimerRunning").toBool(), 500);
    QTRY_VERIFY_WITH_TIMEOUT(
        !fastFindCursor->property("blinkTimerRunning").toBool(), 500);
    QVERIFY(commandCursor->property("blinkOn").toBool());
    QVERIFY(fastFindCursor->property("blinkOn").toBool());

    QSignalSpy settledFrames(fixture.window, &QQuickWindow::frameSwapped);
    QVERIFY(settledFrames.isValid());
    QElapsedTimer settleDeadline;
    QElapsedTimer quietPeriod;
    settleDeadline.start();
    quietPeriod.start();
    int observedFrames = 0;
    while (quietPeriod.elapsed() < 300 && settleDeadline.elapsed() < 3000) {
        QTest::qWait(10);
        if (settledFrames.size() != observedFrames) {
            observedFrames = settledFrames.size();
            quietPeriod.restart();
        }
    }
    QVERIFY2(quietPeriod.elapsed() >= 300,
             "panel surface never reached frame quiescence");
    settledFrames.clear();
    QTest::qWait(700);
    QCOMPARE(settledFrames.size(), 0);

    auto *grid = fixture.item<TestGrid>(QStringLiteral("vtuiGrid"));
    QVERIFY(grid);
    emit grid->keyboardActivity();
    QTRY_VERIFY_WITH_TIMEOUT(
        commandCursor->property("blinkTimerRunning").toBool(), 500);
    QTRY_VERIFY_WITH_TIMEOUT(
        fastFindCursor->property("blinkTimerRunning").toBool(), 500);

    const QVariantMap menu{
        {QStringLiteral("id"), QStringLiteral("blink-blocking-menu")},
        {QStringLiteral("kind"), QStringLiteral("menu")},
        {QStringLiteral("role"), QStringLiteral("vmenu")},
        {QStringLiteral("x"), 4},
        {QStringLiteral("y"), 4},
        {QStringLiteral("w"), 20},
        {QStringLiteral("h"), 3},
        {QStringLiteral("selected"), 0},
        {QStringLiteral("items"), QVariantList{QVariantMap{
             {QStringLiteral("index"), 0},
             {QStringLiteral("text"), QStringLiteral("Menu item")},
             {QStringLiteral("disabled"), false},
             {QStringLiteral("separator"), false},
         }}},
    };
    fixture.shell.setCommandMenus(QVariantList{menu});
    QTRY_VERIFY_WITH_TIMEOUT(
        !commandCursor->property("blinkTimerRunning").toBool(), 500);
    QTRY_VERIFY_WITH_TIMEOUT(
        !fastFindCursor->property("blinkTimerRunning").toBool(), 500);
    QVERIFY(commandCursor->property("blinkOn").toBool());
    QVERIFY(fastFindCursor->property("blinkOn").toBool());

    fixture.shell.setCommandMenus({});
    QTRY_VERIFY_WITH_TIMEOUT(
        commandCursor->property("blinkTimerRunning").toBool(), 500);
    QTRY_VERIFY_WITH_TIMEOUT(
        fastFindCursor->property("blinkTimerRunning").toBool(), 500);
}

void F4QuickViewSurfaceTests::shortenedPanelsRevealTerminalRows()
{
    auto scene = shellScene({}, 0);
    auto shell = scene.value("shell").toMap();
    auto rows = visualRows(0, 90);
    for (int i = 1; i < rows.size(); i += 2) {
        auto row = rows[i].toMap();
        row.insert("runs", QVariantList{QVariantMap{{"text", row.value("text")}, {"foreground", "#80c0ff"}}});
        rows[i] = row;
    }
    shell.insert("terminal", QVariantMap{
        {"id", "terminal-shortened"}, {"kind", "terminal"}, {"scrollUnit", "rows"},
        {"windowRows", rows}, {"windowStart", 0}, {"windowEnd", 90},
        {"viewportStart", 30}, {"viewportSpan", 24}, {"viewportRow", 30},
        {"viewportRows", 24}, {"contentExtent", 90},
        {"contentExtentKnown", true}, {"windowGeneration", 1},
    });
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene, true);
    QVERIFY(fixture.window);
    auto *left = fixture.item("filePanel-0");
    auto *right = fixture.item("filePanel-1");
    auto *backdrop = fixture.item("terminalBackdrop");
    QVERIFY(left && right && backdrop);
    const qreal fullHeight = left->height();
    shell.insert("panelLayout", QVariantMap{
        {"columns", 100}, {"splitColumn", 50},
        {"leftBottomInsetRows", 2}, {"rightBottomInsetRows", 4},
    });
    scene.insert("shell", shell);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(left->height() < fullHeight);
    QVERIFY(right->height() < left->height());
    QVERIFY(backdrop->isVisible());
    QVERIFY(fixture.item("terminalDocumentSurface"));
    const qreal dpr = fixture.window->devicePixelRatio();
    for (auto *panel : {left, right}) {
        const QPointF bottom = panel->mapToItem(fixture.window->contentItem(), QPointF(0, panel->height()));
        QVERIFY(qAbs(bottom.y()*dpr - qRound64(bottom.y()*dpr)) < .001);
        auto *footer = fixture.item(panel == left ? "panelStatus-0" : "panelStatus-1");
        QVERIFY(footer);
        QList<QQuickItem *> pending{footer};
        int leaves = 0;
        while (!pending.isEmpty()) {
            auto *item = pending.takeLast();
            pending.append(item->childItems());
            if (!QByteArray(item->metaObject()->className()).startsWith("QQuickText")) continue;
            const QPointF origin = item->mapToItem(fixture.window->contentItem(), QPointF());
            qInfo() << item->objectName() << origin*dpr;
            QVERIFY(!item->objectName().isEmpty());
            QVERIFY(qAbs(origin.x()*dpr - qRound64(origin.x()*dpr)) < .001);
            QVERIFY(qAbs(origin.y()*dpr - qRound64(origin.y()*dpr)) < .001);
            QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
            QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
            ++leaves;
        }
        QVERIFY(leaves > 0);
    }
    auto *terminal = fixture.item("terminalDocumentSurface");
    QCOMPARE(terminal->height(), fixture.item("terminalExposedLeft")->height());
    QCOMPARE(fixture.item("terminalDocumentSurfaceRight")->height(), fixture.item("terminalExposedRight")->height());
    QCOMPARE(terminal->mapToItem(fixture.window->contentItem(), QPointF()).y(),
             fixture.item("terminalExposedLeft")->mapToItem(fixture.window->contentItem(), QPointF()).y());
    QTRY_COMPARE(terminal->property("reportedViewportRows").toInt(), 4);
    for (auto *surface : {terminal, fixture.item("terminalDocumentSurfaceRight")}) {
        auto *bar = surface->findChild<QQuickItem *>("documentScrollBar");
        QVERIFY(bar);
        const auto top = bar->mapToItem(surface, QPointF()).y();
        QVERIFY(top >= -.001);
        QVERIFY(top + bar->height() <= surface->height() + .001);
    }
    auto terminalLeaves = [&]() {
        QList<QQuickItem *> result;
        QList<QQuickItem *> pending{terminal, fixture.item("terminalDocumentSurfaceRight")};
        while (!pending.isEmpty()) {
            auto *leaf = pending.takeLast();
            pending.append(leaf->childItems());
            if ((leaf->objectName() == "documentPlainText" || leaf->objectName() == "documentRunText") && leaf->isVisible()
                && !leaf->property("text").toString().isEmpty()) result.append(leaf);
        }
        return result;
    };
    QTRY_VERIFY(!terminalLeaves().isEmpty());
    for (auto *leaf : terminalLeaves()) {
        const auto origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
        qInfo() << "terminal leaf" << origin*dpr;
        QVERIFY(qAbs(origin.x()*dpr - qRound64(origin.x()*dpr)) < .001);
        QVERIFY(qAbs(origin.y()*dpr - qRound64(origin.y()*dpr)) < .001);
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
    }
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    capture.save("D:/Code/f4-zoin/.diagnostics/shortened-panels-175.png");
    shell.insert("wide", true);
    shell.insert("widePanel", 1);
    scene.insert("shell", shell);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!left->isVisible());
    QVERIFY(backdrop->isVisible());
    shell.insert("panelLayout", QVariantMap{{"leftBottomInsetRows", 0}, {"rightBottomInsetRows", 0}});
    scene.insert("shell", shell);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!backdrop->isVisible());
    QCOMPARE(right->height(), fullHeight);
    shell.insert("wide", false);
    shell.insert("panelLayout", QVariantMap{{"leftBottomInsetRows", 2}, {"rightBottomInsetRows", 4}});
    shell.insert("infoPanels", QVariantList{QVariantMap{{"side", 0}, {"title", "Information"}, {"bottomHint", "Bytes"}}});
    auto preview = quickView(1, true, "shortened-preview", 0, 0, 1);
    preview.insert("bottomHint", "Quick View");
    shell.insert("quickViews", QVariantList{preview});
    scene.insert("shell", shell);
    fixture.shell.setScene(scene);
    for (const auto &name : {"infoPanelFooterText-0", "quickViewFooterText-1"}) {
        QQuickItem *leaf = nullptr;
        QTRY_VERIFY((leaf = fixture.item(name)) != nullptr && leaf->isVisible());
        QTest::qWait(100);
        const auto origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
        qInfo() << name << origin*dpr;
        QVERIFY(qAbs(origin.x()*dpr-qRound64(origin.x()*dpr)) < .001);
        QVERIFY(qAbs(origin.y()*dpr-qRound64(origin.y()*dpr)) < .001);
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
    }
    fixture.window->grabWindow().save("D:/Code/f4-zoin/.diagnostics/shortened-alternate-panels-175.png");
}

void F4QuickViewSurfaceTests::infoPanelUsageMeters()
{
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    QVariantList rows;
    for (const auto percent : {0, 50, 100}) {
        rows.append(QVariantMap{{"kind", "usage"}, {"label", "Space"},
            {"percent", percent}, {"totalText", "Total: 100 GiB"},
            {"usedText", "Used: 50 GiB"}, {"freeText", "Free: 50 GiB"}});
    }
    rows.append(QVariantMap{{"kind", "section"}, {"label", "Filesystem"}});
    rows.append(QVariantMap{{"kind", "row"}, {"label", "Mount"}, {"value", "/Volumes/Example"}});
    shell.insert("infoPanels", QVariantList{QVariantMap{{"side", 0},
        {"title", "Information"}, {"rows", rows}}});
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    for (int i = 0; i < 3; ++i) {
        QQuickItem *bar = nullptr;
        QTRY_VERIFY((bar = visualItemWithObjectName(fixture.window->contentItem(),
            QString("infoUsageBar-0-%1").arg(i))) != nullptr);
        QTRY_VERIFY(bar->isVisible() && bar->width() > 0 && bar->height() > 0);
        QCOMPARE(bar->property("value").toInt(), i * 50);
    }
    const qreal dpr = fixture.window->devicePixelRatio();
    QCOMPARE(dpr, 1.75);
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    const auto capturePath = qEnvironmentVariable("F4_INFO_PANEL_CAPTURE");
    if (!capturePath.isEmpty())
        QVERIFY(capture.save(capturePath));
    for (const auto &name : {"infoPanelUsageLabel-0-1", "infoPanelTotal-0-1",
                             "infoPanelPercent-0-1", "infoPanelUsed-0-1", "infoPanelFree-0-1",
                             "infoPanelSection-0-3", "infoPanelLabel-0-4", "infoPanelValue-0-4"}) {
        auto *leaf = visualItemWithObjectName(fixture.window->contentItem(), QString::fromLatin1(name));
        QVERIFY(leaf && leaf->isVisible());
        const auto origin = leaf->mapToScene(QPointF());
        for (qreal physical : {origin.x() * dpr, origin.y() * dpr}) {
            QVERIFY2(qAbs(physical - qRound64(physical)) < 0.001,
                     qPrintable(QString("%1: %2 physical pixels").arg(name).arg(physical)));
        }
        QCOMPARE(leaf->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    }
}

void F4QuickViewSurfaceTests::infoPanelKeepsScrollOnRefresh()
{
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    QVariantList rows;
    for (int index = 0; index < 60; ++index) {
        rows.append(QVariantMap{{"kind", "row"}, {"label", QString::number(index)},
                               {"value", "Initial value"}});
    }
    const auto setRows = [&] {
        shell.insert("infoPanels", QVariantList{QVariantMap{{"side", 0},
            {"title", "Information"}, {"rows", rows}}});
        scene.insert("shell", shell);
    };
    setRows();
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    QVERIFY(QTest::qWaitForWindowExposed(fixture.window));
    const qreal dpr = fixture.window->devicePixelRatio();
    QCOMPARE(dpr, 1.75);
    auto *list = fixture.item("infoPanelRows-0");
    QVERIFY(list);
    QTRY_VERIFY(list->property("contentHeight").toReal() > list->height());
    const auto point = list->mapToScene(QPointF(list->width() / 2, list->height() / 2));
    QTest::wheelEvent(fixture.window, point, QPoint(0, -480), QPoint());
    QTRY_VERIFY(list->property("contentY").toReal() > 0);
    QTRY_VERIFY(!list->property("moving").toBool());
    const qreal offset = list->property("contentY").toReal();

    auto updated = rows.at(15).toMap();
    updated.insert("value", "Updated value");
    rows[15] = updated;
    setRows();
    fixture.shell.setScene(scene);
    QTRY_COMPARE(list->property("contentY").toReal(), offset);
    auto *value = visualItemWithObjectName(fixture.window->contentItem(),
                                          "infoPanelValue-0-15");
    QVERIFY(value);
    QCOMPARE(value->property("text").toString(), QStringLiteral("Updated value"));

    rows.append(rows.last());
    setRows();
    fixture.shell.setScene(scene);
    QTRY_COMPARE(list->property("count").toInt(), 61);
    QCOMPARE(list->property("contentY").toReal(), offset);

    auto *bar = fixture.item("infoPanelScrollBar-0");
    auto *handle = fixture.item("infoPanelScrollBar-0Handle");
    QVERIFY(bar && handle);
    QTRY_VERIFY(bar->isVisible() && bar->property("position").toReal() > 0);
    QCOMPARE(bar->width() * dpr, 28.0);
    for (auto *item : {bar, handle}) {
        const auto aligned = [item, dpr] {
            const QPointF origin = item->mapToScene(QPointF()) * dpr;
            const QPointF end = item->mapToScene(QPointF(item->width(), item->height())) * dpr;
            for (qreal coordinate : {origin.x(), origin.y(), end.x(), end.y()}) {
                if (qAbs(coordinate - qRound64(coordinate)) >= 0.001)
                    return false;
            }
            return true;
        };
        QTRY_VERIFY(aligned());
    }
    QVERIFY(bar->mapToScene(QPointF()).x() >= list->mapToScene(QPointF(list->width(), 0)).x() - 0.5 / dpr);
    const QPointF handleCenter = handle->mapToScene(QPointF(handle->width() / 2, handle->height() / 2));
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    const QSizeF captureScale(qreal(capture.width()) / fixture.window->width(),
                              qreal(capture.height()) / fixture.window->height());
    const QPoint handlePixel(qRound(handleCenter.x() * captureScale.width()),
                             qRound(handleCenter.y() * captureScale.height()));
    QCOMPARE(capture.pixelColor(handlePixel),
             handle->property("color").value<QColor>());

    const QPoint dragStart = handleCenter.toPoint();
    const QPoint dragEnd = dragStart + QPoint(0, 50);
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, dragStart);
    QVERIFY(bar->property("pressed").toBool());
    QTest::mouseMove(fixture.window, dragEnd);
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, dragEnd);
    QTRY_VERIFY(list->property("contentY").toReal() > offset);

    rows = rows.mid(0, 2);
    setRows();
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!bar->isVisible());
    QTRY_COMPARE(list->property("contentY").toReal(), list->property("originY").toReal());
}

void F4QuickViewSurfaceTests::widePanelDoesNotRevealTerminalBackdrop()
{
    QVariantMap scene = shellScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    shell.insert(QStringLiteral("wide"), true);
    shell.insert(QStringLiteral("widePanel"), 1);
    shell.insert(QStringLiteral("terminal"), QVariantMap{
        {QStringLiteral("rows"), QVariantList{QVariantMap{
             {QStringLiteral("index"), 0},
             {QStringLiteral("text"), QStringLiteral("must stay covered")},
         }}},
    });
    scene.insert(QStringLiteral("shell"), shell);

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *backdrop = fixture.item(QStringLiteral("terminalBackdrop"));
    auto *widePanel = fixture.item(QStringLiteral("filePanel-1"));
    auto *passivePanel = fixture.item(QStringLiteral("filePanel-0"));
    QVERIFY(backdrop);
    QVERIFY(widePanel);
    QVERIFY(passivePanel);
    QTRY_VERIFY_WITH_TIMEOUT(widePanel->isVisible(), 3000);
    QVERIFY(!passivePanel->isVisible());
    QVERIFY(!backdrop->isVisible());
    QCOMPARE(widePanel->x(), 0.0);
    QCOMPARE(widePanel->width(), fixture.window->width());

    shell.insert(QStringLiteral("wide"), false);
    shell.remove(QStringLiteral("widePanel"));
    scene.insert(QStringLiteral("shell"), shell);
    fixture.shell.setScene(scene);
    QTRY_VERIFY_WITH_TIMEOUT(passivePanel->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(widePanel->width() < fixture.window->width(), 3000);
}

void F4QuickViewSurfaceTests::terminalCommandSeparatorAndSettingStayOnPhysicalPixelGrid()
{
    auto scene = shellScene();
    auto shell = scene["shell"].toMap();
    shell["terminalActive"] = true;
    shell["showPanels"] = false;
    shell["terminal"] = QVariantMap{
        {"id", "terminal-divider"}, {"kind", "terminal"}, {"scrollUnit", "rows"},
        {"followTail", true}, {"windowStart", 0}, {"windowEnd", 3},
        {"viewportStart", 0}, {"viewportSpan", 3}, {"contentExtent", 3},
        {"windowGeneration", 1}, {"windowRows", QVariantList{
            QVariantMap{{"visualRow", 0}, {"text", "first output"}},
            QVariantMap{{"visualRow", 1}, {"commandSeparator", "center"}},
            QVariantMap{{"visualRow", 2}, {"text", "second output"}},
        }},
    };
    scene["shell"] = shell;
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    auto *root = fixture.window->contentItem();
    auto *surface = fixture.item("terminalDocumentSurface");
    QVERIFY(surface);
    const auto findLine = [&] { return visualItemWithObjectName(surface, "terminalCommandSeparator"); };
    QTRY_VERIFY(findLine() && findLine()->isVisible());
    auto *line = findLine();
    const auto aligned = [](QQuickItem *leaf, QQuickItem *reference, qreal scale) {
        const auto origin = leaf->mapToItem(reference, QPointF());
        const auto physical = origin * scale;
        return qAbs(physical.x() - qRound64(physical.x())) < .001
            && qAbs(physical.y() - qRound64(physical.y())) < .001
            && leaf->mapToItem(reference, QPointF(1, 0)) - origin == QPointF(1, 0)
            && leaf->mapToItem(reference, QPointF(0, 1)) - origin == QPointF(0, 1);
    };
    QVERIFY(aligned(line, root, dpr));
    QCOMPARE(line->height() * dpr, 1.0);
    const QImage rendered = fixture.window->grabWindow();
    QVERIFY(!rendered.isNull());
    const auto middle = line->mapToItem(root, QPointF(line->width()/2, 0)) * dpr;
    const QPoint pixel = middle.toPoint();
    QVERIFY(rendered.valid(pixel));
    const auto ink = line->property("color").value<QColor>();
    QVERIFY(rendered.pixelColor(pixel) == ink || rendered.pixelColor(pixel + QPoint(0, 1)) == ink);
    const auto background = rendered.pixelColor(pixel - QPoint(0, 2));
    QVERIFY(background != ink);
    QCOMPARE(rendered.pixelColor(pixel + QPoint(0, 2)), background);
    QTemporaryDir captures;
    QVERIFY(captures.isValid());
    QVERIFY(rendered.save(pixelCapturePath(&captures, "terminal-command-separator-175.png")));

    auto *settings = fixture.guiSettingsWindow();
    QVERIFY(settings);
    settings->resize(760, 2000);
    settings->show();
    auto *settingsRoot = settings->contentItem();
    const QString prefix = "themeTerminalCommandSeparators";
    for (const QString &suffix : {"Title", "Description", "CheckBoxText", "CheckMark"}) {
        auto *leaf = visualItemWithObjectName(settingsRoot, prefix + suffix);
        QVERIFY2(leaf, qPrintable(suffix));
        QTRY_VERIFY2(aligned(leaf, settingsRoot, settings->devicePixelRatio()), qPrintable(suffix));
    }
    QVERIFY(settings->grabWindow().save(pixelCapturePath(&captures, "terminal-separator-setting-175.png")));
    auto *checkBox = visualItemWithObjectName(settingsRoot, prefix + "CheckBox");
    QVERIFY(checkBox);
    QVERIFY(checkBox->property("checked").toBool());
    auto *option = visualItemWithObjectName(settingsRoot, prefix + "Panel");
    QVERIFY(QMetaObject::invokeMethod(option, "toggled", Q_ARG(bool, false)));
    QTRY_VERIFY(!findLine() || !findLine()->isVisible());
    auto *page = visualItemWithObjectName(settingsRoot, "guiSettingsPage");
    QVERIFY(QMetaObject::invokeMethod(page, "applyDraft"));
    QCOMPARE(fixture.themePersistence.theme().value("showTerminalCommandSeparators").toBool(), false);
    fixture.window->setProperty("showTerminalCommandSeparators", true);
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
    QTRY_VERIFY(!fixture.window->property("showTerminalCommandSeparators").toBool());
}

void F4QuickViewSurfaceTests::shortTerminalHistoryStaysAtBottom()
{
    auto scene = shellScene();
    auto shell = scene["shell"].toMap();
    shell["terminalActive"] = true;
    shell["showPanels"] = false;
    auto term = QVariantMap{
        {"id", "terminal-short-history"}, {"kind", "terminal"},
        {"scrollUnit", "rows"}, {"scrollAction", "terminal.scroll"},
        {"followTail", true}, {"selectionEnabled", true},
        {"cursorVisible", false}, {"windowStart", 0}, {"windowEnd", 3},
        {"viewportStart", 0}, {"viewportSpan", 3}, {"viewportRows", 24},
        {"contentExtent", 3}, {"contentStart", 0}, {"windowGeneration", 1},
    };
    QVariantList rows;
    for (int row = 0; row < 3; ++row) {
        rows.append(QVariantMap{{"visualRow", row}, {"runs", QVariantList{
            QVariantMap{{"text", "history "}, {"foreground", "#3399ff"}},
            QVariantMap{{"text", QString::number(row)}, {"foreground", "#dddddd"}},
        }}});
    }
    term["windowRows"] = rows;
    shell["terminal"] = term;
    scene["shell"] = shell;
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    fixture.window->resize(1400, 700);
    auto *surface = fixture.item("terminalDocumentSurface");
    QVERIFY(surface);
    QTRY_VERIFY(surface->property("windowInitialized").toBool());
    auto *list = visualItemWithObjectName(surface, "documentList");
    QVERIFY(list);
    const qreal dpr = fixture.window->devicePixelRatio();
    for (int step = 0; step < 3; ++step) {
        const QSize size = step == 0 ? QSize(1400, 700) : QSize(1100, 563);
        if (step == 2) {
            rows.append(rows[0]);
            auto next = rows[0].toMap();
            next["visualRow"] = 3;
            rows[3] = next;
            next["visualRow"] = 4;
            rows.append(next);
            term["windowRows"] = rows;
            term["windowEnd"] = 5;
            term["viewportSpan"] = 5;
            term["contentExtent"] = 5;
            term["windowGeneration"] = 2;
            shell["terminal"] = term;
            scene["shell"] = shell;
            fixture.shell.setScene(scene);
        }
        fixture.window->resize(size);
        QTest::qWait(300);
        qreal lastBottom = -1;
        int leaves = 0;
        const auto inspect = [&](auto &&self, QQuickItem *item) -> void {
            if (item->objectName() == "documentRowDelegate" && item->property("loaded").toBool())
                lastBottom = std::max(lastBottom, item->mapToItem(list, QPointF(0, item->height())).y());
            if (item->objectName() == "documentRunText" && item->isVisible()
                && !item->property("text").toString().isEmpty()) {
                ++leaves;
                const auto origin = item->mapToScene(QPointF());
                QVERIFY(qAbs(origin.x()*dpr - qRound64(origin.x()*dpr)) < .001);
                QVERIFY(qAbs(origin.y()*dpr - qRound64(origin.y()*dpr)) < .001);
                QCOMPARE(item->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
                QCOMPARE(item->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
            }
            for (auto *child : item->childItems()) self(self, child);
        };
        inspect(inspect, list);
        QCOMPARE(leaves, 2*rows.size());
        QVERIFY2(qAbs(lastBottom-list->height()) <= 1/dpr,
            qPrintable(QString("history bottom=%1 viewport height=%2").arg(lastBottom).arg(list->height())));
        QVERIFY(!visualItemWithObjectName(surface, "editorCursor")->isVisible());
    }
    QTemporaryDir captures;
    QVERIFY(captures.isValid());
    QVERIFY(fixture.window->grabWindow().save(pixelCapturePath(&captures, "terminal-short-history.png")));
}

void F4QuickViewSurfaceTests::terminalHistorySearchShortcutAndMatch()
{
    auto scene = shellScene();
    auto shell = scene["shell"].toMap();
    shell["showPanels"] = false;
    shell["terminalActive"] = true;
    QVariantMap terminal{
        {"id", "terminal-search"}, {"kind", "terminal"}, {"scrollUnit", "rows"},
        {"scrollAction", "terminal.scroll"}, {"followTail", true},
        {"windowStart", 150}, {"windowEnd", 250}, {"viewportStart", 220},
        {"viewportSpan", 30}, {"viewportRows", 30}, {"contentExtent", 250},
        {"windowRows", visualRows(150, 100)}, {"windowGeneration", 1},
    };
    shell["terminal"] = terminal;
    scene["shell"] = shell;
    QuickViewFixture fixture(scene, true, true);
    auto *surface = fixture.item("terminalDocumentSurface");
    QVERIFY(surface);
    QTRY_VERIFY(surface->property("windowInitialized").toBool());
    QTRY_VERIFY(fixture.window->isActive());
#if defined(Q_OS_MACOS)
    constexpr auto modifiers = Qt::MetaModifier;
#else
    constexpr auto modifiers = Qt::ControlModifier;
#endif
    const auto sent = [&](const QString &name, bool reverse) {
        return std::any_of(fixture.shell.actions.cbegin(), fixture.shell.actions.cend(),
            [&](const QVariantMap &action) {
                return action.value("action").toString() == name
                    && action.value("target").toString() == "terminal-search"
                    && action.value("reverse").toBool() == reverse;
            });
    };
    QTest::keyClick(fixture.window, Qt::Key_F, modifiers);
    QTRY_VERIFY(sent("terminal.search", false));

    terminal["followTail"] = false;
    terminal["windowStart"] = 0;
    terminal["windowEnd"] = 90;
    terminal["viewportStart"] = 10;
    terminal["windowRows"] = visualRows(0, 90);
    terminal["searchMatch"] = QVariantMap{{"sequence", 1}, {"startRow", 20},
        {"endRow", 20}, {"startColumn", 1}, {"endColumn", 5}};
    shell["terminal"] = terminal;
    scene["shell"] = shell;
    fixture.shell.setScene(scene);
    auto *list = surface->findChild<QQuickItem *>("documentList");
    QVERIFY(list);
    QTRY_VERIFY(qAbs(topVisualRow(surface, list) - 10) < .1);
    QVERIFY(!surface->property("terminalFollowTailIntent").toBool());

    QQuickItem *highlight = nullptr;
    QTRY_VERIFY((highlight = visualItemWithObjectName(surface, "terminalSearchMatch")) != nullptr);
    const auto origin = [&] { return highlight->mapToItem(fixture.window->contentItem(), QPointF()); };
    const qreal dpr = fixture.window->devicePixelRatio();
    const auto aligned = [dpr](qreal value) {
        return qAbs(value * dpr - qRound64(value * dpr)) < .005;
    };
    QTRY_VERIFY(aligned(origin().x()) && aligned(origin().y()) && aligned(highlight->width()));
    QCOMPARE(highlight->mapToItem(fixture.window->contentItem(), QPointF(1, 0)) - origin(), QPointF(1, 0));
    QCOMPARE(highlight->mapToItem(fixture.window->contentItem(), QPointF(0, 1)) - origin(), QPointF(0, 1));
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    const QPoint sample = ((origin() + QPointF(highlight->width() / 2, 2)) * dpr).toPoint();
    QVERIFY(capture.rect().contains(sample));
    QVERIFY(capture.pixelColor(sample) != capture.pixelColor(QPoint(sample.x() + qCeil(highlight->width() * dpr), sample.y())));

    QTest::keyClick(fixture.window, Qt::Key_G, modifiers);
    QTRY_VERIFY(sent("terminal.searchAgain", false));
    QTest::keyClick(fixture.window, Qt::Key_G, modifiers | Qt::ShiftModifier);
    QTRY_VERIFY(sent("terminal.searchAgain", true));

    fixture.shell.actions.clear();
    terminal["altScreen"] = true;
    shell["terminal"] = terminal;
    scene["shell"] = shell;
    fixture.shell.setScene(scene);
    QTRY_VERIFY(surface->property("frame").toMap().value("altScreen").toBool());
    QTest::keyClick(fixture.window, Qt::Key_F, modifiers);
    QVERIFY(!sent("terminal.search", false));
}

void F4QuickViewSurfaceTests::terminalHistoryKeyboardShortcuts()
{
    auto scene = shellScene();
    auto shell = scene["shell"].toMap();
    shell["showPanels"] = false;
    shell["showLeftPanel"] = false;
    shell["showRightPanel"] = false;
    shell["terminalActive"] = true;
    shell["commandLine"] = QVariantMap{{"visible", true}, {"prompt", "> "}};
    const int count = 120;
    const int contentStart = 3;
    shell["terminal"] = QVariantMap{
        {"id", "terminal-keyboard-history"}, {"kind", "terminal"},
        {"scrollUnit", "rows"}, {"scrollAction", "terminal.scroll"},
        {"followTail", true}, {"windowStart", 0}, {"windowEnd", count},
        {"viewportStart", 94}, {"viewportSpan", 26}, {"viewportRows", 26},
        {"contentStart", contentStart}, {"contentExtent", count}, {"windowGeneration", 1},
        {"windowRows", visualRows(0, count)},
    };
    scene["shell"] = shell;
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    auto *surface = fixture.item("terminalDocumentSurface");
    QVERIFY(surface);
    auto *list = surface->findChild<QQuickItem *>("documentList");
    QVERIFY(list);
    QTRY_VERIFY(surface->property("windowInitialized").toBool());
    QTRY_VERIFY(fixture.window->isActive());
    const auto extent = [&] {
        QVariant state;
        QMetaObject::invokeMethod(surface, "topState", Q_RETURN_ARG(QVariant, state));
        return state.toMap().value("extent").toReal();
    };
    const auto followsTail = [&] { return surface->property("terminalFollowTailIntent").toBool(); };
    const qreal rowHeight = surface->property("rowHeight").toReal();
    QVERIFY(rowHeight > 0);
    const qreal tail = extent();
    const int page = qFloor(list->height() / rowHeight + .000001);
#if defined(Q_OS_MACOS)
    constexpr auto modifiers = Qt::MetaModifier | Qt::AltModifier;
#else
    constexpr auto modifiers = Qt::ControlModifier | Qt::AltModifier;
#endif
    const auto press = [&](Qt::Key key) { QTest::keyClick(fixture.window, key, modifiers); };
    const auto near = [&](qreal expected) { return qAbs(extent() - expected) < .1; };

    press(Qt::Key_Up);
    QTRY_VERIFY(near(tail - 1));
    QVERIFY(!followsTail());
    press(Qt::Key_Up);
    QTRY_VERIFY(near(tail - 2));
    press(Qt::Key_Down);
    QTRY_VERIFY(near(tail - 1));
    press(Qt::Key_PageUp);
    QTRY_VERIFY(near(tail - 1 - page));
    press(Qt::Key_PageDown);
    QTRY_VERIFY(near(tail - 1));
    press(Qt::Key_Home);
    QTRY_VERIFY(near(contentStart));
    press(Qt::Key_Up);
    QVERIFY(near(contentStart));
    press(Qt::Key_End);
    QTRY_VERIFY(near(tail));
    QVERIFY(followsTail());

    shell["showPanels"] = true;
    shell["showLeftPanel"] = true;
    shell["showRightPanel"] = true;
    shell["terminalActive"] = false;
    scene["shell"] = shell;
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!surface->isVisible());
    press(Qt::Key_Home);
    QVERIFY(followsTail());
}

void F4QuickViewSurfaceTests::terminalTailAndLoadedScrollBarDrag()
{
    auto scene = shellScene();
    auto shell = scene["shell"].toMap();
    const int count = 100;
    auto rows = visualRows(0, count);
    for (int index = 1; index < rows.size(); index += 2) {
        auto row = rows[index].toMap();
        row["runs"] = QVariantList{QVariantMap{
            {"text", row.take("text")}, {"foreground", "#cccccc"}}};
        rows[index] = row;
    }
    const QVariantMap terminal{
        {"id", "terminal-scroll"}, {"kind", "terminal"},
        {"scrollUnit", "rows"}, {"scrollAction", "terminal.scroll"},
        {"followTail", true}, {"windowStart", 0}, {"windowEnd", count},
        {"viewportStart", 74}, {"viewportSpan", 26}, {"viewportRows", 26},
        {"contentExtent", count}, {"windowGeneration", 1},
        {"windowRows", rows},
    };
    shell["terminal"] = terminal;
    const auto setPanels = [&](bool shown) {
        shell["showPanels"] = shown;
        shell["showLeftPanel"] = shown;
        shell["showRightPanel"] = shown;
        shell["terminalActive"] = !shown;
        shell["commandLine"] = QVariantMap{
            {"visible", !shown}, {"autoHide", shown}, {"prompt", "> "}};
        scene["shell"] = shell;
    };
    setPanels(false);
    QuickViewFixture fixture(scene, true, true);
    auto *surface = fixture.item("terminalDocumentSurface");
    QVERIFY(surface);
    auto *list = surface->findChild<QQuickItem *>("documentList");
    auto *bar = surface->findChild<QQuickItem *>("documentScrollBar");
    QVERIFY(list && bar);
    const auto contentY = [&] { return list->property("contentY").toReal(); };
    const auto atBottom = [&] {
        return qAbs(bar->property("position").toReal()
                    + bar->property("size").toReal() - 1) < .0001;
    };
    QTRY_VERIFY(surface->property("windowInitialized").toBool());
    QTRY_VERIFY(atBottom());
    const qreal tailY = contentY();
    setPanels(true);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!surface->isVisible());
    setPanels(false);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(surface->isVisible());
    QTest::qWait(100);
    QVERIFY2(atBottom(), qPrintable(QString("tail before %1, after %2")
                                     .arg(tailY).arg(contentY())));
    const qreal dpr = fixture.window->devicePixelRatio();
    QVERIFY2(qAbs(contentY() - tailY) <= 1 / dpr,
             qPrintable(QString("physical contentY before %1, after %2")
                        .arg(tailY*dpr).arg(contentY()*dpr)));
    qreal lastRowBottom = -1;
    int visibleTextLeaves = 0;
    const auto inspect = [&](auto &&self, QQuickItem *item) -> void {
        if (item->objectName() == "documentRowDelegate"
            && item->property("loaded").toBool()) {
            lastRowBottom = std::max(lastRowBottom,
                item->mapToItem(list, QPointF(0, item->height())).y());
        }
        const auto name = item->objectName();
        if ((name == "documentRunText" || name == "documentPlainText")
            && item->isVisible() && !item->property("text").toString().isEmpty()) {
            const auto origin = item->mapToItem(fixture.window->contentItem(), QPointF());
            const qreal localY = item->mapToItem(list, QPointF()).y();
            if (localY >= 0 && localY + item->height() <= list->height()) {
                ++visibleTextLeaves;
                const QPointF physical = origin*dpr;
                QVERIFY(qAbs(physical.x() - qRound64(physical.x())) < .001);
                QVERIFY(qAbs(physical.y() - qRound64(physical.y())) < .001);
                QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(1, 0))
                         - origin, QPointF(1, 0));
                QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(0, 1))
                         - origin, QPointF(0, 1));
            }
        }
        for (auto *child : item->childItems())
            self(self, child);
    };
    inspect(inspect, list);
    QVERIFY(visibleTextLeaves > 0);
    QVERIFY(qAbs(lastRowBottom - list->height()) <= 1 / dpr);
    QTemporaryDir captures;
    QVERIFY(captures.isValid());
    QVERIFY(fixture.window->grabWindow().save(pixelCapturePath(&captures, "terminal-tail-175.png")));

    auto *handle = fixture.item("documentScrollBarHandle");
    QVERIFY(handle && handle->isVisible());
    const QPoint start = handle->mapToScene(QPointF(handle->width()/2,
                                                   handle->height()/2)).toPoint();
    const QPoint end = start - QPoint(0, qRound(bar->height() / 4));
    fixture.shell.actions.clear();
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, start);
    QVERIFY(bar->property("pressed").toBool());
    QTest::mouseMove(fixture.window, end);
    QVERIFY2(contentY() < tailY - list->height() / 3,
             "Rows already in Qt must move in the mouse event, without a Go reply");
    const auto scrollRequests = [&] {
        return std::count_if(fixture.shell.actions.cbegin(), fixture.shell.actions.cend(),
                             [](const auto &action) {
            return action.value("action").toString() == "terminal.scroll";
        });
    };
    QTest::qWait(50);
    QCOMPARE(scrollRequests(), 0);
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, end);
    QTRY_COMPARE(scrollRequests(), 1);
    const qreal historyY = contentY();

    setPanels(true);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!surface->isVisible());
    setPanels(false);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(surface->isVisible());
    QTest::qWait(100);
    QVERIFY(qAbs(contentY() - historyY) <= 1 / fixture.window->devicePixelRatio());
}

void F4QuickViewSurfaceTests::terminalWheelKeepsItsDestinationAcrossReplies()
{
    auto scene = shellScene();
    auto shell = scene["shell"].toMap();
    shell["showPanels"] = false;
    shell["terminalActive"] = true;
    QVariantMap terminal{
        {"id", "terminal-wheel"}, {"kind", "terminal"},
        {"scrollUnit", "rows"}, {"scrollAction", "terminal.scroll"},
        {"followTail", true}, {"windowStart", 0}, {"windowEnd", 120},
        {"viewportStart", 80}, {"viewportSpan", 40}, {"viewportRows", 40},
        {"contentExtent", 120}, {"windowGeneration", 1},
        {"windowRows", visualRows(0, 120)},
    };
    const auto publish = [&] {
        shell["terminal"] = terminal;
        scene["shell"] = shell;
    };
    publish();
    QuickViewFixture fixture(scene, true, true);
    auto *surface = fixture.item("terminalDocumentSurface");
    QVERIFY(surface);
    auto *list = surface->findChild<QQuickItem *>("documentList");
    auto *bar = surface->findChild<QQuickItem *>("documentScrollBar");
    QVERIFY(list && bar);
    const QPoint point = list->mapToScene(QPointF(list->width() / 2, list->height() / 2)).toPoint();
    const auto contentY = [&] { return list->property("contentY").toReal(); };
    QTRY_VERIFY(surface->property("windowInitialized").toBool());
    const auto atBottom = [&] {
        return qAbs(bar->property("position").toReal() + bar->property("size").toReal() - 1) < .0001;
    };
    QTRY_VERIFY(atBottom());
    fixture.shell.actions.clear();
    sendAngleWheel(fixture.window, point, 240);
    QTRY_VERIFY(!atBottom());
    QTRY_VERIFY(std::any_of(fixture.shell.actions.cbegin(), fixture.shell.actions.cend(),
        [](const auto &action) { return action.value("action").toString() == "terminal.scroll"; }));

    // A reply for the previous destination arrives during the next gesture.
    sendAngleWheel(fixture.window, point, 240);
    const qreal beforeReply = topVisualRow(surface, list);
    terminal["windowGeneration"] = 2;
    terminal["followTail"] = true;
    terminal["viewportStart"] = 80;
    publish();
    fixture.shell.setScene(scene);
    QTRY_COMPARE(surface->property("appliedWindowGeneration").toInt(), 2);
    QTRY_VERIFY(topVisualRow(surface, list) < beforeReply - 2);
    QVERIFY(!atBottom());

    sendAngleWheel(fixture.window, point, -2400);
    QTRY_VERIFY(atBottom());
    QTest::qWait(200);
    const qreal tail = contentY();
    sendAngleWheel(fixture.window, point, 40);
    QTRY_VERIFY(contentY() < tail - 1);
    sendAngleWheel(fixture.window, point, -2400);
    QTRY_VERIFY(atBottom());
    QTest::qWait(200);
    const qreal epsilon = 1 / fixture.window->devicePixelRatio();
    QVERIFY(qAbs(contentY() - tail) <= epsilon);
    for (int i = 0; i < 8; ++i) {
        sendAngleWheel(fixture.window, point, -480);
        QTest::qWait(16);
        QVERIFY(qAbs(contentY() - tail) <= epsilon);
    }
}

void F4QuickViewSurfaceTests::terminalScrollBarKeepsLatestUnloadedDestination()
{
    auto scene = shellScene();
    auto shell = scene["shell"].toMap();
    shell["showPanels"] = false;
    shell["terminalActive"] = true;
    QVariantMap terminal{
        {"id", "terminal-unloaded"}, {"kind", "terminal"},
        {"scrollUnit", "rows"}, {"scrollAction", "terminal.scroll"},
        {"followTail", false}, {"windowStart", 140}, {"windowEnd", 220},
        {"viewportStart", 170}, {"viewportSpan", 26}, {"viewportRows", 26},
        {"contentExtent", 400}, {"windowGeneration", 1},
        {"windowRows", visualRows(140, 220)},
    };
    shell["terminal"] = terminal;
    scene["shell"] = shell;
    QuickViewFixture fixture(scene);
    auto *surface = fixture.item("terminalDocumentSurface");
    QVERIFY(surface);
    auto *bar = surface->findChild<QQuickItem *>("documentScrollBar");
    QVERIFY(bar);
    QTRY_VERIFY(surface->property("windowInitialized").toBool());
    fixture.shell.actions.clear();
    const auto requestedRows = [&] {
        QVector<int> rows;
        for (const auto &action : fixture.shell.actions) {
            if (action.value("action").toString() == "terminal.scroll")
                rows.append(action.value("visualRow").toInt());
        }
        return rows;
    };
    QVERIFY(bar->setProperty("pressed", true));
    QVERIFY(bar->setProperty("position", .10));
    QCOMPARE(requestedRows(), QVector<int>{40});
    QVERIFY(bar->setProperty("position", .15));
    QVERIFY(bar->setProperty("position", .20));
    QCOMPARE(requestedRows(), QVector<int>{40});

    terminal["windowGeneration"] = 2;
    terminal["viewportStart"] = 40;
    terminal["windowStart"] = 15;
    terminal["windowEnd"] = 130;
    terminal["windowRows"] = visualRows(15, 130);
    shell["terminal"] = terminal;
    scene["shell"] = shell;
    fixture.shell.setScene(scene);
    QTRY_COMPARE(surface->property("appliedWindowGeneration").toInt(), 2);
    QCOMPARE(surface->property("stableTopExtent").toInt(), 40);
    QVariant topState;
    QVERIFY(QMetaObject::invokeMethod(surface, "topState", Q_RETURN_ARG(QVariant, topState)));
    QVERIFY(qAbs(topState.toMap().value("extent").toReal() - 80) < .1);
    QCOMPARE(requestedRows(), QVector<int>{40});

    QVERIFY(bar->setProperty("pressed", false));
    QCOMPARE(requestedRows(), (QVector<int>{40, 80}));
}

void F4QuickViewSurfaceTests::terminalDoubleClickDragExpandsWholeWords()
{
    QVariantMap scene = shellScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    shell.insert(QStringLiteral("showLeftPanel"), false);
    shell.insert(QStringLiteral("showRightPanel"), true);
    shell.insert(QStringLiteral("terminal"), QVariantMap{
        {QStringLiteral("id"), QStringLiteral("terminal-word-drag")},
        {QStringLiteral("kind"), QStringLiteral("terminal")},
        {QStringLiteral("scrollUnit"), QStringLiteral("rows")},
        {QStringLiteral("scrollAction"), QStringLiteral("terminal.scroll")},
        {QStringLiteral("selectionEnabled"), true},
        {QStringLiteral("rows"), visualRows(0, 24)},
        {QStringLiteral("windowRows"), visualRows(0, 40)},
        {QStringLiteral("windowStart"), 0},
        {QStringLiteral("windowEnd"), 40},
        {QStringLiteral("viewportStart"), 0},
        {QStringLiteral("viewportSpan"), 24},
        {QStringLiteral("viewportRows"), 24},
        {QStringLiteral("contentExtent"), 40},
        {QStringLiteral("windowGeneration"), 1},
    });
    scene.insert(QStringLiteral("shell"), shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    QQuickItem *surface = nullptr;
    QTRY_VERIFY((surface = fixture.item(QStringLiteral("terminalDocumentSurface"))) != nullptr);
    QTRY_VERIFY(surface->property("windowInitialized").toBool());
    auto press = [&](int column, double timestamp) {
        return QMetaObject::invokeMethod(surface, "handleTerminalSelectionPressAt",
            Q_ARG(QVariant, 0), Q_ARG(QVariant, column),
            Q_ARG(QVariant, column), Q_ARG(QVariant, timestamp));
    };
    QVERIFY(press(3, 1000.0));
    QVERIFY(press(3, 1100.0));
    QVERIFY(surface->property("terminalSelectionDragging").toBool());
    QCOMPARE(surface->property("terminalSelectionAnchorColumn").toInt(), 0);
    QCOMPARE(surface->property("terminalSelectionFocusColumn").toInt(), 7);
    QVERIFY(QMetaObject::invokeMethod(surface, "extendTerminalSelectionTo",
        Q_ARG(QVariant, 0), Q_ARG(QVariant, 9)));
    QCOMPARE(surface->property("terminalSelectionAnchorColumn").toInt(), 0);
    QCOMPARE(surface->property("terminalSelectionFocusColumn").toInt(), 11);
}

void F4QuickViewSurfaceTests::terminalScrollBarStaysInsideTheExposedPanelSide()
{
    QVariantMap scene = shellScene();
    QVariantMap shell = scene.value(QStringLiteral("shell")).toMap();
    shell.insert(QStringLiteral("showLeftPanel"), false);
    shell.insert(QStringLiteral("showRightPanel"), true);
    shell.insert(QStringLiteral("panelLayout"), QVariantMap{
        {QStringLiteral("columns"), 100},
        {QStringLiteral("splitColumn"), 40},
        {QStringLiteral("leftBottomInsetRows"), 0},
        {QStringLiteral("rightBottomInsetRows"), 0},
    });
    shell.insert(QStringLiteral("terminal"), QVariantMap{
        {QStringLiteral("id"), QStringLiteral("terminal-exposed-side")},
        {QStringLiteral("kind"), QStringLiteral("terminal")},
        {QStringLiteral("scrollUnit"), QStringLiteral("rows")},
        {QStringLiteral("scrollAction"), QStringLiteral("terminal.scroll")},
        {QStringLiteral("selectionEnabled"), true},
        {QStringLiteral("windowRows"), visualRows(0, 90)},
        {QStringLiteral("windowStart"), 0},
        {QStringLiteral("windowEnd"), 90},
        {QStringLiteral("viewportStart"), 30},
        {QStringLiteral("viewportSpan"), 24},
        {QStringLiteral("viewportRow"), 30},
        {QStringLiteral("viewportRows"), 24},
        {QStringLiteral("contentExtent"), 10'000},
        {QStringLiteral("contentExtentKnown"), true},
        {QStringLiteral("windowGeneration"), 1},
    });
    scene.insert(QStringLiteral("shell"), shell);

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *backdrop = fixture.item(QStringLiteral("terminalBackdrop"));
    QVERIFY(backdrop);
    QTRY_VERIFY_WITH_TIMEOUT(backdrop->isVisible(), 3000);
    QQuickItem *surface = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (surface = fixture.item(QStringLiteral("terminalDocumentSurface")))
            != nullptr,
        3000);
    auto *scrollBar = surface->findChild<QQuickItem *>(
        QStringLiteral("documentScrollBar"));
    QVERIFY(scrollBar);
    QTRY_VERIFY_WITH_TIMEOUT(scrollBar->isVisible(), 3000);

    const qreal splitX = backdrop->width() * 0.4;
    const qreal leftExposedBarRight = scrollBar->mapToItem(
        backdrop, QPointF(scrollBar->width(), 0)).x();
    QVERIFY(qAbs(leftExposedBarRight - splitX) < 0.01);
    QVERIFY(qAbs(backdrop->property("scrollBarRightInset").toReal()
                 - backdrop->width() * 0.6) < 0.01);

    shell.insert(QStringLiteral("showLeftPanel"), true);
    shell.insert(QStringLiteral("showRightPanel"), false);
    scene.insert(QStringLiteral("shell"), shell);
    fixture.shell.setScene(scene);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(backdrop->property("scrollBarRightInset").toReal()) < 0.01,
        3000);
    QTest::qWait(100);
    auto *rightSurface = fixture.item("terminalDocumentSurfaceRight");
    QVERIFY(rightSurface);
    auto *rightBar = rightSurface->findChild<QQuickItem *>("documentScrollBar");
    QVERIFY(rightBar);
    qInfo() << "right bar" << rightBar->mapToItem(backdrop, QPointF(rightBar->width(),0)) << backdrop->width() << rightSurface->width() << rightSurface->property("scrollBarRightInset");
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(rightBar->mapToItem(backdrop,
                                 QPointF(rightBar->width(), 0)).x()
             - backdrop->width()) < 0.01,
        3000);
    // Exercise the real terminal backdrop with both panels hidden, not only
    // a standalone document fixture with its embedded flag set.
    shell.insert("showLeftPanel", false);
    shell.insert("showRightPanel", false);
    shell.insert("terminalActive", true);
    scene.insert("shell", shell);
    fixture.shell.setScene(scene);
    QTRY_VERIFY((surface = fixture.item("terminalDocumentSurface")) != nullptr);
    QTRY_VERIFY(surface->property("middleAutoScrollAllowed").toBool());
    QTest::qWait(100);
    auto *middle = surface->findChild<QQuickItem *>("documentMiddleButtonArea");
    QVERIFY(middle);
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier,
        middle->mapToItem(fixture.window->contentItem(), QPointF(middle->width()/2,middle->height()/2)).toPoint());
    QTRY_VERIFY(surface->property("middleAutoScrollActive").toBool());
    shell.insert("showLeftPanel", true);
    shell.insert("showRightPanel", true);
    shell.insert("terminalActive", false);
    scene.insert("shell", shell);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!surface->isVisible());
    QTRY_VERIFY(!surface->property("middleAutoScrollActive").toBool());
}

void F4QuickViewSurfaceTests::dialogAutocompleteAnchorsToSearchInput()
{
    auto scene = shellScene({}, 0);
    scene.insert("dialogs", QVariantList{QVariantMap{
        {"id", "search-dialog"}, {"kind", "dialog"}, {"title", "Search"},
        {"x", 20}, {"y", 8}, {"w", 50}, {"h", 14},
        {"children", QVariantList{QVariantMap{
            {"id", "search-input"}, {"kind", "edit"}, {"text", "mp4"},
            {"x", 22}, {"y", 11}, {"w", 40}, {"h", 2}, {"focused", false}, {"history", true}}}}}});
    scene.insert("menus", QVariantList{QVariantMap{
        {"id", "search-completions"}, {"kind", "menu"}, {"role", "autocomplete"},
        {"ownerId", "search-input"}, {"query", "mp4"}, {"selected", -1},
        {"items", QVariantList{QVariantMap{{"text", "mp4"}}}}}});
    QuickViewFixture fixture(scene, false, true);
    auto *root = fixture.window->contentItem();
    QQuickItem *input = nullptr;
    QQuickItem *popup = nullptr;
    QTRY_VERIFY((input = visualItemWithObjectName(root, "dialogWidget-search-inputEdit")));
    QTRY_VERIFY((popup = visualItemWithObjectName(root, "autocompleteHintsPanel")));
    QTest::qWait(100);
    const auto inputOrigin = input->mapToItem(root, QPointF());
    const auto popupOrigin = popup->mapToItem(root, QPointF());
    QVERIFY(qAbs(popupOrigin.x() - inputOrigin.x()) * fixture.window->devicePixelRatio() <= .51);
    QVERIFY(qAbs(popupOrigin.y() - inputOrigin.y() - input->height()) * fixture.window->devicePixelRatio() <= .51);
    for (const auto &name : {"autocompletePrefix-0", "autocompleteSuffix-0", "dialogWidget-search-inputEditHistoryIcon", "dialogWidget-search-inputEditTextInput"}) {
        auto *leaf = visualItemWithObjectName(root, name);
        QVERIFY(leaf);
        const auto origin = leaf->mapToItem(root, QPointF());
        const auto physical = origin * fixture.window->devicePixelRatio();
        QVERIFY(qAbs(physical.x() - qRound64(physical.x())) < .001);
        QVERIFY(qAbs(physical.y() - qRound64(physical.y())) < .001);
        QCOMPARE(leaf->mapToItem(root, QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(root, QPointF(0, 1)) - origin, QPointF(0, 1));
    }
    fixture.window->grabWindow().save("D:/Code/f4-zoin/artifacts/search-autocomplete-175.png");
    fixture.window->requestActivate();
    QTRY_VERIFY(fixture.window->isActive());
    auto *blink = visualItemWithObjectName(root, "dialogWidget-search-inputEditCursorBlinkController");
    QVERIFY(blink);
    blink->setProperty("interval", 20);
    QTRY_VERIFY(blink->property("running").toBool());
    QTest::qWait(120);
    QVERIFY(blink->property("running").toBool());
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Return);
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), QString("autocomplete.accept"));
    QCOMPARE(fixture.shell.actions.last().value("target").toString(), QString("search-completions"));
    QVERIFY(fixture.shell.actions.last().value("submit").toBool());
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Down);
    QTRY_COMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 0);
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Return);
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), QString("autocomplete.accept"));
    QCOMPARE(fixture.shell.actions.last().value("index").toInt(), 0);
    QVERIFY(!fixture.shell.actions.last().value("submit").toBool());
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Tab);
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), QString("autocomplete.tab"));
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        (inputOrigin + QPointF(4, input->height() / 2)).toPoint());
    bool dismissed = false;
    for (const auto &intent : fixture.shell.actions) {
        dismissed |= intent.value("action").toString() == "autocomplete.dismiss";
    }
    QVERIFY(dismissed);
    fixture.shell.clearActions();
    auto *historyButton = visualItemWithObjectName(root, "dialogWidget-search-inputEditHistoryButton");
    QVERIFY(historyButton && historyButton->isVisible());
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        historyButton->mapToItem(root, QPointF(historyButton->width()/2, historyButton->height()/2)).toPoint());
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    bool historyDismissed = false;
    for (const auto &intent : fixture.shell.actions)
        historyDismissed |= intent.value("action").toString() == "autocomplete.dismiss";
    QVERIFY(historyDismissed);
    bool historyOpened = false;
    for (const auto &intent : fixture.shell.actions)
        historyOpened |= intent.value("action").toString() == "control.history"
            && intent.value("target").toString() == "search-input";
    QVERIFY(historyOpened);
}

void F4QuickViewSurfaceTests::autocompleteMultilineRowsDoNotOverlap()
{
    QVariantMap scene = shellScene();
    scene.insert("menus", QVariantList{QVariantMap{
        {"id", "autocomplete-menu"}, {"kind", "menu"}, {"role", "autocomplete"},
        {"query", "process"}, {"selected", 0},
        {"items", QVariantList{
            QVariantMap{{"text", "process\n--model lite\n--prompt \"<hello>&\" " + QString(100, 'x')}},
            QVariantMap{{"text", "process\u2028--variants 2\u2029last line"}},
            QVariantMap{{"text", "process --help"}},
        }},
    }});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *root = fixture.window->contentItem();
    QQuickItem *first = nullptr;
    QQuickItem *second = nullptr;
    QTRY_VERIFY((first = visualItemWithObjectName(root, "autocompleteHint-0")));
    QTRY_VERIFY((second = visualItemWithObjectName(root, "autocompleteHint-1")));
    auto *suffix = visualItemWithObjectName(root, "autocompleteSuffix-0");
    QVERIFY(suffix);
    QTRY_VERIFY(first->height() >= suffix->implicitHeight() + 8);
    auto *multiline = visualItemWithObjectName(root, "autocompleteMultiline-0");
    QVERIFY(multiline);
    QTRY_VERIFY(multiline->isVisible());
    auto *wrapped = visualItemWithObjectName(root, "autocompleteLogicalLine-0-2");
    QVERIFY(wrapped);
    QVERIFY(QTest::qWaitForWindowExposed(fixture.window));
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    capture.save(".diagnostics/autocomplete-multiline-175.png");
    const qreal dpr = fixture.window->devicePixelRatio();
    for (const auto name : {"autocompleteLogicalLine-0-0", "autocompleteLogicalLine-0-1",
                            "autocompleteLogicalLine-0-2", "autocompleteLogicalLine-1-0",
                            "autocompleteLogicalLine-1-1", "autocompleteLogicalLine-1-2",
                            "autocompletePrefix-2", "autocompleteSuffix-2"}) {
        auto *leaf = visualItemWithObjectName(root, name);
        QVERIFY2(leaf && leaf->isVisible(), name);
        const auto origin = leaf->mapToItem(root, QPointF());
        const auto physical = origin * dpr;
        const auto detail = QStringLiteral("%1 at (%2, %3)").arg(name).arg(physical.x()).arg(physical.y());
        QVERIFY2(qAbs(physical.x() - qRound(physical.x())) < 0.01, qPrintable(detail));
        QVERIFY2(qAbs(physical.y() - qRound(physical.y())) < 0.01, qPrintable(detail));
        QCOMPARE(leaf->mapToItem(root, QPointF(1,0)) - origin, QPointF(1,0));
        QCOMPARE(leaf->mapToItem(root, QPointF(0,1)) - origin, QPointF(0,1));
        if (leaf->objectName() == "autocompleteLogicalLine-0-1") {
            const auto crop = QRectF(physical, leaf->size() * dpr).toAlignedRect();
            QVERIFY(imageContainsColor(capture.copy(crop), leaf->property("color").value<QColor>()));
        }
    }
    wrapped->setWidth(150);
    QTRY_VERIFY(wrapped->property("lineCount").toInt() > 1);
    QTRY_VERIFY(wrapped->property("continuationLineX").toReal() > 0);
    auto *explicitLine = visualItemWithObjectName(root, "autocompleteLogicalLine-0-1");
    QVERIFY(explicitLine);
    QCOMPARE(explicitLine->x(), wrapped->x());
    QTRY_VERIFY(second->mapToScene(QPointF()).y()
                >= first->mapToScene(QPointF(0, first->height())).y());
    const QPointF origin = multiline->mapToScene(QPointF()) * dpr;
    QVERIFY(qAbs(origin.x() - qRound(origin.x())) < 0.01);
    QVERIFY(qAbs(origin.y() - qRound(origin.y())) < 0.01);
    QVERIFY(!fixture.window->grabWindow().isNull());
    qInfo() << "[FIX:autocomplete-multiline] preserved line breaks and nonoverlapping rows";
}

void F4QuickViewSurfaceTests::autocompleteMultilinePreviewAndDrag()
{
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    const QString query = QStringLiteral("echo");
    const QString suggestion = QStringLiteral("echo first\nsecond line\nthird line");
    QVariantMap command{{"visible", true}, {"focused", true}, {"multiline", true},
                        {"text", query}, {"cursorPosition", query.size()}};
    shell["commandLine"] = command;
    scene["shell"] = shell;
    scene["menus"] = QVariantList{QVariantMap{
        {"id", "completion"}, {"kind", "menu"}, {"role", "autocomplete"},
        {"query", query}, {"selected", 0}, {"items", QVariantList{
            QVariantMap{{"text", ""}, {"rawText", query}},
            QVariantMap{{"text", suggestion}, {"rawText", suggestion}}}}}};
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *input = fixture.item("commandLineInput");
    QVERIFY(input);
    QTRY_COMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 0);
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Down);
    QTRY_COMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 1);
    // The popup already has the text. No backend response has arrived.
    QTRY_COMPARE_WITH_TIMEOUT(input->property("lineCount").toInt(), 3, 500);
    QCOMPARE(input->property("cursorPosition").toInt(), suggestion.size());
    QCOMPARE(fixture.shell.actions.size(), 1);
    const auto preview = fixture.shell.actions.first();
    QCOMPARE(preview.value("action").toString(), "command.preview");
    QCOMPARE(preview.value("index").toInt(), 1);
    QCOMPARE(preview.value("query").toString(), query);
    QCOMPARE(preview.value("menuId").toString(), "completion");
    QVERIFY(!preview.contains("text"));

    QTRY_VERIFY(input->parentItem()->height() >= input->property("contentHeight").toReal());
    QRectF first, last;
    QVERIFY(QMetaObject::invokeMethod(input, "positionToRectangle", Q_RETURN_ARG(QRectF, first), Q_ARG(int, 1)));
    QVERIFY(QMetaObject::invokeMethod(input, "positionToRectangle", Q_RETURN_ARG(QRectF, last), Q_ARG(int, 28)));
    const auto start = input->mapToScene(first.center()).toPoint();
    const auto end = input->mapToScene(last.center()).toPoint();
    fixture.shell.clearActions();
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, start);
    // Applying the preview closes the popup mid-gesture. The initial press
    // must keep its anchor even when the real command patch arrives.
    command["text"] = suggestion;
    command["cursorPosition"] = 1;
    fixture.shell.setCommandLine(command);
    fixture.shell.setCommandMenus({});
    QTRY_COMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), -1);
    QTest::mouseMove(fixture.window, end);
    QTRY_COMPARE_WITH_TIMEOUT(input->property("selectionStart").toInt(), 1, 500);
    QCOMPARE(input->property("selectionEnd").toInt(), 28);
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, end);
    QVERIFY(!fixture.shell.actions.isEmpty());
    const auto selection = fixture.shell.actions.last();
    QCOMPARE(selection.value("action").toString(), "commandLine.select");
    QCOMPARE(selection.value("anchor").toInt(), 1);
    QCOMPARE(selection.value("cursorPosition").toInt(), 28);
    for (const auto &action : std::as_const(fixture.shell.actions))
        QVERIFY(action.value("action").toString() != "command.submit");
}

void F4QuickViewSurfaceTests::commandLineSelectionReusesMultilineText()
{
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    const QString text = QStringLiteral("echo first line --flag\nsecond line\n").repeated(80);
    QVariantMap command{{"visible", true}, {"focused", true}, {"multiline", true},
                        {"wordWrap", true}, {"text", text}, {"cursorPosition", 0}};
    shell["commandLine"] = command;
    scene["shell"] = shell;
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *box = fixture.item("commandLineView");
    auto *input = fixture.item("commandLineInput");
    QVERIFY(box && input);
    QTRY_VERIFY(input->property("lineCount").toInt() > 80);
    QSignalSpy rebuilds(box, SIGNAL(displayModelChanged()));
    QVERIFY(rebuilds.isValid());
    // TextEdit.select() itself emits textChanged in rich-text mode.
    // Count edits to the underlying document, including HTML reloads.
    auto *quickDocument = qvariant_cast<QQuickTextDocument *>(input->property("textDocument"));
    QVERIFY(quickDocument && quickDocument->textDocument());
    QSignalSpy textChanges(quickDocument->textDocument(), &QTextDocument::contentsChange);
    QVERIFY(textChanges.isValid());
    command["selectionStart"] = 1;
    for (int end = 2; end <= 12; ++end) {
        command["cursorPosition"] = end;
        command["selectionEnd"] = end;
        fixture.shell.setCommandLine(command);
        QTRY_COMPARE(input->property("selectionEnd").toInt(), end);
    }
    QCOMPARE(rebuilds.count(), 0);
    QCOMPARE(textChanges.count(), 0);
    command["wordWrap"] = false;
    fixture.shell.setCommandLine(command);
    QTRY_COMPARE(rebuilds.count(), 1);
    QTRY_COMPARE(quickDocument->textDocument()->toPlainText(), text);
    QVERIFY(!textChanges.isEmpty());
}

void F4QuickViewSurfaceTests::autocompleteHoverFollowsPopupResize()
{
    QVariantMap scene = shellScene();
    scene.insert("menus", QVariantList{QVariantMap{
        {"id", "autocomplete-menu"}, {"kind", "menu"}, {"role", "autocomplete"},
        {"query", "git st"}, {"selected", 0},
        {"items", QVariantList{QVariantMap{{"text", ""}, {"rawText", "git st"}},
                               QVariantMap{{"text", "git status"}, {"rawText", "git status"}},
                               QVariantMap{{"text", "git stash"}, {"rawText", "git stash"}}}},
    }});
    auto shell = scene.value("shell").toMap();
    QVariantMap command{{"visible", true}, {"multiline", true}, {"text", "first"}, {"cursorPosition", 5}};
    shell.insert("commandLine", command);
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    QQuickItem *row = nullptr;
    QTRY_VERIFY((row = visualItemWithObjectName(fixture.window->contentItem(), QStringLiteral("autocompleteHint-1"))));
    QVERIFY(QTest::qWaitForWindowExposed(fixture.window));
    QTest::qWait(100);
    const QPoint originalPointer = QCursor::pos();
    const auto restorePointer = qScopeGuard([&] { QCursor::setPos(originalPointer); });
    const auto point = row->mapToScene(QPointF(12, 7)).toPoint();
    QCursor::setPos(fixture.window->mapToGlobal(point));
    QTest::mouseMove(fixture.window, point);
    QTRY_COMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 1);
    const qreal offset = fixture.window->mapFromGlobal(QCursor::pos()).y() - row->mapToScene(QPointF()).y();
    fixture.shell.clearActions();
    auto *hoverPopup = visualItemWithObjectName(fixture.window->contentItem(), QStringLiteral("autocompleteOverlay"));
    QVERIFY(hoverPopup);
    // Typing resets selection; delegate-local hover notifications must not
    // retake it when the physical pointer has not moved.
    fixture.window->setProperty("autocompleteSelectedIndex", 0);
    fixture.shell.clearActions();
    const auto stationary = row->mapFromScene(fixture.window->mapFromGlobal(QCursor::pos()));
    QVERIFY(QMetaObject::invokeMethod(hoverPopup, "hoverRow",
        Q_ARG(QVariant, QVariant::fromValue(row)),
        Q_ARG(QVariant, stationary.x()), Q_ARG(QVariant, stationary.y())));
    QCOMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 0);
    QCOMPARE(fixture.shell.actions.size(), 0);
    QCursor::setPos(QCursor::pos() + QPoint(2, 0));
    QTest::mouseMove(fixture.window, fixture.window->mapFromGlobal(QCursor::pos()));
    QTRY_COMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 1);
    fixture.shell.clearActions();
    for (int height : {580, 640, 560, 640}) {
        fixture.window->resize(900, height);
        QTest::qWait(100);
        const qreal newOffset = fixture.window->mapFromGlobal(QCursor::pos()).y() - row->mapToScene(QPointF()).y();
        QVERIFY2(qAbs(newOffset - offset) <= 1, qPrintable(QString::number(newOffset - offset)));
        QCOMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 1);
        // A hover queued before the warp must not select a different row.
        auto *popup = visualItemWithObjectName(fixture.window->contentItem(), QStringLiteral("autocompleteOverlay"));
        auto *other = visualItemWithObjectName(fixture.window->contentItem(), QStringLiteral("autocompleteHint-2"));
        QVERIFY(popup);
        QVERIFY(other);
        const auto stale = other->mapFromScene(point);
        if (!F4PointerRowAnchor::eventIsCurrent(other, stale.x(), stale.y())) {
            QVERIFY(QMetaObject::invokeMethod(popup, "hoverRow",
                Q_ARG(QVariant, QVariant::fromValue(other)),
                Q_ARG(QVariant, stale.x()), Q_ARG(QVariant, stale.y())));
            QCOMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 1);
        }
    }
    // Exercise the actual command-line height publication too.
    for (const auto &text : {QString("first\nsecond"), QString("first"), QString("first\nsecond"), QString("first")}) {
        const qreal previousY = row->mapToScene(QPointF()).y();
        command.insert("text", text);
        command.insert("cursorPosition", text.size());
        shell.insert("commandLine", command);
        scene.insert("shell", shell);
        fixture.shell.setScene(scene);
        QTRY_VERIFY(qAbs(row->mapToScene(QPointF()).y() - previousY) > 1);
        QTest::qWait(100);
        const qreal newOffset = fixture.window->mapFromGlobal(QCursor::pos()).y() - row->mapToScene(QPointF()).y();
        QVERIFY(qAbs(newOffset - offset) <= 1);
        QCOMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 1);
    }
    QCOMPARE(fixture.shell.actions.size(), 0);
}

void F4QuickViewSurfaceTests::autocompleteOutsideClickDismissesWithoutChangingText()
{
    QVariantMap scene = shellScene();
    scene.insert("menus", QVariantList{QVariantMap{
        {"id", "autocomplete-menu"}, {"kind", "menu"}, {"role", "autocomplete"},
        {"query", "git st"}, {"selected", 0},
        {"items", QVariantList{QVariantMap{{"text", ""}, {"rawText", "git st"}},
                               QVariantMap{{"text", "git status"}, {"rawText", "git status"}}}},
    }});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    QQuickItem *popup = nullptr;
    QTRY_VERIFY((popup = visualItemWithObjectName(fixture.window->contentItem(), QStringLiteral("autocompleteOverlay"))));
    QTRY_VERIFY(popup->width() > 0);
    QVERIFY(QTest::qWaitForWindowExposed(fixture.window));
    QTest::qWait(100);
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      QPoint(fixture.window->width() / 2, fixture.window->height() / 2));
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    const auto intent = fixture.shell.actions.last();
    QCOMPARE(intent.value("action").toString(), QString("command.complete"));
    QCOMPARE(intent.value("target").toString(), QString("shell"));
    QVERIFY(!intent.contains("text"));
}

void F4QuickViewSurfaceTests::autocompleteSelectionPreviewsAndRestoresQuery()
{
    QVariantMap scene = shellScene();
    scene.insert("menus", QVariantList{QVariantMap{
        {"id", "autocomplete-menu"}, {"kind", "menu"}, {"role", "autocomplete"},
        {"query", "git st"}, {"selected", 0},
        {"items", QVariantList{
            QVariantMap{{"text", ""}, {"rawText", "git st"}},
            QVariantMap{{"text", "git status"}, {"rawText", "git status"}},
            QVariantMap{{"text", ""}, {"rawText", "git st"}},
            QVariantMap{{"text", "git stash"}, {"rawText", "git stash"}}}},
    }});
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    QTRY_COMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 0);
    fixture.shell.clearActions();
    fixture.window->setProperty("autocompleteSelectedIndex", 1);
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), QString("command.preview"));
    QCOMPARE(fixture.shell.actions.last().value("index").toInt(), 1);
    QCOMPARE(fixture.shell.actions.last().value("query").toString(), QString("git st"));
    // The empty row separating history groups cannot become a preview.
    QTest::keyClick(fixture.window, Qt::Key_Down);
    QTRY_COMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 3);
    QTRY_COMPARE(fixture.shell.actions.size(), 2);
    QCOMPARE(fixture.shell.actions.last().value("index").toInt(), 3);
    QTest::keyClick(fixture.window, Qt::Key_Up);
    QTRY_COMPARE(fixture.window->property("autocompleteSelectedIndex").toInt(), 1);
    QTest::keyClick(fixture.window, Qt::Key_Up);
    QTRY_COMPARE(fixture.shell.actions.size(), 4);
    QCOMPARE(fixture.shell.actions.last().value("index").toInt(), 0);
    QCOMPARE(fixture.shell.actions.last().value("query").toString(), QString("git st"));
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "completeAutocomplete"));
    QTRY_COMPARE(fixture.shell.actions.size(), 5);
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), QString("command.complete"));
    QCOMPARE(fixture.shell.actions.last().value("text").toString(), QString("git st"));
}

void F4QuickViewSurfaceTests::autocompleteReturnTargetsShellCommandHandler()
{
    QVariantMap scene = shellScene();
    scene.insert(QStringLiteral("menus"), QVariantList{QVariantMap{
        {QStringLiteral("id"), QStringLiteral("autocomplete-menu")},
        {QStringLiteral("role"), QStringLiteral("autocomplete")},
        {QStringLiteral("query"), QStringLiteral("ls")},
        {QStringLiteral("items"), QVariantList{QVariantMap{
             {QStringLiteral("text"), QStringLiteral("ls")},
         }}},
    }});

    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Return);
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 1500);
    const QVariantMap action = fixture.shell.actions.constFirst();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("command.submit"));
    QCOMPARE(action.value(QStringLiteral("target")).toString(),
             QStringLiteral("shell"));
}

void F4QuickViewSurfaceTests::quickViewRetainsFileIconColors()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    fixture.engine.addImageProvider("f4icons", new DocumentIconCheck::ColorProvider);
    auto preview = quickTextView("sample.exe");
    preview["previewKind"] = "hex";
    preview["name"] = "sample.exe";
    auto frame = preview["surface"].toMap();
    frame["mode"] = "hex";
    frame["localPath"] = "C:/test/sample.exe";
    frame["iconColor"] = "#888888";
    const QVariantMap native{{"kind", "system"}, {"value", "file"}};
    frame["fileStyle"] = QVariantMap{{"iconChoices", QVariantMap{{"*", native}}}, {"tintIcon", true}};
    preview["surface"] = frame;
    fixture.shell.setScene(shellScene({preview}));
    for (const auto &theme : {"zoin", "lucide"}) {
        fixture.icons.setName(theme);
        DocumentIconCheck::verifyFileColors(fixture.window, fixture.item("quickViewHeader0SystemIcon"),
                                            fixture.item("quickViewHeader0LucideIcon"));
    }
}

void F4QuickViewSurfaceTests::quickTextUsesViewerGeometryAt175Percent()
{
    QVariantMap preview = quickTextView("json-A");
    auto metadata = preview["surface"].toMap();
    metadata["fileStyle"] = QVariantMap{{"iconSource", "plugin"},
        {"icon", "qrc:/F4QtHost/icons/lucide/file-code.svg"}};
    preview["surface"] = metadata;
#ifdef Q_OS_WIN
    const QString fixedFamily = QStringLiteral("Consolas");
#else
    const QString fixedFamily = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
#endif
    QuickViewFixture fixture(shellScene({preview}), false, false, {}, fixedFamily);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    if (qAbs(dpr - 1.75) > 0.001)
        QSKIP("Requires 175% scaling");
    auto *surface = fixture.item("quickViewDocumentSurface-0");
    QVERIFY(surface);
    auto *list = surface->findChild<QQuickItem *>("documentList");
    QVERIFY(list);
    QTRY_VERIFY(surface->property("windowInitialized").toBool());
    auto *root = fixture.window->contentItem();
    const auto verifyGrid = [root, dpr](QQuickItem *item) {
        const QPointF origin = item->mapToItem(root, QPointF());
        const QPointF axesX = item->mapToItem(root, QPointF(1, 0)) - origin;
        const QPointF axesY = item->mapToItem(root, QPointF(0, 1)) - origin;
        const QPointF pos = origin * dpr;
        const QPointF extent = QPointF(item->width(), item->height()) * dpr;
        const auto whole = [](qreal v) { return qAbs(v - qRound(v)) < 0.001; };
        const QString detail = QString("%1 physical=(%2,%3) size=(%4,%5)")
            .arg(item->objectName()).arg(pos.x()).arg(pos.y()).arg(extent.x()).arg(extent.y());
        QVERIFY2(whole(pos.x()) && whole(pos.y()), qPrintable(detail));
        QVERIFY2(whole(extent.x()) && whole(extent.y()), qPrintable(detail));
        QCOMPARE(axesX, QPointF(1, 0));
        QCOMPARE(axesY, QPointF(0, 1));
    };
    const auto verifyHeaderBackground = [&](const QImage &capture) {
        auto *quick = fixture.item("quickViewTitle-0");
        auto *panel = fixture.item("panelHeader-1");
        QVERIFY(quick && panel && quick->isVisible() && panel->isVisible());
        auto *tint = fixture.item("quickViewTitleBackground-0");
        QVERIFY(tint && tint->isVisible());
        verifyGrid(quick);
        verifyGrid(tint);
        // Compare the actual composition inside the empty left padding.
        const auto sample = [&](QQuickItem *header) {
            const QPointF point = header->mapToItem(root, QPointF(4, header->height() / 2));
            return capture.pixelColor((point * dpr).toPoint());
        };
        QCOMPARE(sample(quick), sample(panel));
    };
    int lastColumns = 0;
    for (const QSize size : {QSize(900, 640), QSize(811, 577)}) {
        fixture.window->resize(size);
        const auto columns = [&]() {
            return qFloor(surface->property("prospectiveViewportWidth").toReal()
                         / surface->property("terminalCellWidth").toReal());
        };
        QTRY_VERIFY(surface->property("reportedViewportColumns").toInt() != lastColumns);
        QTRY_COMPARE(surface->property("reportedViewportColumns").toInt(), columns());
        lastColumns = columns();
        QVariantMap frame = preview["surface"].toMap();
        QVariantList rows = frame["windowRows"].toList();
        auto fullRow = rows[2].toMap();
        fullRow["text"] = QString(columns(), QLatin1Char('M'));
        rows[2] = fullRow;
        frame["windowRows"] = rows;
        frame["rows"] = rows.mid(0, 24);
        frame["viewportColumns"] = columns();
        const int revision = frame.value("layoutRevision").toInt() + 1;
        frame["layoutRevision"] = revision;
        preview["surface"] = frame;
        fixture.shell.setScene(shellScene({preview}));
        QTRY_COMPARE(surface->property("appliedLayoutRevision").toInt(), revision);
        QTest::qWait(100);
        const QImage capture = fixture.window->grabWindow();
        QVERIFY(!capture.isNull());
        if (qEnvironmentVariableIsSet("F4_CAPTURE_QUICK_TEXT"))
            QVERIFY(capture.save(QString(".diagnostics/quick-text-%1.png").arg(size.width())));
        verifyHeaderBackground(capture);
        const auto hasInk = [root, dpr, &capture](QQuickItem *item) {
            const QPointF topLeft = item->mapToItem(root, QPointF()) * dpr;
            const QRect rect = QRect(topLeft.toPoint(), QSize(qFloor(item->width() * dpr),
                qFloor(item->height() * dpr))).adjusted(1, 4, -1, -4).intersected(capture.rect());
            if (rect.isEmpty())
                return false;
            const QRgb base = capture.pixel(rect.topLeft());
            for (int y = rect.top(); y <= rect.bottom(); ++y)
                for (int x = rect.left(); x <= rect.right(); ++x)
                    if (capture.pixel(x, y) != base)
                        return true;
            return false;
        };
        int lines = 0;
        bool fullWidth = false;
        const auto checkRows = [&](auto &&self, QQuickItem *item) -> void {
            if (!item->isVisible())
                return;
            if (item->objectName() == "documentPlainText"
                && !item->property("text").toString().isEmpty()) {
                ++lines;
                verifyGrid(item);
                const QString detail = QString("row=%1 available=%2 text=%3 columns=%4")
                    .arg(item->property("text").toString()).arg(item->width())
                    .arg(item->implicitWidth()).arg(columns());
                QVERIFY2(!item->property("truncated").toBool(), qPrintable(detail));
                if (item->property("text").toString() == fullRow["text"].toString()) {
                    fullWidth = true;
                    QVERIFY(hasInk(item));
                }
            }
            for (auto *child : item->childItems())
                self(self, child);
        };
        checkRows(checkRows, surface);
        QVERIFY(lines >= 3);
        QVERIFY(fullWidth);
        auto *title = fixture.item("quickViewTitle-0");
        auto *file = fixture.item("quickViewTitleText-0");
        auto *info = fixture.item("quickViewSizeText-0");
        auto *footer = fixture.item("quickViewFooterText-0");
        QVERIFY(title && file && info && footer);
        auto *glyph = fixture.item("quickViewHeader0LucideIcon");
        auto *icon = fixture.item("quickViewHeader0Icon");
        QVERIFY(icon && glyph && glyph->isVisible());
        QVERIFY(icon->property("iconSource").toUrl().toString().endsWith("file-code.svg"));
        QVERIFY(hasInk(glyph));
        QVERIFY(icon->x() + icon->width() < file->x());
        for (auto *item : {title, glyph, file, info, surface, list, footer})
            verifyGrid(item);
        for (auto *label : {file, info, footer})
            QVERIFY2(hasInk(label), qPrintable(label->objectName()));
        QCOMPARE(file->property("text").toString(), QString("settings.json"));
        QCOMPARE(info->property("text").toString(), QString("16 KB"));
        QCOMPARE(file->mapToItem(root, QPointF()).y(), info->mapToItem(root, QPointF()).y());
        QVERIFY(file->x() + file->width() < info->x());
        QCOMPARE(surface->mapToItem(title, QPointF()).y(), title->height());
        const auto start = list->mapToScene(QPointF(45, 10)).toPoint();
        const auto end = list->mapToScene(QPointF(129, 10)).toPoint();
        QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(fixture.window, end);
        QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, end);
        QTRY_VERIFY(surface->property("viewerSelectionVisible").toBool());
        const auto highlight = [&](auto &&self, QQuickItem *item) -> QQuickItem * {
            if (!item->isVisible())
                return nullptr;
            if (item->objectName() == "documentViewerSelection")
                return item;
            for (auto *child : item->childItems())
                if (auto *match = self(self, child))
                    return match;
            return nullptr;
        };
        QTRY_VERIFY(highlight(highlight, list));
        verifyGrid(highlight(highlight, list));
    }
    metadata["iconColor"] = "#ff0000";
    metadata["fileStyle"] = QVariantMap{{"iconSource", "plugin"}, {"tintIcon", true},
        {"icon", DocumentIconCheck::wideSvg()}};
    preview["surface"] = metadata;
    fixture.shell.setScene(shellScene({preview}));
    DocumentIconCheck::verifyWide(fixture.window, fixture.item("quickViewHeader0LucideIcon"));

    preview["previewKind"] = "hex";
    preview["name"] = "binary.bin";
    metadata["mode"] = "hex";
    metadata["fileStyle"] = QVariantMap{{"iconSource", "plugin"}, {"tintIcon", false},
        {"icon", DocumentIconCheck::wideSvg()}};
    preview["surface"] = metadata;
    fixture.shell.setScene(shellScene({preview}));
    QTRY_COMPARE(fixture.item("quickViewTitleText-0")->property("text").toString(), QString("binary.bin"));
    QCOMPARE(fixture.item("quickViewHeader-0")->height(), 0.0);
    auto *art = fixture.item("quickViewHeader0SystemIcon");
    QVERIFY(art);
    QTRY_VERIFY(art->isVisible() && art->property("status").toInt() == 1);
    verifyGrid(art);
    DocumentIconCheck::verifyWide(fixture.window, art);
    verifyGrid(fixture.item("quickViewTitleText-0"));
    verifyGrid(fixture.item("quickViewSizeText-0"));
    verifyHeaderBackground(fixture.window->grabWindow());

    preview["previewKind"] = "pending";
    preview["label"] = "Loading…";
    fixture.shell.setScene(shellScene({preview}));
    auto *loading = fixture.item("quickViewLoading-0");
    QVERIFY(loading);
    QTRY_VERIFY(!surface->isVisible());
    QVERIFY(!loading->isVisible());
    verifyGrid(fixture.item("quickViewTitleText-0"));
    verifyGrid(fixture.item("quickViewSizeText-0"));
    QVERIFY(!fixture.window->grabWindow().isNull());

    preview["previewKind"] = "loading";
    fixture.shell.setScene(shellScene({preview}));
    QTRY_VERIFY(loading->isVisible());
    QTest::qWait(100);
    verifyGrid(loading);
    QVERIFY(!fixture.window->grabWindow().isNull());

    preview["previewKind"] = "directory";
    preview["headerRows"] = QVariantList{};
    fixture.shell.setScene(shellScene({preview}));
    auto *caption = fixture.item("quickViewTitleText-0");
    QVERIFY(caption);
    QTRY_COMPARE(caption->property("text").toString(), QString("Quick View"));
    QVERIFY(fixture.window->setProperty("titleBarBg", QColor("#254453")));
    QVERIFY(fixture.window->setProperty("panelPathBg", QColor("#60777799")));
    auto *panelTint = fixture.item("panelHeaderPanelBackground-1");
    QVERIFY(panelTint);
    QTRY_COMPARE(panelTint->property("color").value<QColor>(), QColor("#60777799"));
    verifyGrid(caption);
    const QImage directory = fixture.window->grabWindow();
    QVERIFY(!directory.isNull());
    if (qEnvironmentVariableIsSet("F4_CAPTURE_QUICK_TEXT"))
        QVERIFY(directory.save(".diagnostics/quick-directory.png"));
    verifyHeaderBackground(directory);
}

void F4QuickViewSurfaceTests::quickTextReflowsAndSelectsWithTheViewer()
{
    QuickViewFixture fixture(shellScene({quickTextView("json-A")}));
    QVERIFY(fixture.window);
    auto *surface = fixture.item("quickViewDocumentSurface-0");
    QVERIFY(surface);
    auto *list = surface->findChild<QQuickItem *>("documentList");
    auto *probe = surface->findChild<QQuickItem *>("documentCellProbe");
    QVERIFY(list && probe);
    QTRY_VERIFY(surface->property("windowInitialized").toBool());
    const auto lastAction = [&](const QString &name) {
        for (auto it = fixture.shell.actions.crbegin(); it != fixture.shell.actions.crend(); ++it)
            if (it->value("action").toString() == name)
                return *it;
        return QVariantMap{};
    };
    const qreal cell = probe->implicitWidth() / 64;
    const qreal row = surface->property("rowHeight").toReal();
    int previousColumns = 0;
    for (const QSize size : {QSize(900, 640), QSize(1120, 711)}) {
        fixture.window->resize(size);
        QTRY_VERIFY(!lastAction("quickView.viewport").isEmpty());
        const auto geometry = lastAction("quickView.viewport");
        QCOMPARE(geometry.value("target").toString(), QString("quick-view-0"));
        const int columns = qFloor(surface->property("prospectiveViewportWidth").toReal() / cell);
        QCOMPARE(geometry.value("columns").toInt(), columns);
        QCOMPARE(geometry.value("rows").toInt(), qFloor((list->height() + .001) / row));
        QVERIFY(columns > previousColumns);
        previousColumns = columns;
        fixture.shell.clearActions();
    }
    const qreal inset = surface->property("textHorizontalInset").toReal();
    for (bool block : {false, true}) {
        fixture.shell.clearActions();
        const auto mods = block ? Qt::AltModifier : Qt::NoModifier;
        const auto start = list->mapToScene(QPointF(inset + cell * 5, row * 0.5)).toPoint();
        const auto end = list->mapToScene(QPointF(inset + cell * 12, row * 1.5)).toPoint();
        QTest::mousePress(fixture.window, Qt::LeftButton, mods, start);
        QTest::mouseMove(fixture.window, end);
        QTRY_VERIFY(surface->property("viewerSelectionDragging").toBool());
        QTest::mouseRelease(fixture.window, Qt::LeftButton, mods, end);
        QTRY_VERIFY(!lastAction("quickView.copySelection").isEmpty());
        const auto copy = lastAction("quickView.copySelection");
        QCOMPARE(copy.value("target").toString(), QString("quick-view-0"));
        QCOMPARE(copy.value("contentKey").toString(), QString("json-A"));
        QCOMPARE(copy.value("block").toBool(), block);
        const auto rows = copy.value("rows").toList();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.first().toMap().value("start").toInt(), 5);
        QCOMPARE(rows.last().toMap().value("start").toInt(), block ? 5 : 0);
        QCOMPARE(rows.last().toMap().value("end").toInt(), 12);
        QCOMPARE(rows.last().toMap().value("continuation").toBool(), !block);
        QVERIFY(surface->property("viewerSelectionVisible").toBool());
    }
    fixture.shell.setScene(shellScene({quickTextView("json-B")}));
    QTRY_VERIFY(!surface->property("viewerSelectionVisible").toBool());
    QTRY_COMPARE(surface->property("appliedDocumentKey").toString(), QString("json-B"));
    fixture.shell.clearActions();
    const auto center = list->mapToScene(QPointF(list->width() / 2, list->height() / 2)).toPoint();
    sendPixelWheel(fixture.window, center, -qRound(2 * row));
    QTRY_VERIFY(surface->property("windowRequestPending").toBool());
    const auto scroll = lastAction("quickView.scroll");
    QCOMPARE(scroll.value("contentKey").toString(), QString("json-B"));
    QCOMPARE(scroll.value("visualRow").toInt(), 2);
    auto reflow = quickTextView("json-B");
    auto frame = reflow["surface"].toMap();
    frame["layoutRevision"] = 2;
    frame["viewportStart"] = 1;
    reflow["surface"] = frame;
    fixture.shell.setScene(shellScene({reflow}));
    QTRY_VERIFY(!surface->property("windowRequestPending").toBool());
    QTRY_VERIFY(qAbs(topVisualRow(surface, list) - 1) < 0.01);
    QVERIFY(lastAction("quickView.viewport").isEmpty());
}

static QVariantMap quickByteScene(int offset, int generation, bool pending = false)
{
    auto preview = quickTextView("large.json");
    auto frame = preview["surface"].toMap();
    frame["scrollUnit"] = "bytes";
    frame["contentExtent"] = 4000000;
    frame["windowGeneration"] = generation;
    frame["layoutRevision"] = 1;
    frame["layoutPending"] = pending;
    frame["viewportStart"] = offset;
    frame["viewportSpan"] = 2400;
    frame["windowStart"] = offset;
    frame["windowEnd"] = offset + 9000;
    QVariantList rows = frame["windowRows"].toList();
    for (int i = 0; i < rows.size(); ++i) {
        auto row = rows.at(i).toMap();
        row["offset"] = offset + i * 100;
        row["endOffset"] = offset + (i + 1) * 100;
        row["text"] = QStringLiteral("    \"setting_%1\": \"alpha beta gamma\",").arg(offset + i * 100);
        rows[i] = row;
    }
    frame["windowRows"] = rows;
    frame["rows"] = rows.mid(0, 24);
    preview["surface"] = frame;
    return shellScene({preview});
}

void F4QuickViewSurfaceTests::quickTextKeepsCommittedPageDuringByteReads()
{
    const auto scene = quickByteScene;
    QuickViewFixture fixture(scene(0, 1, false));
    QVERIFY(fixture.window);
    auto *surface = fixture.item("quickViewDocumentSurface-0");
    QVERIFY(surface);
    QTRY_COMPARE(surface->property("appliedWindowGeneration").toInt(), 1);
    QTRY_VERIFY(surface->property("reportedViewportColumns").toInt() > 0);
    fixture.shell.clearActions();
    for (int destination : {100000, 900000}) {
        QVERIFY(QMetaObject::invokeMethod(surface, "sendWindowRequest",
            Q_ARG(QVariant, destination), Q_ARG(QVariant, 0),
            Q_ARG(QVariant, 0), Q_ARG(QVariant, false)));
    }
    QTRY_COMPARE(fixture.shell.actions.size(), 1);
    const auto request = fixture.shell.actions.first();
    QCOMPARE(request.value("action").toString(), QString("quickView.scroll"));
    QCOMPARE(request.value("offset").toInt(), 100000);
    QVERIFY(!request.contains("visualRow"));
    fixture.shell.setScene(scene(0, 2, true));
    QTest::qWait(100);
    QCOMPARE(surface->property("appliedWindowGeneration").toInt(), 1);
    QVERIFY(surface->property("windowRequestPending").toBool());
    fixture.shell.setScene(scene(100000, 2, false));
    QTRY_COMPARE(fixture.shell.actions.size(), 2);
    QCOMPARE(fixture.shell.actions.last().value("offset").toInt(), 900000);
    fixture.shell.setScene(scene(900000, 3, false));
    QTRY_COMPARE(surface->property("appliedWindowGeneration").toInt(), 3);
    QVERIFY(!surface->property("windowRequestPending").toBool());
    QCOMPARE(surface->property("lastViewportStart").toInt(), 900000);
}

void F4QuickViewSurfaceTests::quickTextRepeatedToggleKeepsOneRowModel()
{
    const auto closed = shellScene();
    const auto opened = quickByteScene(0, 1);
    auto preview = quickTextView("large.json");
    preview["previewKind"] = "loading";
    preview["loading"] = true;
    preview["label"] = "Loading";
    preview["surface"] = QVariantMap{{"kind", "quick_view"}, {"mode", "loading"},
                                     {"documentKey", "large.json"}};
    const auto loading = shellScene({preview});
    QuickViewFixture fixture(closed);
    QVERIFY(fixture.window);
    QSignalSpy shellResets(fixture.shell.surfaceRegistry(), &SurfaceRegistry::shellChanged);
    fixture.shell.setScene(loading);
    QQuickItem *surface = nullptr;
    QTRY_VERIFY((surface = fixture.item("quickViewDocumentSurface-0")));
    fixture.shell.setScene(opened);
    auto *list = surface->findChild<QQuickItem *>("documentList");
    QVERIFY(list);
    QTRY_VERIFY(surface->property("windowInitialized").toBool());
    QTRY_VERIFY(surface->property("reportedViewportColumns").toInt() > 0);
    QSignalSpy modelChanges(list, SIGNAL(modelChanged()));
    QVERIFY(modelChanges.isValid());
    surface->setProperty("poolSlotWriteCount", 0);
    // Alternate ordinary toggles with a close that overtakes an incoming
    // page before the render boundary, as happens during Ctrl+Q repeat.
    const int cycles = qMax(50, qEnvironmentVariableIntValue("F4_QUICK_VIEW_TOGGLE_CYCLES"));
    const auto incoming = quickByteScene(100000, 2);
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < cycles; ++i) {
        if (i % 2)
            fixture.shell.setScene(incoming);
        fixture.shell.setScene(closed);
        fixture.window->afterAnimating();
        QVERIFY(!surface->isVisible());
        if (i % 3 == 0) {
            fixture.shell.setScene(loading);
            fixture.window->afterAnimating();
            QVERIFY(!list->isVisible());
        }
        fixture.shell.setScene(opened);
        fixture.window->afterAnimating();
        QVERIFY(list->isVisible());
        if (i % 5 == 0)
            QCoreApplication::processEvents();
    }
    const int writes = surface->property("poolSlotWriteCount").toInt();
    qInfo() << "quick-toggle" << cycles << "cycles," << modelChanges.size()
            << "model changes," << writes << "slot writes,"
            << timer.nsecsElapsed() / (1000 * cycles * 2) << "us/toggle";
    QCOMPARE(modelChanges.size(), 0);
    QCOMPARE(writes, 0);
    QCOMPARE(shellResets.size(), 0);

    // The same path may reopen at generation 1 after scrolling. A pending
    // first page must never expose the previous session's scrolled rows.
    fixture.shell.setScene(incoming);
    QTRY_COMPARE(surface->property("lastViewportStart").toInt(), 100000);
    fixture.shell.setScene(closed);
    fixture.shell.setScene(quickByteScene(0, 1, true));
    fixture.window->afterAnimating();
    QVERIFY(!list->isVisible());
    fixture.shell.setScene(opened);
    QTRY_VERIFY(list->isVisible());
    QCOMPARE(surface->property("lastViewportStart").toInt(), 0);
    QCOMPARE(surface->property("appliedWindowGeneration").toInt(), 1);
}

void F4QuickViewSurfaceTests::quickTextScrollbarDragReplacesEachRowOnce()
{
    QuickViewFixture fixture(quickByteScene(0, 1));
    QVERIFY(fixture.window);
    auto *surface = fixture.item("quickViewDocumentSurface-0");
    QVERIFY(surface);
    auto *bar = surface->findChild<QQuickItem *>("documentScrollBar");
    QVERIFY(bar);
    QTRY_COMPARE(surface->property("appliedWindowGeneration").toInt(), 1);
    QTRY_VERIFY(surface->property("reportedViewportColumns").toInt() > 0);
    QTRY_VERIFY(bar->isVisible() && bar->height() > 100);
    const auto point = [bar](double position) {
        return bar->mapToScene(QPointF(bar->width() / 2, bar->height() * position)).toPoint();
    };
    fixture.shell.clearActions();
    surface->setProperty("poolSlotWriteCount", 0);
    QSignalSpy shellResets(fixture.shell.surfaceRegistry(), &SurfaceRegistry::shellChanged);
    QSignalSpy pages(fixture.shell.surfaceRegistry(), &SurfaceRegistry::quickViewWindowsChanged);
    auto *registry = fixture.shell.surfaceRegistry();
    const auto metadata = registry->quickViewMetadata().first().toMap().value("surface").toMap();
    QVERIFY(!metadata.contains("windowRows"));
    QVERIFY(!metadata.contains("rows"));
    const auto publication = metadata.value("nativeWindowRevision").toULongLong();
    QCOMPARE(registry->quickViewWindowRows("large.json", publication).toList().size(), 90);
    QVERIFY(!registry->quickViewWindowRows("other.json", publication).isValid());
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, point(0.01));
    QVERIFY(bar->property("pressed").toBool());
    int immediate = 0;
    qint64 commitNs = 0;
    const int steps = 18;
    for (int i = 1; i <= steps; ++i) {
        const auto count = fixture.shell.actions.size();
        QTest::mouseMove(fixture.window, point(i * 0.05));
        if (fixture.shell.actions.size() > count)
            ++immediate;
        QVERIFY(QTest::qWaitFor([&] { return fixture.shell.actions.size() > count; }, 1000));
        const auto request = fixture.shell.actions.last();
        QCOMPARE(request.value("action").toString(), QString("quickView.scroll"));
        const int offset = request.value("offset").toInt();
        const int generation = request.value("generation").toInt();
        const auto reply = quickByteScene(offset, generation);
        QElapsedTimer timer;
        timer.start();
        fixture.shell.setScene(reply);
        QVERIFY(QMetaObject::invokeMethod(surface, "applyFrameWindow"));
        commitNs += timer.nsecsElapsed();
        QCOMPARE(surface->property("lastViewportStart").toInt(), offset);
        QVERIFY(!surface->property("windowRequestPending").toBool());
    }
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, point(0.9));
    const int writes = surface->property("poolSlotWriteCount").toInt();
    qInfo() << "quick-drag" << steps << "updates," << immediate << "immediate,"
            << writes << "slot writes," << commitNs / (1000 * steps) << "us/update";
    QCOMPARE(writes, steps * 90);
    QCOMPARE(shellResets.size(), 0);
    QCOMPARE(pages.size(), steps);
    QVERIFY(!registry->quickViewWindowRows("large.json", publication).isValid());
    QCOMPARE(immediate, steps);
    QVERIFY(surface->property("lastViewportStart").toInt() > 3300000);
    fixture.shell.setScene(shellScene({quickTextView("other.json")}));
    QCOMPARE(shellResets.size(), 1);
    QTRY_COMPARE(surface->property("appliedDocumentKey").toString(), QString("other.json"));
}

void F4QuickViewSurfaceTests::embeddedWheelCoalescesAndUsesQuickViewContract()
{
    QVariantMap qv = quickView(0, false, QStringLiteral("file-A"), 0, 20, 4);
    QuickViewFixture fixture(shellScene(QVariantList{qv}));
    QVERIFY(fixture.window);
    auto *surface = fixture.item(QStringLiteral("quickViewDocumentSurface-0"));
    QVERIFY(surface);
    auto *list = surface->findChild<QQuickItem *>(QStringLiteral("documentList"));
    auto *scrollBar = surface->findChild<QQuickItem *>(
        QStringLiteral("documentScrollBar"));
    QVERIFY(list);
    QVERIFY(scrollBar);
    QTRY_VERIFY_WITH_TIMEOUT(surface->property("windowInitialized").toBool(),
                             3000);
    QCOMPARE(surface->property("topInset").toReal(), 0.0);
    QCOMPARE(surface->property("bottomInset").toReal(), 0.0);
    QCOMPARE(list->y(), 0.0);
    QCOMPARE(list->height(), surface->height());
    QTRY_VERIFY_WITH_TIMEOUT(scrollBar->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(topVisualRow(surface, list) - 20.0) < 0.01,
                             3000);

    fixture.shell.clearActions();
    const QPointF center = surface->mapToScene(
        QPointF(surface->width() / 2, surface->height() / 2));
    sendPixelWheel(fixture.window, center.toPoint(), -13);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(topVisualRow(surface, list) - 20.65) < 0.02,
                             1000);
    // A fractional movement inside row 20 must not request that same row.
    QTest::qWait(260);
    QCOMPARE(fixture.shell.actions.size(), 0);
    sendPixelWheel(fixture.window, center.toPoint(), -7);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(topVisualRow(surface, list) - 21.0) < 0.02,
                             1000);
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 1500);
    const QVariantMap request = fixture.shell.actions.constFirst();
    QCOMPARE(request.value(QStringLiteral("action")).toString(),
             QStringLiteral("quickView.scroll"));
    QCOMPARE(request.value(QStringLiteral("target")).toString(),
             QStringLiteral("quick-view-0"));
    QCOMPARE(request.value(QStringLiteral("contentKey")).toString(),
             QStringLiteral("file-A"));
    QCOMPARE(request.value(QStringLiteral("visualRow")).toInt(), 21);
    QCOMPARE(request.value(QStringLiteral("generation")).toInt(), 5);
    QVERIFY(surface->property("windowRequestPending").toBool());

    QTest::qWait(260);
    QCOMPARE(fixture.shell.actions.size(), 1);

    QVariantMap surfaceMap = qv.value(QStringLiteral("surface")).toMap();
    surfaceMap.insert(QStringLiteral("windowGeneration"), 5);
    surfaceMap.insert(QStringLiteral("viewportStart"), 21);
    qv.insert(QStringLiteral("surface"), surfaceMap);
    fixture.shell.setScene(shellScene(QVariantList{qv}));
    QTRY_VERIFY_WITH_TIMEOUT(
        !surface->property("windowRequestPending").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(topVisualRow(surface, list) - 21.0) < 0.02,
                             3000);
    QVERIFY(scrollBar->property("size").toReal() > 0);
    QVERIFY(scrollBar->property("position").toReal() > 0);
}

void F4QuickViewSurfaceTests::contentKeyChangeDropsOldGestureAndAnchor()
{
    const QVariantMap qvA = quickView(0, false, QStringLiteral("file-A"),
                                      0, 20, 1, 500);
    QuickViewFixture fixture(shellScene(QVariantList{qvA}));
    QVERIFY(fixture.window);
    auto *surface = fixture.item(QStringLiteral("quickViewDocumentSurface-0"));
    QVERIFY(surface);
    auto *list = surface->findChild<QQuickItem *>(QStringLiteral("documentList"));
    QVERIFY(list);
    QTRY_VERIFY_WITH_TIMEOUT(surface->property("windowInitialized").toBool(),
                             3000);

    fixture.shell.clearActions();
    const QPointF center = surface->mapToScene(
        QPointF(surface->width() / 2, surface->height() / 2));
    sendPixelWheel(fixture.window, center.toPoint(), -40);
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 1500);
    QVERIFY(surface->property("windowRequestPending").toBool());
    QVERIFY(QMetaObject::invokeMethod(list, "flick", Qt::DirectConnection,
                                      Q_ARG(qreal, 0.0),
                                      Q_ARG(qreal, -500.0)));

    const QVariantMap qvB = quickView(0, false, QStringLiteral("file-B"),
                                      80, 100, 2, 600);
    fixture.shell.setScene(shellScene(QVariantList{qvB}));
    QTRY_COMPARE_WITH_TIMEOUT(surface->property("appliedDocumentKey").toString(),
                              QStringLiteral("file-B"), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        !surface->property("windowRequestPending").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!list->property("flicking").toBool(), 3000);
    QCOMPARE(surface->property("queuedScrollBarPosition").toReal(), -1.0);
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(topVisualRow(surface, list) - 100.0) < 0.01,
                             3000);
}

void F4QuickViewSurfaceTests::clickActivatesCoveredSideAndFocusStaysOutOfHiddenPanel()
{
    QVariantMap passive = quickView(0, false, QStringLiteral("file-A"),
                                    0, 20, 1);
    QuickViewFixture fixture(shellScene(QVariantList{passive}, 1));
    QVERIFY(fixture.window);
    auto *quickPanel = fixture.item(QStringLiteral("quickViewPanel-0"));
    auto *grid = fixture.window->findChild<TestGrid *>();
    QVERIFY(quickPanel);
    QVERIFY(grid);

    fixture.shell.clearActions();
    const QPointF clickPoint = quickPanel->mapToScene(
        QPointF(quickPanel->width() / 2, 10));
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      clickPoint.toPoint());
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 1500);
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("panel.activate"));
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("side")).toInt(), 0);
    QTRY_VERIFY_WITH_TIMEOUT(grid->hasActiveFocus(), 1500);

    passive.insert(QStringLiteral("active"), true);
    fixture.shell.setScene(shellScene(QVariantList{passive}, 0));
    QTRY_VERIFY_WITH_TIMEOUT(grid->hasActiveFocus(), 1500);
    auto *coveredPanel = fixture.item(QStringLiteral("filePanel-0"));
    QVERIFY(coveredPanel);
    QVERIFY(!coveredPanel->isVisible());
}

void F4QuickViewSurfaceTests::previewKindsSelectExactlyOneNativeBody()
{
    QVariantMap qv = quickView(0, false, QStringLiteral("directory-A"),
                               0, 0, 1);
    qv.insert(QStringLiteral("previewKind"), QStringLiteral("directory"));
    qv.insert(QStringLiteral("headerRows"), QVariantList{});
    QuickViewFixture fixture(shellScene(QVariantList{qv}));
    QVERIFY(fixture.window);
    auto *document = fixture.item(QStringLiteral("quickViewDocumentSurface-0"));
    auto *directory = fixture.item(QStringLiteral("quickViewDirectoryList-0"));
    auto *image = fixture.item(QStringLiteral("quickViewImage-0"));
    auto *loading = fixture.item(QStringLiteral("quickViewLoading-0"));
    auto *error = fixture.item(QStringLiteral("quickViewError-0"));
    auto *header = fixture.item(QStringLiteral("quickViewHeader-0"));
    QVERIFY(document);
    QVERIFY(directory);
    QVERIFY(image);
    QVERIFY(loading);
    QVERIFY(error);
    QVERIFY(header);
    QTRY_VERIFY_WITH_TIMEOUT(directory->isVisible(), 3000);
    QVERIFY(!document->isVisible());
    QVERIFY(!loading->isVisible());
    QVERIFY(!error->isVisible());

    qv.insert(QStringLiteral("previewKind"), QStringLiteral("image"));
    qv.insert(QStringLiteral("contentKey"), QStringLiteral("image-B"));
    qv.insert(QStringLiteral("imageSource"), QString{});
    qv.insert(QStringLiteral("imageWidth"), 1);
    qv.insert(QStringLiteral("imageHeight"), 1);
    fixture.shell.setScene(shellScene(QVariantList{qv}));
    QTRY_VERIFY_WITH_TIMEOUT(image->isVisible(), 3000);
    QVERIFY(!directory->isVisible());
    QVERIFY(!document->isVisible());

    qv.insert(QStringLiteral("previewKind"), QStringLiteral("loading"));
    qv.insert(QStringLiteral("contentKey"), QStringLiteral("loading-C"));
    qv.insert(QStringLiteral("loading"), true);
    qv.insert(QStringLiteral("label"), QStringLiteral("Loading preview"));
    fixture.shell.setScene(shellScene(QVariantList{qv}));
    QTRY_VERIFY_WITH_TIMEOUT(loading->isVisible(), 3000);
    QVERIFY(!image->isVisible());
    QVERIFY(!error->isVisible());

    qv.insert(QStringLiteral("previewKind"), QStringLiteral("error"));
    qv.insert(QStringLiteral("contentKey"), QStringLiteral("error-D"));
    qv.insert(QStringLiteral("loading"), false);
    qv.insert(QStringLiteral("error"), QStringLiteral("Preview failed"));
    fixture.shell.setScene(shellScene(QVariantList{qv}));
    QTRY_VERIFY_WITH_TIMEOUT(error->isVisible(), 3000);
    QVERIFY(!loading->isVisible());
    QVERIFY(!document->isVisible());

    qv.insert(QStringLiteral("previewKind"), QStringLiteral("empty"));
    qv.insert(QStringLiteral("contentKey"), QStringLiteral("empty-E"));
    qv.insert(QStringLiteral("error"), QString{});
    qv.insert(QStringLiteral("headerRows"), QVariantList{
        QVariantMap{{QStringLiteral("text"), QStringLiteral("No selection")}},
    });
    fixture.shell.setScene(shellScene(QVariantList{qv}));
    QTRY_VERIFY_WITH_TIMEOUT(header->height() > 0, 3000);
    QVERIFY(!document->isVisible());
    QVERIFY(!directory->isVisible());
    QVERIFY(!image->isVisible());
    QVERIFY(!loading->isVisible());
    QVERIFY(!error->isVisible());
}

QTEST_MAIN(F4QuickViewSurfaceTests)
#include "F4QuickViewSurfaceTests.moc"

void F4QuickViewSurfaceTests::panelStatusLeavesStayOnPhysicalPixelGrid()
{
    auto scene = shellScene({}, 0);
    auto shell = scene.value("shell").toMap();
    auto panels = shell.value("panels").toList();
    auto status = panels[0].toMap();
    status.insert("selectedFiles", 2);
    status.insert("selectedDirectories", 1);
    status.insert("selectedSize", 1536);
    status.insert("totalFiles", 10);
    status.insert("totalDirectories", 2);
    status.insert("totalSize", 4096);
    status.insert("freeSpace", 1048576);
    status.insert("diskTotalSpace", 4194304);
    status.insert("symlinkTarget", "D:/long/symlink/target/example.txt");
    QuickViewFixture fixture(scene, true);
    QVERIFY(fixture.window);
    const auto dpr = fixture.window->devicePixelRatio();
    if (qEnvironmentVariable("QT_SCALE_FACTOR") == "1.75") QCOMPARE(dpr, 1.75);
    auto *footer = fixture.item("panelStatus-0");
    auto *panelItem = fixture.item("filePanel-0");
    auto *loader = fixture.item("galleryPanelContent-0");
    QVERIFY(footer && panelItem && loader);
    for (const int windowWidth : {1300, 720}) {
        fixture.window->resize(windowWidth, 900);
        for (const bool selected : {false, true}) {
            for (const bool known : {false, true}) {
                status["selectedCount"] = selected ? 3 : 0;
                status["freeSpaceKnown"] = known;
                status["showFileInfo"] = !selected;
                panels[0] = status; shell["panels"] = panels; scene["shell"] = shell;
                fixture.shell.setScene(scene);
                QTest::qWait(80);
                QVERIFY(footer->isVisible());
                QCOMPARE(footer->property("selectionActive").toBool(), selected);
                QVERIFY(!fixture.item("panelStatusSelection-0"));
                for (const auto *metric : {"Files", "Folders", "Size"}) {
                    const auto name = QString("panelStatus%1-0").arg(metric);
                    const auto expected = fixture.window->property(selected ? "gallerySelectionColor" : "mutedText").value<QColor>();
                    QCOMPARE(fixture.item(name)->property("iconColor").value<QColor>(), expected);
                    const auto iconSource = fixture.item(name + "Icon")->property("source").toUrl();
                    QCOMPARE(QColor(QUrlQuery(iconSource).queryItemValue("color")), expected);
                    QCOMPARE(fixture.item(name + "Text")->property("color").value<QColor>(), expected);
                    for (const auto *suffix : {"Icon", "Text"}) {
                        qreal opacity = 1;
                        for (auto *item = fixture.item(name + suffix); item; item = item->parentItem())
                            opacity *= item->opacity();
                        QCOMPARE(opacity, selected ? 0.95 : 1.0);
                    }
                }
                QCOMPARE(fixture.item("panelStatusFiles-0")->property("text").toString(), selected ? "2" : "10");
                QCOMPARE(fixture.item("panelStatusFolders-0")->property("text").toString(), selected ? "1" : "2");
                QVERIFY(qAbs(loader->y()+loader->height()-panelItem->height()) < .01);
                QVERIFY(footer->y()+footer->height() <= panelItem->height());
                QVERIFY(footer->x()+footer->width() <= panelItem->width());
                QVERIFY(footer->x() >= 0 && footer->y() >= loader->y());
                auto *track = fixture.item("panelStatusSpaceTrack-0");
                auto *fill = fixture.item("panelStatusSpaceFill-0");
                QVERIFY(track && fill);
                QCOMPARE(track->isVisible(), known);
                if (known) {
                    QVERIFY(qAbs(fill->width()-track->width()*3/4)*dpr <= 1);
                    const auto occupiedColor = fixture.window->property("controlBorder").value<QColor>();
                    QCOMPARE(fill->property("color").value<QColor>(), occupiedColor);
                    QCOMPARE(track->property("color").value<QColor>(), occupiedColor.darker(160));
                    auto *galleryTheme = fixture.window->property("galleryThemePalette").value<QObject *>();
                    QVERIFY(galleryTheme);
                    QCOMPARE(galleryTheme->property("progressFill").value<QColor>(), occupiedColor);
                    QCOMPARE(galleryTheme->property("progressTrack").value<QColor>(), occupiedColor.darker(160));
                }
                QList<QQuickItem *> pending{footer};
                int leaves = 0;
                while (!pending.isEmpty()) {
                    auto *item = pending.takeLast();
                    pending.append(item->childItems());
                    if (!item->isVisible()) continue;
                    const bool leaf = item->inherits("QQuickText") || item->inherits("QQuickImage");
                    if (!leaf && item != footer && item != track && item != fill) continue;
                    QVERIFY(!item->objectName().isEmpty());
                    const auto origin = item->mapToItem(fixture.window->contentItem(), QPointF());
                    const auto physical = origin*dpr;
                    QVERIFY2(qAbs(physical.x()-qRound64(physical.x())) < .01 && qAbs(physical.y()-qRound64(physical.y())) < .01,
                        qPrintable(QString("%1 physical %2,%3").arg(item->objectName()).arg(physical.x()).arg(physical.y())));
                    QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin, QPointF(1,0));
                    QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin, QPointF(0,1));
                    if (leaf) {
                        const auto local = item->mapToItem(footer, QPointF());
                        QVERIFY(local.x() >= 0 && local.y() >= 0);
                        QVERIFY(local.x()+item->width() <= footer->width()+1/dpr);
                        QVERIFY(local.y()+item->height() <= footer->height()+1/dpr);
                        if (item->inherits("QQuickImage")) QTRY_COMPARE(item->property("status").toInt(), 1);
                        ++leaves;
                    } else {
                        QVERIFY(qAbs(item->width()*dpr-qRound64(item->width()*dpr)) < .01);
                        QVERIFY(qAbs(item->height()*dpr-qRound64(item->height()*dpr)) < .01);
                    }
                }
                QVERIFY(leaves >= 6);
                const auto capture = fixture.window->grabWindow();
                QVERIFY(!capture.isNull());
                if (known) {
                    const auto origin = track->mapToItem(fixture.window->contentItem(), QPointF()) * dpr;
                    const int y = qFloor(origin.y() + track->height()*dpr/2);
                    QCOMPARE(capture.pixelColor(qFloor(origin.x() + track->width()*dpr/4), y).rgba(),
                        fill->property("color").value<QColor>().rgba());
                    QCOMPARE(capture.pixelColor(qFloor(origin.x() + track->width()*dpr*0.9), y).rgba(),
                        track->property("color").value<QColor>().rgba());
                }
                if (qEnvironmentVariableIsSet("F4_PANEL_STATUS_CAPTURE"))
                    QVERIFY(capture.save(qEnvironmentVariable("F4_PANEL_STATUS_CAPTURE")
                        + QString("-%1-%2-%3.png").arg(windowWidth).arg(selected).arg(known)));
            }
        }
    }
    // Empty/full and missing capacity must be safe without a fabricated ratio.
    for (const int free : {-1048576, 0, 4194304, 8388608}) {
        status["freeSpace"] = free; status["freeSpaceKnown"] = true;
        panels[0] = status; shell["panels"] = panels; scene["shell"] = shell; fixture.shell.setScene(scene);
        QTRY_COMPARE(footer->property("usedFraction").toDouble(), free <= 0 ? 1.0 : 0.0);
        const auto trackWidth = fixture.item("panelStatusSpaceTrack-0")->width();
        QTRY_COMPARE(fixture.item("panelStatusSpaceFill-0")->width(), free <= 0 ? trackWidth : 0.0);
    }
    status["diskTotalSpace"] = 0;
    panels[0] = status; shell["panels"] = panels; scene["shell"] = shell; fixture.shell.setScene(scene);
    QTRY_VERIFY(!fixture.item("panelStatusSpaceTrack-0")->isVisible());
    QCOMPARE(footer->property("usedFraction").toDouble(), 0.0);
}

void F4QuickViewSurfaceTests::sortMenuLeavesStayOnPhysicalPixelGrid()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    auto state = panel(0, true);
    state.remove("entries");
    state["fileFieldDescriptors"] = QVariantList{
        QVariantMap{{"id", "exif.iso"}, {"title", "ISO"}},
        QVariantMap{{"id", "video.codec"}, {"title", "Video codec"}}};
    fixture.shell.deliverCompactPresentation({
        {"type", "scene_patch"}, {"side", 0}, {"panel", state}});
    auto *menu = fixture.window->findChild<QObject *>("panelSortMenu-0");
    QVERIFY(menu);
    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QTest::qWait(100);
    auto *content = menu->property("contentItem").value<QQuickItem *>();
    QVERIFY(content);
    QVERIFY(visualItemWithObjectName(content, "panelSortChoice-video.codec-0"));
    QList<QQuickItem *> pending{content};
    int checked = 0;
    while (!pending.isEmpty()) {
        auto *leaf = pending.takeLast();
        pending.append(leaf->childItems());
        const QByteArray type = leaf->metaObject()->className();
        if (leaf->isVisible() && (type.startsWith("QQuickText") || type.contains("Image")
                                  || leaf->objectName().startsWith("panelSortSeparator-"))) {
            QVERIFY(!leaf->objectName().isEmpty());
            verifyMenuLeaf(leaf, fixture.window);
            ++checked;
        }
    }
    QVERIFY(checked >= 18);
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    if (qEnvironmentVariableIsSet("F4_SORT_MENU_CAPTURE"))
        QVERIFY(capture.save(qEnvironmentVariable("F4_SORT_MENU_CAPTURE")));
    QVERIFY(QMetaObject::invokeMethod(menu, "close"));
}

void F4QuickViewSurfaceTests::quickSearchPaletteDefaultAndResetArePink()
{
    QuickViewFixture fixture(shellScene(), true, true);
    QVERIFY(fixture.window);
    const QColor pink(QStringLiteral("#c678dd"));
    const QColor initial = fixture.window->property("galleryQuickSearchMatchColor").value<QColor>();
    QVERIFY(fixture.window->setProperty("galleryQuickSearchMatchColor", QColor("#25a244")));
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "resetThemeToDefaults"));
    const QColor reset = fixture.window->property("galleryQuickSearchMatchColor").value<QColor>();
    QCOMPARE(reset, pink);
    QCOMPARE(initial, pink);
}

void F4QuickViewSurfaceTests::interfaceFontUpdatesChrome()
{
    const QFont original = QGuiApplication::font();
    const auto restore = qScopeGuard([&] { QGuiApplication::setFont(original); });
    auto scene = shellScene();
    auto shell = scene.value("shell").toMap();
    auto panels = shell.value("panels").toList();
    auto left = panels[0].toMap();
    left["title"] = left.value("path");
    panels[0] = left;
    shell["panels"] = panels;
    scene["shell"] = shell;
    scene.insert("keyBar", keyBarModel(12));
    scene.insert("workspaceTabs", QVariantMap{{"visible", true}, {"tabs", QVariantList{
        QVariantMap{{"id", "font-tab"}, {"text", "Font preview"}, {"number", 1}, {"active", true}}
    }}});
    scene.insert("dialogs", QVariantList{QVariantMap{
        {"id", "font-dialog"}, {"kind", "dialog"}, {"title", "Font preview"},
        {"x", 20}, {"y", 10}, {"w", 40}, {"h", 8}, {"children", QVariantList{}}
    }});
    QuickViewFixture fixture(scene, true, true, QStringLiteral("font-preview"));
    QVERIFY(fixture.window);
    fixture.window->resize(1200, 800);
    auto *fonts = fixture.window->property("typography").value<QObject *>();
    QVERIFY(fonts);
    for (const auto &family : {QString("Courier New"), QString("Helvetica")}) {
        fonts->setProperty("uiFamily", family);
        QTest::qWait(200);
        for (const auto &name : {"panelSortLabel-0", "pathBreadcrumb-0-text",
                                "key-bar-label-1", "key-bar-shortcut-1",
                                "semanticDialogTitle", "worktreeBranchLabel",
                                "workspace-tab-title-font-tab"}) {
            auto *leaf = visualItemWithObjectName(fixture.window->contentItem(), QString::fromLatin1(name));
            QVERIFY2(leaf, name);
            qInfo() << "[FIX:interface-font]" << name << family;
            QCOMPARE(leaf->property("font").value<QFont>().family(), family);
            const auto origin = leaf->mapToScene({});
            const auto dpr = fixture.window->devicePixelRatio();
            QVERIFY2(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < .01, name);
            QVERIFY2(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < .01, name);
            QCOMPARE(leaf->mapToScene({1, 0}) - origin, QPointF(1, 0));
            QCOMPARE(leaf->mapToScene({0, 1}) - origin, QPointF(0, 1));
        }
    }
    QVERIFY(fixture.window->grabWindow().save("/tmp/f4-interface-font-chrome.png"));
}

void F4QuickViewSurfaceTests::automaticColumnsFollowPanelFont()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    QQmlComponent component(&fixture.engine);
    component.setData(R"(
        import QtQuick
        import ZoinGallery
        Item {
            id: testPanel
            required property var host
            width: 1200
            property var galleryLayout: null
            property var metrics: host.galleryPresentationMetrics
            property real sizeWidth: fields.detailsColumnWidth(1)
            property real customWidth: fields.detailsColumnWidth(2)
            property real manualWidth: fields.detailsColumnWidth(3)
            GalleryFileFieldPresentation {
                id: fields
                panelRoot: testPanel
                devicePixelRatio: 1.75
                fileFieldDescriptors: []
                columnSchema: [
                    {role: "name", width: 50, autoWidth: true},
                    {role: "size", width: 14, autoWidth: true},
                    {role: "exif.iso", width: 12, autoWidth: true},
                    {role: "manual", width: 10}
                ]
            }
        }
    )", QUrl("qrc:/F4QtHost/qml/font-columns-test.qml"));
    QScopedPointer<QObject> object(component.createWithInitialProperties(
        {{"host", QVariant::fromValue(fixture.window)}}));
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *fonts = fixture.window->property("typography").value<QObject *>();
    QVERIFY(QMetaObject::invokeMethod(fonts, "setLinked", Q_ARG(QVariant, false)));
    fonts->setProperty("panelFamily", "Helvetica");
    fonts->setProperty("panelSize", 12);
    const auto smallSize = object->property("sizeWidth").toReal();
    const auto smallCustom = object->property("customWidth").toReal();
    const auto manual = object->property("manualWidth").toReal();
    fonts->setProperty("panelSize", 24);
    qInfo() << "[FIX:column-font]" << smallSize << object->property("sizeWidth");
    QVERIFY(object->property("sizeWidth").toReal() > smallSize);
    QVERIFY(object->property("customWidth").toReal() > smallCustom);
    QVERIFY(qAbs(object->property("manualWidth").toReal() - manual) < 1);
    const auto beforeFamily = object->property("sizeWidth").toReal();
    fonts->setProperty("panelFamily", "Courier New");
    QVERIFY(qAbs(object->property("sizeWidth").toReal() - beforeFamily) > 1);
    fonts->setProperty("uiSize", 12);
    QVERIFY(QMetaObject::invokeMethod(fonts, "setLinked", Q_ARG(QVariant, true)));
    const auto linkedWidth = object->property("sizeWidth").toReal();
    fonts->setProperty("uiSize", 24);
    QVERIFY(object->property("sizeWidth").toReal() > linkedWidth);
}

void F4QuickViewSurfaceTests::guiFontDefaultsAndResetFollowSystemSizes()
{
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl("qrc:/F4QtHost/qml/HostTypography.qml"));
    QScopedPointer<QObject> fonts(component.createWithInitialProperties({
        {"defaultUiFamily", "Helvetica"}, {"defaultUiSize", 12},
        {"defaultMonoFamily", "Menlo"}}));
    QVERIFY2(fonts, qPrintable(component.errorString()));
    QCOMPARE(fonts->property("uiSize").toInt(), 12);
    QCOMPARE(fonts->property("effectivePanelSize").toInt(), 12);
    QCOMPARE(fonts->property("effectiveMonoSize").toInt(), 12);
    QCOMPARE(fonts->property("platformMonoSize").toInt(), 12);
    QCOMPARE(fonts->property("effectiveMonoFamily").toString(), QString("Menlo"));
    fonts->setProperty("defaultUiSize", 15);
    QCOMPARE(fonts->property("uiSize").toInt(), 15);
    QCOMPARE(fonts->property("effectiveMonoSize").toInt(), 15);
    QVERIFY(QQmlProperty::write(fonts.data(), QStringLiteral("uiSize"), 21));
    fonts->setProperty("defaultUiSize", 16);
    QCOMPARE(fonts->property("uiSize").toInt(), 21);
    QCOMPARE(fonts->property("effectiveMonoSize").toInt(), 16);
    QVERIFY(QMetaObject::invokeMethod(fonts.data(), "resetFont", Q_ARG(QVariant, 0)));
    QCOMPARE(fonts->property("uiSize").toInt(), 16);
    QVERIFY(QMetaObject::invokeMethod(fonts.data(), "setLinked", Q_ARG(QVariant, false)));
    QVERIFY(QQmlProperty::write(fonts.data(), QStringLiteral("panelSize"), 24));
    QVERIFY(QMetaObject::invokeMethod(fonts.data(), "resetFont", Q_ARG(QVariant, 1)));
    fonts->setProperty("defaultUiSize", 18);
    QCOMPARE(fonts->property("uiSize").toInt(), 18);
    QCOMPARE(fonts->property("effectivePanelSize").toInt(), 18);
    QVERIFY(QQmlProperty::write(fonts.data(), QStringLiteral("monoSize"), 25));
    fonts->setProperty("defaultUiSize", 19);
    QCOMPARE(fonts->property("effectiveMonoSize").toInt(), 25);
    QVERIFY(QMetaObject::invokeMethod(fonts.data(), "resetFont", Q_ARG(QVariant, 2)));
    QCOMPARE(fonts->property("effectiveMonoSize").toInt(), 19);
    QVariant resetSnapshot;
    QVERIFY(QMetaObject::invokeMethod(fonts.data(), "snapshot", Q_RETURN_ARG(QVariant, resetSnapshot)));
    const QVariantMap resetValues = resetSnapshot.toMap();
    QVERIFY(resetValues.contains("monoSize"));
    QCOMPARE(resetValues.value("monoSize").toInt(), 0);
    fonts->setProperty("defaultUiSize", 20);
    QCOMPARE(fonts->property("effectiveMonoSize").toInt(), 20);
    QVERIFY(QMetaObject::invokeMethod(fonts.data(), "restore", Q_ARG(QVariant, resetSnapshot)));
    QCOMPARE(fonts->property("effectiveMonoSize").toInt(), 20);
    const QVariant defaults = QVariantMap{
        {"uiSize", 0}, {"panelSize", 0}, {"panelsLinked", false}};
    QVERIFY(QMetaObject::invokeMethod(fonts.data(), "restore", Q_ARG(QVariant, defaults)));
    fonts->setProperty("defaultUiSize", 19);
    QCOMPARE(fonts->property("uiSize").toInt(), 19);
    QCOMPARE(fonts->property("effectivePanelSize").toInt(), 19);
    QCOMPARE(fonts->property("effectiveMonoSize").toInt(), 19);
    const QVariant custom = QVariantMap{{"monoSize", 23}, {"monoFamily", "Courier New"}};
    QVERIFY(QMetaObject::invokeMethod(fonts.data(), "restore", Q_ARG(QVariant, custom)));
    fonts->setProperty("defaultUiSize", 21);
    QCOMPARE(fonts->property("effectiveMonoSize").toInt(), 23);
    QCOMPARE(fonts->property("effectiveMonoFamily").toString(), QString("Courier New"));
}

void F4QuickViewSurfaceTests::guiFontsLinkPersistAndPreview()
{
    const QFont originalFont = QGuiApplication::font();
    const auto restore = qScopeGuard([&] { QGuiApplication::setFont(originalFont); });
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    auto *fonts = fixture.window->property("typography").value<QObject *>();
    QVERIFY(fonts);
    QVERIFY(fonts->property("panelsLinked").toBool());
    fonts->setProperty("uiFamily", "Helvetica");
    fonts->setProperty("uiSize", 18);
    QCOMPARE(fonts->property("effectivePanelFamily").toString(), QString("Helvetica"));
    QCOMPARE(fonts->property("effectivePanelSize").toInt(), 18);
    for (const auto &family : {QString("Courier New"), QString("Helvetica")}) {
        fonts->setProperty("uiFamily", family);
        QTest::qWait(100);
        auto *label = fixture.item(QStringLiteral("panelSortLabel-0"));
        QVERIFY(label);
        qInfo() << "[FIX:interface-font]" << label->objectName() << family;
        QCOMPARE(label->property("font").value<QFont>().family(), family);
    }
    const qreal wide = fonts->property("extensionWidth").toReal();
    QVERIFY(QMetaObject::invokeMethod(fonts, "setLinked", Q_ARG(QVariant, false)));
    fonts->setProperty("uiSize", 22);
    QCOMPARE(fonts->property("effectivePanelSize").toInt(), 18);
    QCOMPARE(fonts->property("extensionWidth").toReal(), wide);
    fonts->setProperty("panelSize", 12);
    QVERIFY(fonts->property("extensionWidth").toReal() < wide);
    fonts->setProperty("monoSize", 20);
    QCOMPARE(fixture.window->property("guiMonospaceFontPixelSize").toInt(), 20);
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "saveThemeToPersistence"));
    const QString saved = fixture.themePersistence.theme().value("typography").toString();
    QVERIFY(QJsonDocument::fromJson(saved.toUtf8()).isObject());
    fonts->setProperty("uiSize", 10);
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
    QCOMPARE(fonts->property("uiSize").toInt(), 22);
    QCOMPARE(fonts->property("panelSize").toInt(), 12);
    QCOMPARE(fonts->property("monoSize").toInt(), 20);
    QVERIFY(!fonts->property("panelsLinked").toBool());
    QQmlComponent component(&fixture.engine, QUrl("qrc:/F4QtHost/qml/FontSettingsPage.qml"));
    QScopedPointer<QObject> object(component.createWithInitialProperties(
        {{"hostWindow", QVariant::fromValue(fixture.window)}}));
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *page = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(page);
    page->setParentItem(fixture.window->contentItem());
    page->setWidth(750);
    page->setHeight(600);
    QTest::qWait(100);
    for (int group = 0; group < 3; ++group) {
        for (const auto &prefix : {"fontSettingsFamily-", "fontSettingsSize-"}) {
            const QString name = QString(prefix) + QString::number(group);
            auto *combo = visualItemWithObjectName(page, name);
            QVERIFY(combo);
            combo->setProperty("currentIndex", 0);
            auto *popup = combo->property("popup").value<QObject *>();
            QVERIFY(popup);
            QVERIFY(QMetaObject::invokeMethod(popup, "open"));
            QTRY_VERIFY(popup->property("visible").toBool());
            QTest::qWait(200); // Popup positioning and enter transition must settle.
            for (int index = 0; index < qMin(3, combo->property("count").toInt()); ++index) {
                QQuickItem *label = nullptr;
                QTRY_VERIFY((label = visualItemWithObjectName(fixture.window->contentItem(),
                    name + "PopupItemText-" + QString::number(index))));
                QString expected;
                QVERIFY(QMetaObject::invokeMethod(combo, "textAt",
                    Q_RETURN_ARG(QString, expected), Q_ARG(int, index)));
                qInfo() << "[FIX:combo-text]" << name << index << label->property("text");
                QCOMPARE(label->property("text").toString(), expected);
                const QPointF origin = label->mapToScene({});
                const qreal dpr = fixture.window->devicePixelRatio();
                QVERIFY(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < .01);
                QVERIFY(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < .01);
                QCOMPARE(label->mapToScene({1, 0}) - origin, QPointF(1, 0));
                QCOMPARE(label->mapToScene({0, 1}) - origin, QPointF(0, 1));
            }
            QVERIFY(fixture.window->grabWindow().save(QDir::temp().filePath(name + "-popup.png")));
            QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        }
    }
    auto *link = visualItemWithObjectName(page, "fontSettingsLink-1");
    QVERIFY(link);
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        link->mapToScene(QPointF(link->width() / 2, link->height() / 2)).toPoint());
    QTRY_VERIFY(fonts->property("panelsLinked").toBool());
    auto *panelFamily = visualItemWithObjectName(page, "fontSettingsFamily-1");
    QVERIFY(panelFamily);
    QVERIFY(!panelFamily->isEnabled());
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
        link->mapToScene(QPointF(link->width() / 2, link->height() / 2)).toPoint());
    QTRY_VERIFY(!fonts->property("panelsLinked").toBool());
    QVERIFY(panelFamily->isEnabled());
    const qreal dpr = fixture.window->devicePixelRatio();
    for (int i = 0; i < 3; ++i) {
        for (const auto &prefix : {"fontSettingsPreview-", "fontSettingsTitle-"}) {
            auto *leaf = visualItemWithObjectName(page, QString(prefix) + QString::number(i));
            QVERIFY(leaf);
            const QPointF origin = leaf->mapToScene({});
            QVERIFY(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < .01);
            QVERIFY(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < .01);
            QCOMPARE(leaf->mapToScene({1, 0}) - origin, QPointF(1, 0));
            QCOMPARE(leaf->mapToScene({0, 1}) - origin, QPointF(0, 1));
        }
    }
    QVERIFY(fixture.window->grabWindow().save(QDir::temp().filePath("f4-font-settings.png")));
    fonts->setProperty("uiSize", 25);
    QVERIFY(QMetaObject::invokeMethod(page, "resetDraft"));
    QCOMPARE(fonts->property("uiSize").toInt(), 22);
    for (int role = 0; role < 3; ++role) {
        auto *reset = visualItemWithObjectName(page, "fontSettingsReset-" + QString::number(role));
        QVERIFY(reset && reset->isEnabled());
        const QString family = fonts->property(role == 2 ? "platformMonoFamily" : "defaultUiFamily").toString();
        QVERIFY(reset->property("toolTipText").toString().contains(family));
        auto *icon = visualItemWithObjectName(reset, reset->objectName() + "Icon");
        QVERIFY(icon && icon->isVisible());
        const auto origin = icon->mapToScene({});
        QVERIFY(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < .01);
        QVERIFY(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < .01);
        QCOMPARE(icon->mapToScene({1, 0}) - origin, QPointF(1, 0));
        QCOMPARE(icon->mapToScene({0, 1}) - origin, QPointF(0, 1));
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
            reset->mapToScene({reset->width() / 2, reset->height() / 2}).toPoint());
        const char *familyProperty = role == 0 ? "effectiveUiFamily" : role == 1 ? "effectivePanelFamily" : "effectiveMonoFamily";
        const char *sizeProperty = role == 0 ? "uiSize" : role == 1 ? "effectivePanelSize" : "effectiveMonoSize";
        QTRY_COMPARE(fonts->property(familyProperty).toString(), family);
        QCOMPARE(fonts->property(sizeProperty).toInt(), role == 2 ? fonts->property("platformMonoSize").toInt() : fonts->property("defaultUiSize").toInt());
        QTest::qWait(100);
    }
    QVERIFY(QMetaObject::invokeMethod(fonts, "setLinked", Q_ARG(QVariant, true)));
    QVERIFY(!visualItemWithObjectName(page, "fontSettingsReset-1")->isEnabled());
    QVERIFY(QMetaObject::invokeMethod(page, "resetDraft"));
    QCOMPARE(fonts->property("uiSize").toInt(), 22);
    QCOMPARE(fonts->property("monoSize").toInt(), 20);
    QVERIFY(!fonts->property("panelsLinked").toBool());
}

void F4QuickViewSurfaceTests::layoutDebugZonesDefaultOffAndToggle()
{
    QuickViewFixture fixture(shellScene(), true);
    QVERIFY(fixture.window);
    auto *paddingControls = fixture.item("galleryCellPaddingControl");
    QVERIFY(paddingControls);
    QVERIFY(!paddingControls->isVisible());
    QVERIFY(!fixture.item("galleryCellPaddingSlider"));
    ZoinGallery::RuntimeOptions options;
    options.persistentCache = false;
    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine, options);
    auto *session = runtime->createExternalSession("layout-debug-zones");
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    fixture.gallery.showPanel(QUrl("qrc:/F4QtHost/qml/GalleryPanelHost.qml"), session);
    QVERIFY(!fixture.window->property("galleryDebugLayoutZones").toBool());
    auto *shortcut = fixture.window->findChild<QObject *>("galleryDebugLayoutZonesShortcut");
    QVERIFY(shortcut);
    QVERIFY(!shortcut->property("autoRepeat").toBool());
    QList<QObject *> galleries;
    for (int side = 0; side < 2; ++side) {
        auto *content = fixture.item(QStringLiteral("galleryPanelContent-%1").arg(side));
        QVERIFY(content);
        QObject *host = nullptr;
        QTRY_VERIFY((host = content->property("item").value<QObject *>()));
        auto *gallery = host->property("galleryPanel").value<QObject *>();
        QVERIFY(gallery);
        galleries.append(gallery);
    }
    for (auto *gallery : galleries)
        QVERIFY(!gallery->property("debugLayoutZones").toBool());
    QVERIFY(QMetaObject::invokeMethod(shortcut, "activated"));
    QVERIFY(fixture.window->property("galleryDebugLayoutZones").toBool());
    QTRY_VERIFY(paddingControls->isVisible());
    QTRY_VERIFY(fixture.item("galleryCellPaddingSlider"));
    QTRY_VERIFY(fixture.item("galleryCellVerticalPaddingSlider"));
    QTRY_VERIFY(fixture.item("galleryCellCaptionSpacingSlider"));
    for (auto *gallery : galleries)
        QTRY_VERIFY(gallery->property("debugLayoutZones").toBool());
    QVERIFY(fixture.window->setProperty("galleryDebugLayoutZones", false));
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
    QVERIFY(fixture.window->property("galleryDebugLayoutZones").toBool());
    QVERIFY(QMetaObject::invokeMethod(shortcut, "activated"));
    QVERIFY(!fixture.window->property("galleryDebugLayoutZones").toBool());
    QTRY_VERIFY(!paddingControls->isVisible());
    QTRY_VERIFY(!fixture.item("galleryCellPaddingSlider"));
    for (auto *gallery : galleries)
        QTRY_VERIFY(!gallery->property("debugLayoutZones").toBool());
}

void F4QuickViewSurfaceTests::columnSeparatorsDefaultOff()
{
    auto scene = shellScene({}, 0);
    auto shell = scene.value("shell").toMap();
    auto left = panel(0, true);
    left.insert("galleryLayoutMode", "details");
    left.insert("galleryColumns", QVariantList{
        QVariantMap{{"key", "name"}, {"title", "Name"}, {"width", 300}},
        QVariantMap{{"key", "size"}, {"title", "Size"}, {"width", 100}},
    });
    shell.insert("panels", QVariantList{left, panel(1, false)});
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    QVERIFY(!fixture.window->property("showColumnSeparators").toBool());
    QVERIFY(fixture.window->setProperty("showColumnSeparators", true));
    QVERIFY(fixture.window->property("showColumnSeparators").toBool());
    QTRY_VERIFY(visualItemWithObjectName(fixture.window->contentItem(), "panelColumnSeparator-0-0"));
    auto *separator = visualItemWithObjectName(fixture.window->contentItem(), "panelColumnSeparator-0-0");
    auto *content = fixture.item(QStringLiteral("galleryPanelContent-0"));
    QVERIFY(content);
    const qreal inset = fixture.window->property("columnSeparatorVerticalMargin").toReal();
    QVERIFY(inset > 0);
    auto *vertical = visualItemWithObjectName(fixture.window->contentItem(), "panelHeaderVerticalSeparator-0-0");
    auto *horizontal = visualItemWithObjectName(fixture.window->contentItem(), "panelHeaderHorizontalSeparator-0");
    QVERIFY(vertical);
    QVERIFY(horizontal);
    for (const char *key : {"headerVerticalSeparatorSpacing", "headerHorizontalSeparatorSpacing", "columnSeparatorSpacing"})
        QVERIFY(fixture.window->property(key).toBool());
    QCOMPARE(separator->width(), fixture.window->property("separatorWidth").toReal());
    auto *panelDivider = visualItemWithObjectName(fixture.window->contentItem(), "panelSplitterLine");
    QVERIFY(panelDivider);
    QCOMPARE(panelDivider->width(), fixture.window->property("separatorWidth").toReal());
    for (const char *key : {"headerVerticalSeparatorSpacing", "headerHorizontalSeparatorSpacing", "columnSeparatorSpacing"})
        QVERIFY(fixture.window->setProperty(key, false));
    QCOMPARE(separator->y(), content->y());
    QCOMPARE(separator->height(), content->height());
    QCOMPARE(vertical->height(), vertical->parentItem()->height());
    QCOMPARE(horizontal->width(), horizontal->parentItem()->width());
    QVERIFY(fixture.window->setProperty("headerVerticalSeparatorSpacing", true));
    QTRY_COMPARE(vertical->height(), vertical->parentItem()->height() - 2 * inset);
    QCOMPARE(horizontal->width(), horizontal->parentItem()->width());
    QVERIFY(fixture.window->setProperty("headerHorizontalSeparatorSpacing", true));
    QTRY_COMPARE(horizontal->x(), inset);
    QTRY_COMPARE(horizontal->width(), horizontal->parentItem()->width() - 2 * inset);
    QCOMPARE(separator->height(), content->height());
    QVERIFY(fixture.window->setProperty("columnSeparatorSpacing", true));
    QTRY_COMPARE(separator->y(), content->y() + inset);
    QTRY_COMPARE(separator->height(), qMax(qreal(0), content->height() - 2 * inset));
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "saveThemeToPersistence"));
    for (const char *key : {"headerVerticalSeparatorSpacing", "headerHorizontalSeparatorSpacing", "columnSeparatorSpacing"})
        QVERIFY(fixture.window->setProperty(key, false));
    QTRY_COMPARE(separator->height(), content->height());
    QTRY_COMPARE(vertical->height(), vertical->parentItem()->height());
    QTRY_COMPARE(horizontal->width(), horizontal->parentItem()->width());
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
    for (const char *key : {"headerVerticalSeparatorSpacing", "headerHorizontalSeparatorSpacing", "columnSeparatorSpacing"})
        QVERIFY(fixture.window->property(key).toBool());
    QVERIFY(fixture.window->setProperty("showColumnSeparators", false));
    QVERIFY(!fixture.window->property("showColumnSeparators").toBool());
}

void F4QuickViewSurfaceTests::editableComboCompletesFontNames()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    QQmlComponent component(&fixture.engine);
    component.setData(R"(
        import QtQuick
        import "qrc:/F4QtHost/qml"
        F4EditableComboBox {
            objectName: "fontSearchTest"
            width: 260
            model: ["Arial", "Courier New", "Helvetica", "Monaco"]
        }
    )", QUrl("qrc:/F4QtHost/qml/font-search-test.qml"));
    QScopedPointer<QObject> object(component.createWithInitialProperties(
        {{"hostWindow", QVariant::fromValue(fixture.window)}}));
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *combo = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(combo);
    combo->setParentItem(fixture.window->contentItem());
    combo->setPosition({30, 40});
    QTest::qWait(100);
    auto *input = visualItemWithObjectName(combo, "fontSearchTestTextInput");
    QVERIFY(input);
    input->forceActiveFocus();
    QVERIFY(QMetaObject::invokeMethod(input, "selectAll"));
    for (const auto key : {Qt::Key_H, Qt::Key_E, Qt::Key_L})
        QTest::keyClick(fixture.window, key);
    QTRY_COMPARE(combo->property("editText").toString(), QString("helvetica"));
    QTest::keyClick(fixture.window, Qt::Key_Return);
    QTRY_COMPARE(combo->property("currentIndex").toInt(), 2);
    QCOMPARE(combo->property("currentText").toString(), QString("Helvetica"));
    QVERIFY(QMetaObject::invokeMethod(input, "selectAll"));
    for (const auto key : {Qt::Key_X, Qt::Key_X, Qt::Key_X})
        QTest::keyClick(fixture.window, key);
    QTest::keyClick(fixture.window, Qt::Key_Return);
    QCOMPARE(combo->property("currentIndex").toInt(), -1);
    const qreal dpr = fixture.window->devicePixelRatio();
    const QPointF origin = input->mapToScene({});
    QVERIFY(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < .01);
    QVERIFY(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < .01);
    QCOMPARE(input->mapToScene({1, 0}) - origin, QPointF(1, 0));
    QCOMPARE(input->mapToScene({0, 1}) - origin, QPointF(0, 1));
    QVERIFY(fixture.window->grabWindow().save(QDir::temp().filePath("f4-font-search.png")));
}

void F4QuickViewSurfaceTests::galleryCellPaddingTitleBarControlIsLiveAndPersisted()
{
    QuickViewFixture fixture(shellScene(), false, true);
    QVERIFY(fixture.window);
    QCOMPARE(fixture.window->property("galleryCellHorizontalPadding").toInt(), 4);
    QCOMPARE(fixture.window->property("galleryCellVerticalPadding").toInt(), 4);
    QCOMPARE(fixture.window->property("galleryCellCaptionSpacing").toInt(), 3);
    auto *captionSlider = fixture.item("galleryCellCaptionSpacingSlider");
    auto *captionLabel = fixture.item("galleryCellCaptionSpacingLabel");
    auto *captionValue = fixture.item("galleryCellCaptionSpacingValue");
    QVERIFY(captionSlider && captionLabel && captionValue);
    auto *verticalSlider = fixture.item("galleryCellVerticalPaddingSlider");
    auto *verticalLabel = fixture.item("galleryCellVerticalPaddingLabel");
    auto *verticalValue = fixture.item("galleryCellVerticalPaddingValue");
    QVERIFY(verticalSlider && verticalLabel && verticalValue);
    auto *slider = fixture.item("galleryCellPaddingSlider");
    auto *label = fixture.item("galleryCellPaddingLabel");
    auto *value = fixture.item("galleryCellPaddingValue");
    QVERIFY(slider && label && value);
    QTRY_VERIFY(slider->isVisible());
    QCOMPARE(slider->property("from").toInt(), 0);
    QCOMPARE(slider->property("to").toInt(), 32);
    slider->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_Right);
    QTRY_COMPARE(fixture.window->property("galleryCellHorizontalPadding").toInt(), 5);
    QCOMPARE(value->property("text").toString(), QString("5 px"));
    QCOMPARE(fixture.themePersistence.theme().value("galleryCellHorizontalPadding").toInt(), 5);
    QCOMPARE(fixture.window->property("panelColumnPadding").toInt(), 8);
    auto *metrics = fixture.window->property("galleryPresentationMetrics").value<QObject *>();
    QVERIFY(metrics);
    QCOMPARE(metrics->property("cellHorizontalPadding").toInt(), 5);
    QCOMPARE(metrics->property("cellVerticalPadding").toInt(), 4);
    verticalSlider->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_Right);
    QTRY_COMPARE(fixture.window->property("galleryCellVerticalPadding").toInt(), 5);
    QCOMPARE(verticalValue->property("text").toString(), QString("5 px"));
    QCOMPARE(metrics->property("cellVerticalPadding").toInt(), 5);
    QCOMPARE(fixture.themePersistence.theme().value("galleryCellVerticalPadding").toInt(), 5);
    QCOMPARE(fixture.window->property("galleryCellHorizontalPadding").toInt(), 5);
    captionSlider->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_Right);
    QTRY_COMPARE(fixture.window->property("galleryCellCaptionSpacing").toInt(), 4);
    QCOMPARE(captionValue->property("text").toString(), QString("4 px"));
    QCOMPARE(metrics->property("cellCaptionSpacing").toInt(), 4);
    QCOMPARE(fixture.themePersistence.theme().value("galleryCellCaptionSpacing").toInt(), 4);
    fixture.window->setProperty("galleryCellHorizontalPadding", 0);
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
    QCOMPARE(fixture.window->property("galleryCellHorizontalPadding").toInt(), 5);
    QCOMPARE(fixture.window->property("galleryCellVerticalPadding").toInt(), 5);
    QCOMPARE(fixture.window->property("galleryCellCaptionSpacing").toInt(), 4);
    fixture.themePersistence.setTheme({{"galleryCellHorizontalPadding", "999"},
                                       {"galleryCellVerticalPadding", "999"},
                                       {"galleryCellCaptionSpacing", "999"}});
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
    QCOMPARE(fixture.window->property("galleryCellHorizontalPadding").toInt(), 32);
    QCOMPARE(fixture.window->property("galleryCellVerticalPadding").toInt(), 32);
    QCOMPARE(fixture.window->property("galleryCellCaptionSpacing").toInt(), 32);
    fixture.themePersistence.setTheme({});
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
    QCOMPARE(fixture.window->property("galleryCellHorizontalPadding").toInt(), 4);
    QCOMPARE(fixture.window->property("galleryCellVerticalPadding").toInt(), 4);
    QCOMPARE(fixture.window->property("galleryCellCaptionSpacing").toInt(), 3);
    const qreal dpr = fixture.window->devicePixelRatio();
    auto *handle = slider->property("handle").value<QQuickItem *>();
    auto *track = slider->property("background").value<QQuickItem *>();
    QVERIFY(handle && track);
    QVERIFY(!track->childItems().isEmpty() && !track->childItems().first()->childItems().isEmpty());
    auto *trackRectangle = track->childItems().first()->childItems().first();
    auto *verticalHandle = verticalSlider->property("handle").value<QQuickItem *>();
    auto *verticalTrack = verticalSlider->property("background").value<QQuickItem *>();
    QVERIFY(verticalHandle && verticalTrack);
    QVERIFY(!verticalTrack->childItems().isEmpty()
        && !verticalTrack->childItems().first()->childItems().isEmpty());
    auto *verticalTrackRectangle = verticalTrack->childItems().first()->childItems().first();
    auto *captionHandle = captionSlider->property("handle").value<QQuickItem *>();
    auto *captionTrack = captionSlider->property("background").value<QQuickItem *>();
    QVERIFY(captionHandle && captionTrack);
    QVERIFY(!captionTrack->childItems().isEmpty()
        && !captionTrack->childItems().first()->childItems().isEmpty());
    auto *captionTrackRectangle = captionTrack->childItems().first()->childItems().first();
    for (auto *leaf : {label, value, handle, trackRectangle, verticalLabel,
                       verticalValue, verticalHandle, verticalTrackRectangle,
                       captionLabel, captionValue, captionHandle, captionTrackRectangle}) {
        const QPointF origin = leaf->mapToScene({});
        QVERIFY2(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < .01, qPrintable(leaf->objectName()));
        QVERIFY(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < .01);
        QVERIFY(qAbs(leaf->width() * dpr - qRound(leaf->width() * dpr)) < .01);
        QVERIFY(qAbs(leaf->height() * dpr - qRound(leaf->height() * dpr)) < .01);
        QCOMPARE(leaf->mapToScene({1, 0}) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToScene({0, 1}) - origin, QPointF(0, 1));
    }
    QVERIFY(!fixture.window->grabWindow().isNull());
}

void F4QuickViewSurfaceTests::columnPaddingPreviewAndPersistence()
{
    QuickViewFixture fixture(shellScene());
    QVERIFY(fixture.window);
    QCOMPARE(fixture.window->property("panelColumnPadding").toInt(), 8);
    QQmlComponent component(&fixture.engine, QUrl("qrc:/F4QtHost/qml/GuiSettingsPage.qml"));
    QScopedPointer<QObject> object(component.createWithInitialProperties({
        {"hostWindow", QVariant::fromValue(fixture.window)}}));
    QVERIFY2(object, qPrintable(component.errorString()));
    auto *page = qobject_cast<QQuickItem *>(object.data());
    QVERIFY(page);
    page->setParentItem(fixture.window->contentItem());
    page->setWidth(750);
    page->setHeight(900);
    fixture.window->resize(1000, 1000);
    QTest::qWait(100);
    auto *slider = visualItemWithObjectName(page, "themeColumnPaddingSlider");
    QVERIFY(slider);
    slider->forceActiveFocus();
    QTest::keyClick(fixture.window, Qt::Key_Right);
    QTRY_COMPARE(fixture.window->property("panelColumnPadding").toInt(), 9);
    QVERIFY(QMetaObject::invokeMethod(page, "resetDraft"));
    QCOMPARE(fixture.window->property("panelColumnPadding").toInt(), 8);
    fixture.window->setProperty("panelColumnPadding", 13);
    QVERIFY(QMetaObject::invokeMethod(page, "applyDraft"));
    fixture.window->setProperty("panelColumnPadding", 3);
    QVERIFY(QMetaObject::invokeMethod(fixture.window, "loadThemeFromPersistence"));
    QCOMPARE(fixture.window->property("panelColumnPadding").toInt(), 13);
    const qreal dpr = fixture.window->devicePixelRatio();
    for (const auto &name : {"themeColumnPaddingTitle", "themeColumnPaddingValue"}) {
        auto *leaf = visualItemWithObjectName(page, name);
        QVERIFY(leaf);
        const QPointF origin = leaf->mapToScene({});
        QVERIFY(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < .01);
        QVERIFY(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < .01);
        QCOMPARE(leaf->mapToScene({1, 0}) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToScene({0, 1}) - origin, QPointF(0, 1));
    }
    QVERIFY(fixture.window->grabWindow().save(QDir::temp().filePath("f4-column-padding.png")));
}

void F4QuickViewSurfaceTests::activeMenuBarOwnsNavigationWithoutPopup()
{
    QuickViewFixture fixture(shellScene({}, 0), true, true);
    QVERIFY(fixture.window);
    auto *loader = fixture.item("galleryPanelContent-0");
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    auto *host = qobject_cast<QQuickItem *>(loader->property("item").value<QObject *>());
    QVERIFY(host);
    host->forceActiveFocus();
    auto *grid = fixture.item<TestGrid>("vtuiGrid");
    QVERIFY(grid);
    const QVariantList items{QVariantMap{{"index", 0}, {"text", "Left"}},
                             QVariantMap{{"index", 1}, {"text", "Files"}}};
    for (int cycle = 0; cycle < 2; ++cycle) {
        fixture.shell.deliverCompactPresentation({{"menuBar", QVariantMap{
            {"active", true}, {"selected", 0}, {"items", items}}}});
        QTRY_VERIFY(fixture.item("panelMenuBar")->isVisible());
        grid->receivedKeys.clear();
        fixture.shell.clearActions();
        for (const auto key : {Qt::Key_Left, Qt::Key_Right, Qt::Key_Up, Qt::Key_Down})
            QTest::keyClick(fixture.window, key);
        QCOMPARE(grid->receivedKeys, QList<int>({Qt::Key_Left, Qt::Key_Right,
                                                Qt::Key_Up, Qt::Key_Down}));
        QVERIFY(!host->property("panelActive").toBool());
        QVERIFY(host->property("showCursor").toBool());
        for (const auto &action : fixture.shell.actions)
            QVERIFY(action.value("action").toString() != "panel.cursor");
        fixture.shell.deliverCompactPresentation({{"menuBar", QVariantMap{
            {"active", false}, {"selected", 0}, {"items", items}}}});
        QTRY_VERIFY(host->property("panelActive").toBool());
        QTRY_VERIFY(host->hasActiveFocus());
    }
}

void F4QuickViewSurfaceTests::dialogAccentPropagatesWithoutChangingNormalColors()
{
    auto scene = shellScene({}, 0);
    QVariantMap frame{{"id", "accent-scope"}, {"kind", "dialog"}, {"title", "Dialog"},
        {"modal", true}, {"x", 20}, {"y", 8}, {"w", 50}, {"h", 15},
        {"children", QVariantList{
            QVariantMap{{"id", "scope-button"}, {"kind", "button"}, {"text", "Button"}, {"hotkey", "b"}, {"focused", true}, {"x", 24}, {"y", 10}, {"w", 12}, {"h", 1}},
            QVariantMap{{"id", "scope-combo"}, {"kind", "comboBox"}, {"text", "Queue"}, {"dropdownOnly", true}, {"x", 24}, {"y", 12}, {"w", 30}, {"h", 1}},
            QVariantMap{{"id", "scope-edit"}, {"kind", "edit"}, {"text", "Text"}, {"x", 24}, {"y", 14}, {"w", 30}, {"h", 1}},
            QVariantMap{{"id", "scope-check"}, {"kind", "checkbox"}, {"text", "Checkbox"}, {"hotkey", "c"}, {"state", 1}, {"x", 24}, {"y", 16}, {"w", 30}, {"h", 1}}
        }}};
    QVariantMap sibling{{"id", "neutral-sibling"}, {"kind", "dialog"}, {"title", "Other dialog"},
        {"x", 2}, {"y", 2}, {"w", 25}, {"h", 6}, {"children", QVariantList{
            QVariantMap{{"id", "sibling-button"}, {"kind", "button"}, {"text", "Other"}, {"x", 4}, {"y", 4}, {"w", 12}, {"h", 1}}}}};
    scene["dialogs"] = QVariantList{sibling, frame};
    QuickViewFixture fixture(scene, false, true);
    QVERIFY(fixture.window);
    QCOMPARE(fixture.window->devicePixelRatio(), 1.75);
    auto *root = fixture.window->contentItem();
    QQuickItem *dialog = nullptr;
    QTRY_VERIFY((dialog = visualItemWithObjectName(root, "semanticDialog-accent-scope")));
    const QList<QPair<QString, QString>> samples{
        {"semanticDialog-accent-scope", "dialogBg"}, {"dialogMoveHandle", "dialogHeaderBg"},
        {"dialogWidget-scope-buttonButtonBackground", "controlBg"},
        {"dialogWidget-scope-comboComboBoxBackground", "controlBg"},
        {"dialogWidget-scope-editEditBackground", "controlPressedBg"},
        {"dialogWidget-scope-checkCheckBoxIndicator", "dialogAccent"}};
    QList<QColor> baseline;
    for (const auto &sample : samples) {
        auto *item = sample.first.startsWith("semanticDialog-") ? dialog : visualItemWithObjectName(dialog, sample.first);
        QVERIFY2(item, qPrintable(sample.first));
        baseline.append(item->property("color").value<QColor>());
        QCOMPARE(baseline.last(), fixture.window->property(sample.second.toUtf8().constData()).value<QColor>());
    }
    auto *otherButton = visualItemWithObjectName(root, "dialogWidget-sibling-buttonButtonBackground");
    QVERIFY(otherButton);
    const QColor otherBaseline = otherButton->property("color").value<QColor>();
    frame["isWarning"] = true;
    scene["dialogs"] = QVariantList{sibling, frame};
    fixture.shell.setScene(scene);
    QTest::qWait(180);
    for (const auto &sample : samples) {
        auto *item = sample.first.startsWith("semanticDialog-") ? dialog : visualItemWithObjectName(dialog, sample.first);
        QVERIFY(item);
        const QColor color = item->property("color").value<QColor>();
        QVERIFY2(color.red() > color.blue(), qPrintable(sample.first+" stayed "+color.name()));
    }
    QCOMPARE(fixture.window->property("controlBg").value<QColor>(), baseline[2]);
    QCOMPARE(otherButton->property("color").value<QColor>(), otherBaseline);
    const QString scopedAccent = dialog->property("accentColor").value<QColor>().name();
    for (const auto &name : {"dialogWidget-scope-buttonButtonText", "dialogWidget-scope-checkCheckBoxText"}) {
        auto *label = visualItemWithObjectName(dialog, name);
        QVERIFY(label);
        QVERIFY2(label->property("text").toString().contains("color=\""+scopedAccent+"\""), qPrintable(label->property("text").toString()));
    }
    for (const auto &name : {"dialogWidget-scope-buttonButtonText", "dialogWidget-scope-comboComboBoxText", "dialogWidget-scope-comboComboBoxIndicator", "dialogWidget-scope-editEditTextInput", "dialogWidget-scope-checkCheckBoxText", "dialogWidget-scope-checkCheckBoxCheckMark"}) {
        auto *leaf = visualItemWithObjectName(dialog, name);
        QVERIFY2(leaf && leaf->isVisible(), name);
        const auto origin = leaf->mapToScene(QPointF());
        for (qreal coordinate : {origin.x(), origin.y()})
            QVERIFY2(qAbs(coordinate*1.75-qRound(coordinate*1.75)) < .01, name);
        QCOMPARE(leaf->mapToScene(QPointF(1,0))-origin, QPointF(1,0));
        QCOMPARE(leaf->mapToScene(QPointF(0,1))-origin, QPointF(0,1));
    }
    auto menu = titledUserMenu(QString(), true);
    menu["presentation"] = "dropdown";
    menu["ownerId"] = "scope-combo";
    fixture.shell.setCommandMenus({menu});
    QQuickItem *popup = nullptr;
    QTRY_VERIFY((popup = visualItemWithObjectName(root, "semanticMenuPopup-user-menu")));
    QTRY_VERIFY(popup->isVisible());
    QVERIFY(popup->property("color").value<QColor>().red() > popup->property("color").value<QColor>().blue());
    auto *selectedRow = visualItemWithObjectName(root, "semanticMenuItem-user-menu-0");
    QVERIFY(selectedRow);
    QTRY_VERIFY(selectedRow->property("color").value<QColor>().red() > selectedRow->property("color").value<QColor>().blue());
    fixture.shell.setCommandMenus({});
    menu.remove("presentation");
    auto menuItems = menu.value("items").toList();
    auto firstItem = menuItems[0].toMap();
    firstItem["hotkey"] = "b";
    menuItems[0] = firstItem;
    menu["items"] = menuItems;
    fixture.shell.setCommandMenus({menu});
    QQuickItem *mnemonic = nullptr;
    QTRY_VERIFY((mnemonic = visualItemWithObjectName(root, "semanticMenuItemText-user-menu-0")));
    QTRY_VERIFY(mnemonic->property("text").toString().contains("color=\""+scopedAccent+"\""));
    fixture.shell.setCommandMenus({});
    QVERIFY(fixture.window->grabWindow().save(QDir::temp().filePath("f4-dialog-accent-175.png")));
    frame["isWarning"] = false;
    scene["dialogs"] = QVariantList{sibling, frame};
    fixture.shell.setScene(scene);
    QTest::qWait(180);
    for (int i = 0; i < samples.size(); ++i) {
        auto *item = samples[i].first.startsWith("semanticDialog-") ? dialog : visualItemWithObjectName(dialog, samples[i].first);
        QVERIFY(item);
        QCOMPARE(item->property("color").value<QColor>(), baseline[i]);
    }
    auto *normalButtonText = visualItemWithObjectName(dialog, "dialogWidget-scope-buttonButtonText");
    QVERIFY(normalButtonText);
    QVERIFY(normalButtonText->property("text").toString().contains("color=\""+fixture.window->property("dialogAccent").value<QColor>().name()+"\""));

    // Standard dialog buttons share the combo's stable border and hover fill,
    // including warning palettes and keyboard-focus highlighting.
    auto children = frame.value("children").toList();
    auto buttonModel = children[0].toMap();
    buttonModel["focused"] = false;
    children[0] = buttonModel;
    frame["children"] = children;
    for (bool warning : {false, true}) {
        frame["isWarning"] = warning;
        scene["dialogs"] = QVariantList{sibling, frame};
        fixture.shell.setScene(scene);
        QTest::qWait(120);
        auto *button = visualItemWithObjectName(dialog, "dialogWidget-scope-buttonButton");
        auto *combo = visualItemWithObjectName(dialog, "dialogWidget-scope-comboComboBox");
        QVERIFY(button && combo);
        auto *buttonBg = visualItemWithObjectName(dialog, "dialogWidget-scope-buttonButtonBackground");
        auto *comboBg = visualItemWithObjectName(dialog, "dialogWidget-scope-comboComboBoxBackground");
        QVERIFY(buttonBg && comboBg);
        QTest::mouseMove(fixture.window, QPoint(2, 2));
        QTRY_VERIFY(!button->property("hovered").toBool());
        const QColor border = comboBg->property("testBorderColor").value<QColor>();
        QTest::mouseMove(fixture.window, combo->mapToScene(QPointF(combo->width()/2, combo->height()/2)).toPoint());
        QTRY_VERIFY(combo->property("hovered").toBool());
        const QColor hoverFill = comboBg->property("color").value<QColor>();
        QTest::mouseMove(fixture.window, button->mapToScene(QPointF(button->width()/2, button->height()/2)).toPoint());
        QTRY_VERIFY(button->property("hovered").toBool());
        QTRY_COMPARE(buttonBg->property("color").value<QColor>(), hoverFill);
        QTRY_COMPARE(buttonBg->property("testBorderColor").value<QColor>(), border);
        button->setProperty("semanticFocus", true);
        combo->setProperty("semanticFocus", true);
        QTRY_COMPARE(buttonBg->property("testBorderColor").value<QColor>(), comboBg->property("testBorderColor").value<QColor>());
        button->setProperty("semanticFocus", false);
        combo->setProperty("semanticFocus", false);
        QVERIFY(fixture.window->grabWindow().save(QDir::temp().filePath(
            warning ? "f4-dialog-button-hover-warning-175.png" : "f4-dialog-button-hover-175.png")));
    }
}

void F4QuickViewSurfaceTests::deleteDialogIconStaysOnPixelGridAt175Percent()
{
    auto scene = shellScene({}, 0);
    scene["dialogs"] = QVariantList{QVariantMap{
        {"id", "delete-icon"}, {"kind", "dialog"}, {"title", "Delete"},
        {"isWarning", true}, {"bodyIcon", "trash-2"}, {"modal", true}, {"x", 20}, {"y", 8}, {"w", 50}, {"h", 12},
        {"children", QVariantList{
            QVariantMap{{"id", "icon-message"}, {"kind", "text"}, {"text", "Permanently delete"}, {"horizontalAlignment", "center"}, {"x", 35}, {"y", 10}, {"w", 18}, {"h", 1}},
            QVariantMap{{"id", "icon-note"}, {"kind", "text"}, {"text", "This action cannot be undone."}, {"horizontalAlignment", "center"}, {"x", 30}, {"y", 12}, {"w", 28}, {"h", 1}},
            QVariantMap{{"id", "icon-cancel"}, {"kind", "button"}, {"text", "Cancel"}, {"x", 39}, {"y", 14}, {"w", 10}, {"h", 1}},
            QVariantMap{{"id", "icon-mode"}, {"kind", "comboBox"}, {"text", "Queue"}, {"dropdownOnly", true}, {"horizontalAlignment", "center"}, {"x", 28}, {"y", 16}, {"w", 32}, {"h", 1}}
        }}}};
    QuickViewFixture fixture(scene, false, true);
    QVERIFY(fixture.window);
    const qreal dpr = fixture.window->devicePixelRatio();
    QCOMPARE(dpr, 1.75);
    auto *root = fixture.window->contentItem();
    auto *dialog = visualItemWithObjectName(root, "semanticDialog-delete-icon");
    QVERIFY(dialog);
    auto *icon = visualItemWithObjectName(dialog, "semanticDialogBodyIcon");
    QVERIFY2(icon && icon->isVisible(), "Delete confirmation must show a body icon");
    QTRY_COMPARE(icon->property("status").toInt(), 1);
    for (const QSize size : {QSize(901, 701), QSize(1101, 803)}) {
        fixture.window->resize(size);
        QTest::qWait(80);
        QRectF messageBounds;
        for (const auto &name : {"dialogWidget-icon-messageText", "dialogWidget-icon-noteText"}) {
            auto *text = visualItemWithObjectName(dialog, name);
            QVERIFY(text);
            const auto bounds = text->mapRectToItem(dialog, text->boundingRect());
            QCOMPARE(text->property("horizontalAlignment").toInt(), int(Qt::AlignLeft));
            const qreal expectedTextX = dialog->property("contentPadding").toReal()
                + icon->width() + dialog->property("bodyIconGap").toReal();
            QVERIFY2(qAbs(bounds.left()-expectedTextX) <= 1/dpr,
                     qPrintable(QString("%1 left=%2 expected=%3").arg(name).arg(bounds.left()).arg(expectedTextX)));
            messageBounds = messageBounds.isNull() ? bounds : messageBounds.united(bounds);
        }
        const auto iconBounds = icon->mapRectToItem(dialog, icon->boundingRect());
        auto *firstLine = visualItemWithObjectName(dialog, "dialogWidget-icon-messageText");
        QVERIFY(firstLine);
        // Text's ink bounds include font bearings; align its layout origin.
        const qreal messageTop = firstLine->mapToItem(dialog, QPointF()).y();
        const qreal iconTop = icon->mapToItem(dialog, QPointF()).y();
        QVERIFY2(qAbs(iconTop-messageTop) <= 1/dpr,
                 qPrintable(QString("Icon top=%1px, message origin=%2px")
                     .arg(iconTop*dpr).arg(messageTop*dpr)));
        QVERIFY(iconBounds.right() < messageBounds.left());
        QVERIFY(qAbs(iconBounds.left()-dialog->property("contentPadding").toReal()) <= 1/dpr);
        for (const auto &name : {"semanticDialogBodyIcon", "dialogWidget-icon-messageText", "dialogWidget-icon-noteText", "dialogWidget-icon-cancelButtonText", "dialogWidget-icon-modeComboBoxText", "dialogWidget-icon-modeComboBoxIndicator"}) {
            auto *leaf = visualItemWithObjectName(dialog, name);
            QVERIFY2(leaf && leaf->isVisible(), name);
            const auto origin = leaf->mapToScene(QPointF());
            for (qreal coordinate : {origin.x(), origin.y()})
                QVERIFY2(qAbs(coordinate*dpr-qRound(coordinate*dpr)) < .01, name);
            QCOMPARE(leaf->mapToScene(QPointF(1,0))-origin, QPointF(1,0));
            QCOMPARE(leaf->mapToScene(QPointF(0,1))-origin, QPointF(0,1));
        }
    }
    QVERIFY(fixture.window->grabWindow().save(QDir::temp().filePath("f4-delete-icon-175.png")));
}

void F4QuickViewSurfaceTests::warningDialogCentersControlsAt175Percent()
{
    auto scene = shellScene({}, 0);
    scene.insert("dialogs", QVariantList{QVariantMap{
        {"id", "warning-layout"}, {"kind", "dialog"}, {"title", "Delete"},
        {"isWarning", true}, {"modal", true}, {"x", 20}, {"y", 8}, {"w", 50}, {"h", 12},
        {"children", QVariantList{
            QVariantMap{{"id", "delete-message"}, {"kind", "text"}, {"text", "Permanently delete"}, {"horizontalAlignment", "center"}, {"x", 35}, {"y", 10}, {"w", 18}, {"h", 1}},
            QVariantMap{{"id", "delete-note"}, {"kind", "text"}, {"text", "This action cannot be undone."}, {"horizontalAlignment", "center"}, {"x", 30}, {"y", 12}, {"w", 28}, {"h", 1}},
            QVariantMap{{"id", "delete-yes"}, {"kind", "button"}, {"text", "Delete"}, {"x", 35}, {"y", 14}, {"w", 8}, {"h", 1}},
            QVariantMap{{"id", "delete-no"}, {"kind", "button"}, {"text", "Cancel"}, {"x", 45}, {"y", 14}, {"w", 8}, {"h", 1}},
            QVariantMap{{"id", "delete-mode"}, {"kind", "comboBox"}, {"text", "Queue"}, {"dropdownOnly", true}, {"horizontalAlignment", "center"}, {"x", 28}, {"y", 16}, {"w", 32}, {"h", 1}}
        }}}});
    QuickViewFixture fixture(scene, false, true);
    QVERIFY(fixture.window);
    QCOMPARE(fixture.window->devicePixelRatio(), 1.75);
    auto *root = fixture.window->contentItem();
    QQuickItem *dialog = nullptr;
    QTRY_VERIFY((dialog = visualItemWithObjectName(root, "semanticDialog-warning-layout")));
    const QColor normal = fixture.window->property("dialogBg").value<QColor>();
    const QColor warning = dialog->property("color").value<QColor>();
    QVERIFY2(warning != normal && warning.red() > warning.blue(), "Warning dialog must use its danger tint");
    for (int cycle = 0; cycle < 2; ++cycle) {
        if (cycle) QVERIFY(QMetaObject::invokeMethod(dialog, "setUserGeometry", Q_ARG(QVariant, 90), Q_ARG(QVariant, 70), Q_ARG(QVariant, 520), Q_ARG(QVariant, 350)));
        QTest::qWait(80);
        for (const QString &id : {"delete-message", "delete-note", "delete-mode"}) {
            auto *control = visualItemWithObjectName(dialog, "dialogWidget-"+id+"Root");
            QVERIFY(control);
            const QRectF bounds = control->mapRectToItem(dialog, control->boundingRect());
            QVERIFY2(qAbs(bounds.center().x()-dialog->width()/2) <= 1/1.75,
                     qPrintable(id+" center="+QString::number(bounds.center().x())+" expected="+QString::number(dialog->width()/2)));
        }
        auto *yes = visualItemWithObjectName(dialog, "dialogWidget-delete-yesRoot");
        auto *no = visualItemWithObjectName(dialog, "dialogWidget-delete-noRoot");
        QVERIFY(yes && no);
        const auto buttons = yes->mapRectToItem(dialog, yes->boundingRect()).united(no->mapRectToItem(dialog, no->boundingRect()));
        QVERIFY(qAbs(buttons.center().x()-dialog->width()/2) <= 1/1.75);
        for (const auto &name : {"semanticDialogTitle", "dialogWidget-delete-messageText", "dialogWidget-delete-noteText", "dialogWidget-delete-yesButtonText", "dialogWidget-delete-noButtonText", "dialogWidget-delete-modeComboBoxText", "dialogWidget-delete-modeComboBoxIndicator"}) {
            auto *leaf = visualItemWithObjectName(dialog, name);
            QVERIFY2(leaf && leaf->isVisible(), name);
            const auto origin = leaf->mapToItem(root, QPointF());
            for (qreal coordinate : {origin.x(), origin.y()})
                QVERIFY2(qAbs(coordinate*1.75-qRound(coordinate*1.75)) < .01, name);
            QCOMPARE(leaf->mapToItem(root, QPointF(1,0))-origin, QPointF(1,0));
            QCOMPARE(leaf->mapToItem(root, QPointF(0,1))-origin, QPointF(0,1));
        }
    }
    QVERIFY(fixture.window->grabWindow().save(QDir::temp().filePath("f4-warning-dialog-175.png")));
    auto dialogs = scene.value("dialogs").toList();
    auto neutral = dialogs[0].toMap();
    neutral["isWarning"] = false;
    dialogs[0] = neutral;
    scene["dialogs"] = dialogs;
    fixture.shell.setScene(scene);
    QTRY_COMPARE(dialog->property("color").value<QColor>(), normal);
}

void F4QuickViewSurfaceTests::modalDialogDoesNotDarkenBackground()
{
    auto scene = shellScene({}, 0);
    QuickViewFixture fixture(scene, false, true);
    QVERIFY(fixture.window);
    QTest::qWait(100);
    const auto before = fixture.window->grabWindow();
    QVERIFY(!before.isNull());
    scene.insert("dialogs", QVariantList{QVariantMap{
        {"id", "undimmed-dialog"}, {"kind", "dialog"},
        {"title", "Dialog"}, {"modal", true},
        {"x", 20}, {"y", 8}, {"w", 30}, {"h", 10}}});
    fixture.shell.setScene(scene);
    auto *root = fixture.window->contentItem();
    QQuickItem *dialog = nullptr;
    QTRY_VERIFY((dialog = visualItemWithObjectName(root, "semanticDialog-undimmed-dialog")));
    QTest::qWait(100);
    const QPoint point(fixture.window->width() - 20, fixture.window->height() / 2);
    QVERIFY(!QRectF(dialog->mapToItem(root, QPointF()), dialog->size()).contains(point));
    const auto after = fixture.window->grabWindow();
    QVERIFY(!after.isNull());
    const QPoint physical = (QPointF(point) * fixture.window->devicePixelRatio()).toPoint();
    QCOMPARE(after.pixelColor(physical), before.pixelColor(physical));
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, point);
    QCoreApplication::processEvents();
    QVERIFY(fixture.shell.actions.isEmpty());
    after.save("D:/Code/f4-zoin/artifacts/modal-no-dimming-175.png");
}

void F4QuickViewSurfaceTests::commandMenusKeepPanelCursorWhileBlockingInput()
{
    auto scene = shellScene({}, 0);
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    auto *loader = fixture.item("galleryPanelContent-0");
    QVERIFY(loader);
    QTRY_VERIFY(loader->property("item").value<QObject *>());
    auto *host = loader->property("item").value<QObject *>();
    QVERIFY(host->property("panelActive").toBool());
    QVERIFY(host->property("showCursor").toBool());
    const auto menu = titledUserMenu("Files", true);
    fixture.shell.clearActions();
    for (int cycle = 0; cycle < 2; ++cycle) {
        fixture.shell.setCommandMenus({menu});
        QTRY_VERIFY(visualItemWithObjectNamePrefix(fixture.window->contentItem(),
            "semanticMenuPopup-user-menu"));
        QVERIFY(!host->property("panelActive").toBool());
        QVERIFY2(host->property("showCursor").toBool(),
                 "command menu must suppress input without hiding the panel cursor");
        fixture.shell.setCommandMenus({});
        QTRY_VERIFY(host->property("panelActive").toBool());
        QVERIFY(host->property("showCursor").toBool());
        QCOMPARE(loader->property("item").value<QObject *>(), host);
    }
    // Dialogs and their nested menus keep the selection painted without
    // returning keyboard navigation to either panel.
    auto *otherLoader = fixture.item("galleryPanelContent-1");
    QVERIFY(otherLoader);
    auto *other = otherLoader->property("item").value<QObject *>();
    QVERIFY(other);
    scene.insert("dialogs", QVariantList{QVariantMap{
        {"id", "copy-dialog"}, {"kind", "dialog"},
        {"title", "Copy"}, {"modal", true},
        {"x", 2}, {"y", 2}, {"w", 30}, {"h", 10}}});
    fixture.shell.setScene(scene);
    QTRY_VERIFY(visualItemWithObjectName(fixture.window->contentItem(), "semanticDialog-copy-dialog"));
    for (const bool withMenu : {false, true, false}) {
        fixture.shell.setCommandMenus(withMenu ? QVariantList{menu} : QVariantList{});
        QCoreApplication::processEvents();
        QVERIFY(!host->property("panelActive").toBool());
        QVERIFY(host->property("showCursor").toBool());
        QVERIFY(!other->property("showCursor").toBool());
    }
    scene.insert("dialogs", QVariantList{});
    fixture.shell.setScene(scene);
    QTRY_VERIFY(host->property("panelActive").toBool());
    QVERIFY(host->property("showCursor").toBool());
    for (const auto &action : fixture.shell.actions)
        QVERIFY(action.value("action").toString() != "panel.cursor");
}

void F4QuickViewSurfaceTests::uriBreadcrumbKeepsSchemeTogetherAndNavigates()
{
    QuickViewFixture fixture(shellScene({}, 0), true, true);
    QVERIFY(fixture.window);
    fixture.window->resize(1800, 640);
    auto *control = fixture.item("panelPathTitle-0");
    QVERIFY(control);
    // The software renderer cannot render the optional shader fade mask.
    control->setProperty("breadcrumbMaskEnabled", false);
    const QString path = "registry://HKEY_LOCAL_MACHINE/SOFTWARE";
    control->setProperty("text", path);
    control->setProperty("navigationPath", path);
    QQuickItem *root = nullptr;
    QTRY_VERIFY((root = visualItemWithObjectNamePrefix(control, "pathBreadcrumbRoot-text")));
    QTRY_COMPARE(root->property("text").toString(), QString("registry://"));
    QTest::qWait(100);
    for (int i = -1; i < 2; ++i) {
        const QString id = i < 0 ? "pathBreadcrumbRoot" : QString("pathBreadcrumb-%1").arg(i);
        const QString label = i < 0 ? "registry://" : i == 0 ? "HKEY_LOCAL_MACHINE" : "SOFTWARE";
        auto *text = visualItemWithObjectNamePrefix(control, id + "-text");
        QVERIFY(text);
        QCOMPARE(text->property("text").toString(), label);
        for (const QString &suffix : {"-text", "-separator"}) {
            auto *leaf = visualItemWithObjectNamePrefix(control, id + suffix);
            QVERIFY(leaf);
            if (!leaf->isVisible()) continue;
            const auto origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
            const auto physical = origin * fixture.window->devicePixelRatio();
            QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < .001 && qAbs(physical.y() - qRound64(physical.y())) < .001,
                     qPrintable(QString("%1 %2,%3").arg(leaf->objectName()).arg(physical.x()).arg(physical.y())));
            QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0)) - origin, QPointF(1,0));
            QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1)) - origin, QPointF(0,1));
        }
        fixture.shell.clearActions();
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
            text->mapToItem(fixture.window->contentItem(), QPointF(text->width()/2, text->height()/2)).toPoint());
        QTRY_COMPARE(fixture.shell.actions.size(), 1);
        QCOMPARE(fixture.shell.actions[0].value("path").toString(), i < 0 ? QString("registry://")
                 : i == 0 ? QString("registry://HKEY_LOCAL_MACHINE") : path);
    }
    QVERIFY(!visualItemWithObjectNamePrefix(control, "pathBreadcrumb-2-text"));
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    capture.save("D:/Code/f4-zoin/.diagnostics/uri-breadcrumb-175.png");
    for (const QString &prefix : {"registry://", "sftp://", "custom+v1.test://"}) {
        control->setProperty("text", prefix);
        control->setProperty("navigationPath", "");
        QCoreApplication::processEvents();
        QCOMPARE(root->property("text").toString(), prefix);
        fixture.shell.clearActions();
        QVERIFY(QMetaObject::invokeMethod(control, "folderClicked", Q_ARG(QVariant, QVariant(""))));
        QCOMPARE(fixture.shell.actions.last().value("path").toString(), prefix);
    }
}

void F4QuickViewSurfaceTests::deviceBreadcrumbLabelsPreserveCanonicalNavigationAt175Percent_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("title");
    QTest::addColumn<QString>("rootLabel");
    QTest::addColumn<QString>("icon");
    QTest::addColumn<QStringList>("children");
    QTest::newRow("ai-root")
        << QString("ai://") << QString("ai://")
        << QString("AI") << QString("sparkles") << QStringList{};
    QTest::newRow("ai-child")
        << QString("ai://ctx/nested") << QString("ai://ctx/nested")
        << QString("AI") << QString("sparkles") << QStringList{"ctx", "nested"};
    QTest::newRow("android-manager")
        << QString("android://") << QString("Android devices")
        << QString("Android") << QString("android-logo") << QStringList{};
    QTest::newRow("ios-manager")
        << QString("ios://") << QString("Apple mobile devices")
        << QString("iOS") << QString("apple-logo") << QStringList{};
    QTest::newRow("netfox-manager")
        << QString("net://") << QString("net://")
        << QString("Network") << QString("network") << QStringList{};
    QTest::newRow("android-child")
        << QString("android://Pixel 3/sdcard/DCIM")
        << QString("android://Pixel 3/sdcard/DCIM")
        << QString("Android") << QString("android-logo")
        << QStringList{"Pixel 3", "sdcard", "DCIM"};
    QTest::newRow("ios-child")
        << QString::fromUtf8("ios://Alexander’s iPhone/DCIM/100APPLE")
        << QString::fromUtf8("ios://Alexander’s iPhone/DCIM/100APPLE")
        << QString("iOS") << QString("apple-logo")
        << QStringList{QString::fromUtf8("Alexander’s iPhone"), "DCIM", "100APPLE"};
}

void F4QuickViewSurfaceTests::deviceBreadcrumbLabelsPreserveCanonicalNavigationAt175Percent()
{
    QFETCH(QString, path);
    QFETCH(QString, title);
    QFETCH(QString, rootLabel);
    QFETCH(QString, icon);
    QFETCH(QStringList, children);
    auto scene = shellScene({}, 0);
    auto shell = scene.value("shell").toMap();
    auto panels = shell.value("panels").toList();
    auto panel = panels[0].toMap();
    panel.insert("path", path);
    panel.insert("title", title);
    panel.insert("pathIcon", icon);
    panels[0] = panel;
    shell.insert("panels", panels);
    scene.insert("shell", shell);
    QuickViewFixture fixture(scene, true, true);
    QVERIFY(fixture.window);
    fixture.window->resize(1800, 640);
    const qreal dpr = fixture.window->devicePixelRatio();
    QVERIFY2(qAbs(dpr - 1.75) < .001, "Run with QT_SCALE_FACTOR=1.75");
    auto *control = fixture.item("panelPathTitle-0");
    QVERIFY(control);
    control->setProperty("breadcrumbMaskEnabled", false);
    auto *content = fixture.window->contentItem();
    QQuickItem *root = nullptr;
    QTRY_VERIFY((root = visualItemWithObjectNamePrefix(control, "pathBreadcrumbRoot-text")));
    QTest::qWait(100);
    QImage capture;
    QTRY_VERIFY_WITH_TIMEOUT(!(capture = fixture.window->grabWindow()).isNull(), 3000);
    QVERIFY(capture.save("/tmp/f4-device-breadcrumb-175.png"));

    const auto verifyLeaf = [content, dpr](QQuickItem *leaf) {
        QVERIFY(leaf);
        QVERIFY(leaf->isVisible());
        const QPointF origin = leaf->mapToItem(content, QPointF());
        const QPointF physical = origin * dpr;
        QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < .001
                     && qAbs(physical.y() - qRound64(physical.y())) < .001,
                 qPrintable(QString("%1 scene origin = (%2, %3) physical px")
                     .arg(leaf->objectName()).arg(physical.x(), 0, 'f', 6)
                     .arg(physical.y(), 0, 'f', 6)));
        QCOMPARE(leaf->mapToItem(content, QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToItem(content, QPointF(0, 1)) - origin, QPointF(0, 1));
    };
    auto *driveIcon = fixture.item("panelDriveButtonIcon-0");
    QVERIFY(driveIcon);
    QVERIFY2(driveIcon->property("source").toUrl().toString().contains(icon),
             qPrintable(driveIcon->property("source").toUrl().toString()));
    verifyLeaf(driveIcon);
    QCOMPARE(control->property("navigationPath").toString(), path);
    QCOMPARE(root->property("text").toString(), rootLabel);
    const QString scheme = path.left(path.indexOf("://") + 3);
    for (int index = -1; index < children.size(); ++index) {
        const QString id = index < 0 ? "pathBreadcrumbRoot"
                                     : QString("pathBreadcrumb-%1").arg(index);
        auto *text = visualItemWithObjectNamePrefix(control, id + "-text");
        QVERIFY(text);
        QCOMPARE(text->property("text").toString(), index < 0 ? rootLabel : children[index]);
        verifyLeaf(text);
        auto *separator = visualItemWithObjectNamePrefix(control, id + "-separator");
        QVERIFY(separator);
        if (separator->isVisible())
            verifyLeaf(separator);
        fixture.shell.clearActions();
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
            text->mapToItem(content, QPointF(text->width() / 2, text->height() / 2)).toPoint());
        QTRY_COMPARE(fixture.shell.actions.size(), 1);
        QCOMPARE(fixture.shell.actions[0].value("action").toString(), QString("panel.navigatePath"));
        QCOMPARE(fixture.shell.actions[0].value("path").toString(),
                 scheme + children.mid(0, index + 1).join('/'));
    }
    QVERIFY(!visualItemWithObjectNamePrefix(control,
        QString("pathBreadcrumb-%1-text").arg(children.size())));
    control->setProperty("editMode", true);
    auto *field = visualItemWithObjectNamePrefix(control, "pathField");
    QVERIFY(field);
    QTRY_COMPARE(field->property("text").toString(), path);
    QTest::qWait(50);
    const auto editCapture = fixture.window->grabWindow();
    QVERIFY(!editCapture.isNull());
    verifyLeaf(field);
    QVERIFY(editCapture.save("/tmp/f4-device-path-editor-175.png"));
    QCOMPARE(control->property("navigationPath").toString(), path);
    if (!QTest::currentTestFailed()) {
        qInfo().noquote() << "[FIX:device-breadcrumb] scheme=" + scheme
                         << "rootLabel=" + rootLabel << "dpr=" << dpr;
    }
}

void F4QuickViewSurfaceTests::typedPathRevealsFileAt175Percent()
{
    auto scene = shellScene({}, 0);
    auto shell = scene.value("shell").toMap();
    auto panels = shell.value("panels").toList();
    auto left = panels[0].toMap();
    constexpr int fileIndex = 110;
    const QString entryId = QStringLiteral("entry-110");
    left["cursor"] = fileIndex;
    left["cursorEntryId"] = entryId;
    left["galleryLayoutMode"] = QStringLiteral("details");
    left["path"] = QStringLiteral("D:/Media");
    panels[0] = left;
    shell["panels"] = panels;
    scene["shell"] = shell;
    QuickViewFixture fixture(scene, true);
    QVERIFY(fixture.window);
    QCOMPARE(fixture.window->devicePixelRatio(), qreal(1.75));

    ZoinGallery::RuntimeOptions options;
    options.persistentCache = false;
    auto *runtime = ZoinGallery::GalleryRuntime::install(&fixture.engine, options);
    QVERIFY(runtime);
    const auto shutdown = qScopeGuard([&] { runtime->shutdown(); });
    auto *session = runtime->createExternalSession("path-input");
    QVERIFY(session->applyExternalCatalog(fileEntries(120), 1));
    QVERIFY(session->applyExternalState(entryId, fileIndex, {}, 1));
    fixture.gallery.showPanel(QUrl("qrc:/F4QtHost/qml/GalleryPanelHost.qml"), session);
    auto *panelContent = fixture.item("galleryPanelContent-0");
    QVERIFY(panelContent);
    QQuickItem *gallery = nullptr;
    QTRY_VERIFY((gallery = visualItemWithObjectName(panelContent, "embeddedGalleryPanel")));
    auto *layout = gallery->property("galleryLayout").value<QQuickItem *>();
    QVERIFY(layout);
    QTRY_COMPARE(layout->property("count").toInt(), 120);
    auto *viewport = gallery->property("viewportController").value<QObject *>();
    QVERIFY(viewport);
    QRectF cursor;
    QVERIFY(QMetaObject::invokeMethod(layout, "indexGeometry",
                                     Q_RETURN_ARG(QRectF, cursor), Q_ARG(int, fileIndex)));
    QVERIFY(cursor.isValid() && cursor.top() > layout->height());

    // Simulate scrolling away from the cursor before re-entering its file path.
    QVERIFY(QMetaObject::invokeMethod(viewport, "setPanelContentY",
                                     Q_ARG(QVariant, QVariant(0)), Q_ARG(QVariant, QVariant(true)),
                                     Q_ARG(QVariant, QVariant(false))));
    QTRY_COMPARE(layout->property("contentY").toReal(), qreal(0));
    auto *control = fixture.item("panelPathTitle-0");
    QVERIFY(control);
    QVERIFY(control->setProperty("editMode", true));
    auto *field = visualItemWithObjectNamePrefix(control, "pathField");
    QVERIFY(field);
    QTRY_VERIFY(field->hasActiveFocus());
    const QString input = QStringLiteral(" \"/D:/Media\\file-110.txt\" ");
    QVERIFY(field->setProperty("text", input));
    fixture.shell.clearActions();
    QTest::keyClick(fixture.window, Qt::Key_Return);
    QTRY_VERIFY(!control->property("editMode").toBool());

    left["cursorRevealRevision"] = 1;
    panels[0] = left;
    shell["panels"] = panels;
    scene["shell"] = shell;
    fixture.shell.setScene(scene);
    const auto cursorVisible = [&] {
        const qreal top = layout->property("contentY").toReal();
        return cursor.top() >= top && cursor.bottom() <= top + layout->height();
    };
    QTRY_VERIFY_WITH_TIMEOUT(cursorVisible(), 2000);
    QCOMPARE(session->cursorEntryId(), entryId);
    const auto sent = std::find_if(fixture.shell.actions.cbegin(), fixture.shell.actions.cend(),
        [](const QVariantMap &action) { return action.value("action") == "panel.navigatePath"; });
    QVERIFY(sent != fixture.shell.actions.cend());
    QCOMPARE(sent->value("path").toString(), input);
    QCOMPARE(sent->value("typed").toBool(), true);
    QDir().mkpath(QStringLiteral(".diagnostics"));
    QVERIFY(fixture.window->grabWindow().save(QStringLiteral(".diagnostics/panel-typed-path-175.png")));
}

void F4QuickViewSurfaceTests::pluginPathIconFollowsPanelOnPhysicalGrid()
{
    auto sceneWithIcon = [](const QString &icon) {
        auto scene = shellScene({}, 0);
        auto shell = scene.value("shell").toMap();
        auto panels = shell.value("panels").toList();
        auto panel = panels[0].toMap();
        panel.insert("pathIcon", icon);
        panel.insert("path", "registry://HKEY_LOCAL_MACHINE/SOFTWARE");
        panel.insert("title", "registry://HKEY_LOCAL_MACHINE/SOFTWARE");
        panels[0] = panel; shell.insert("panels", panels); scene.insert("shell", shell);
        return scene;
    };
    QuickViewFixture fixture(sceneWithIcon("blocks"), true, true);
    QVERIFY(fixture.window);
    fixture.window->resize(1800, 640);
    auto *control = fixture.item("panelPathTitle-0");
    QVERIFY(control);
    control->setProperty("breadcrumbMaskEnabled", false);
    for (const QString &name : {"blocks", "android-logo", "apple-logo", "cloud", "network", "archive", "plug", ""}) {
        fixture.shell.setScene(sceneWithIcon(name));
        QTest::qWait(80);
        auto *leaf = fixture.item("panelDriveButtonIcon-0");
        QVERIFY(leaf);
        QVERIFY2(leaf->property("source").toUrl().toString().contains(name.isEmpty() ? "hard-drive" : name),
                 qPrintable(leaf->property("source").toUrl().toString()));
        const auto origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
        const auto physical = origin * fixture.window->devicePixelRatio();
        QVERIFY2(qAbs(physical.x()-qRound64(physical.x()))<.001 && qAbs(physical.y()-qRound64(physical.y()))<.001,
            qPrintable(QString("%1 %2,%3").arg(name).arg(physical.x()).arg(physical.y())));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin,QPointF(1,0));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin,QPointF(0,1));
        QVERIFY(qAbs(leaf->width()*fixture.window->devicePixelRatio()-qRound64(leaf->width()*fixture.window->devicePixelRatio()))<.001);
        if (name == "blocks" || name == "android-logo") {
            auto capture = fixture.window->grabWindow();
            QVERIFY(!capture.isNull());
            capture.save("D:/Code/f4-zoin/.diagnostics/path-icon-"+name+"-175.png");
        }
    }
}

void F4QuickViewSurfaceTests::attributesFirstVisibleFrameUsesSavedGeometry()
{
    auto scene = shellScene();
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    fixture.window->resize(1200, 1000);
    QTest::qWait(50);
    const auto dpr = fixture.window->devicePixelRatio();
    if (qEnvironmentVariable("QT_SCALE_FACTOR") == "1.75")
        QCOMPARE(dpr, 1.75);
    const QSizeF saved(964.0 / 1.75, 1228.0 / 1.75);
    QVERIFY(fixture.dialogGeometry.saveDialogSize("Attributes", saved.width(), saved.height()));
    const auto snap = [dpr](qreal value) { return qRound64(value * dpr) / dpr; };
    auto *root = fixture.window->contentItem();
    for (const auto &id : {QStringLiteral("attrs"), QStringLiteral("attrs-reopened"), QStringLiteral("attrs-narrow")}) {
        // A size saved before Current was added can be below today's minimum.
        const bool narrow = id == "attrs-narrow";
        if (narrow)
            QVERIFY(fixture.dialogGeometry.saveDialogSize("Attributes", 250, saved.height()));
        const QVariantMap dialog{{"id", id}, {"kind", "dialog"}, {"layout", "attributes"},
            {"title", "Attributes"}, {"w", 60}, {"h", 26}, {"children", QVariantList{
                QVariantMap{{"id", "name"}, {"kind", "text"}, {"text", "File: sample"}, {"x", 1}, {"y", 1}},
                QVariantMap{{"id", "set"}, {"kind", "button"}, {"text", "Set"}, {"x", 1}, {"y", 24}}}}};
        const auto name = "semanticDialog-" + id;
        QList<QRectF> frames;
        const auto inspect = [&] {
            auto *surface = visualItemWithObjectName(root, name);
            if (surface && surface->isVisible() && surface->opacity() > 0)
                frames.append(surface->mapRectToItem(root, surface->boundingRect()));
        };
        const auto connection = QObject::connect(fixture.window, &QQuickWindow::afterAnimating,
                                                fixture.window, inspect);
        scene["dialogs"] = QVariantList{dialog};
        fixture.shell.setScene(scene);
        inspect(); // Observe the initial layout before deferred callbacks can replace it.
        QTest::qWait(100);
        QObject::disconnect(connection);
        QVERIFY(!frames.isEmpty());
        QVERIFY(!fixture.window->grabWindow().isNull());
        inspect();
        const auto width = narrow ? snap(320) : snap(saved.width());
        const auto height = snap(saved.height());
        const QRectF expected(snap((fixture.window->width() - width) / 2),
                              snap((fixture.window->height() - height) / 2), width, height);
        for (const auto &rect : frames)
            QCOMPARE(rect, expected);
        scene["dialogs"] = QVariantList{};
        fixture.shell.setScene(scene);
        QTRY_VERIFY(!visualItemWithObjectName(root, name));
    }
}

void F4QuickViewSurfaceTests::mediaInfoReportShowsAndScrollsAt175Percent()
{
    const QString path = qEnvironmentVariable("F4_MEDIAINFO_REPORT_SCENE");
    if (path.isEmpty()) QSKIP("Generate the MediaInfo Go report scene first");
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto node = QJsonDocument::fromJson(file.readAll()).toVariant().toMap();
    const auto report = node.value("children").toList().first().toMap();
    const QString prefix = "dialogWidget-" + report.value("id").toString();
    auto scene = shellScene();
    scene["dialogs"] = QVariantList{node};
    QuickViewFixture fixture(scene);
    QVERIFY(fixture.window);
    fixture.window->resize(1300, 1000);
    QTest::qWait(150);
    auto *root = fixture.window->contentItem();
    const qreal dpr = fixture.window->devicePixelRatio();
    QCOMPARE(dpr, 1.75);
    auto *list = visualItemWithObjectName(root, prefix + "ListView");
    QVERIFY(list && list->isVisible());
    QCOMPARE(list->property("count").toInt(), 105);
    QVERIFY(list->property("contentHeight").toReal() > list->height());
    auto *title = visualItemWithObjectName(root, prefix + "ListItemText-1");
    QVERIFY(title);
    QCOMPARE(title->property("text").toString(), QString("A&B <movie>"));
    QCOMPARE(title->property("textFormat").toInt(), 0); // Text.PlainText
    auto *field = visualItemWithObjectName(root, prefix + "ListItemFieldText-1");
    auto *format = visualItemWithObjectName(root, prefix + "ListItemText-4");
    auto *section = visualItemWithObjectName(root, prefix + "ListItemText-0");
    QVERIFY(field && field->isVisible() && format && section);
    QCOMPARE(field->property("text").toString(), QString("Title"));
    QCOMPARE(field->opacity(), 0.75);
    QCOMPARE(title->mapToItem(root, QPointF{}).x(), format->mapToItem(root, QPointF{}).x());
    QVERIFY(title->mapToItem(root, QPointF{}).x() > field->mapToItem(root, QPointF{}).x());
    QCOMPARE(section->mapToItem(root, QPointF{}).x(), field->mapToItem(root, QPointF{}).x());
    auto *scrollBar = visualItemWithObjectName(root, prefix + "ListScrollBar");
    QVERIFY(scrollBar && scrollBar->isVisible());
    auto *dialog = visualItemWithObjectName(root, "semanticDialog-" + node.value("id").toString());
    QVERIFY(dialog);
    auto *body = visualItemWithObjectName(dialog, "dialogBody");
    auto footer = node.value("children").toList().last().toMap();
    auto *button = visualItemWithObjectName(dialog, "dialogWidget-" + footer.value("id").toString() + "Root");
    QVERIFY(body && button);
    const QRectF viewport = list->mapRectToItem(body, list->boundingRect());
    const qreal footerGap = button->mapToItem(body, QPointF()).y() - viewport.bottom();
    QVERIFY2(qAbs(viewport.top()) <= 1 / dpr && footerGap >= 0 && footerGap <= 24,
             qPrintable(QString("report top gap %1, footer gap %2").arg(viewport.top()).arg(footerGap)));
    const auto checkReportFits = [&] {
        auto *body = visualItemWithObjectName(dialog, "dialogBody");
        auto *button = visualItemWithObjectName(dialog, "dialogWidget-" + footer.value("id").toString() + "Root");
        QVERIFY(body && button);
        QCOMPARE(body->property("contentHeight").toReal(), body->height());
        QVERIFY(!visualItemWithObjectName(body, "dialogBodyScrollBar")->isVisible());
        const auto listBounds = list->mapRectToItem(body, list->boundingRect());
        const auto footerBounds = button->mapRectToItem(body, button->boundingRect());
        QVERIFY(listBounds.top() >= -1 / dpr && listBounds.bottom() <= footerBounds.top());
        QVERIFY(footerBounds.bottom() <= body->height());
        const auto padding = dialog->property("contentPadding").toReal();
        QVERIFY(qAbs(body->width() - listBounds.right() - padding) <= 1 / dpr);
    };
    const auto checkLeaves = [&] {
        int leaves = 0;
        const auto inspect = [&](auto &&self, QQuickItem *item) -> void {
            if (item->isVisible() && (item->property("renderType").isValid()
                                     || item->property("sourceSize").isValid())) {
                ++leaves;
                QVERIFY(!item->objectName().isEmpty());
                const auto origin = item->mapToItem(root, QPointF{});
                const QString detail = QString("%1 physical=(%2,%3)").arg(item->objectName())
                    .arg(origin.x()*dpr,0,'f',6).arg(origin.y()*dpr,0,'f',6);
                QVERIFY2(qAbs(origin.x()*dpr-qRound(origin.x()*dpr))<.001, qPrintable(detail));
                QVERIFY2(qAbs(origin.y()*dpr-qRound(origin.y()*dpr))<.001, qPrintable(detail));
                QCOMPARE(item->mapToItem(root,QPointF(1,0))-origin,QPointF(1,0));
                QCOMPARE(item->mapToItem(root,QPointF(0,1))-origin,QPointF(0,1));
            }
            for (auto *child : item->childItems()) self(self,child);
        };
        inspect(inspect,dialog);
        QVERIFY(leaves >= 4);
    };
    checkLeaves();
    QVERIFY(fixture.window->grabWindow().save(path + ".top.png"));
    QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
    QTest::qWait(150);
    // The first jump materializes the wrapped final row and updates the
    // ListView's estimated content extent. Scroll again after measurement.
    QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
    QTest::qWait(150);
    auto *last = visualItemWithObjectName(root, prefix + "ListItemText-104");
    QVERIFY(last && last->isVisible());
    QCOMPARE(last->property("text").toString(), report.value("itemFields").toList().last().toMap().value("value").toString());
    QVERIFY(last->property("lineCount").toInt() > 1);
    auto *lastField = visualItemWithObjectName(root, prefix + "ListItemFieldText-104");
    QVERIFY(lastField && lastField->isVisible());
    QCOMPARE(lastField->property("text").toString(), QString("Field 99"));
    const auto lastRect = last->mapRectToItem(list, QRectF(0, 0, last->width(), last->height()));
    // Mapping through the scroll transform introduces sub-millipixel error.
    // Check the grid before comparing the one-physical-pixel bottom allowance.
    const qreal overflowPx = (lastRect.bottom() - list->height()) * dpr;
    QVERIFY(qAbs(overflowPx - qRound64(overflowPx)) < .001);
    QVERIFY2(lastRect.top() >= -0.01 && qRound64(overflowPx) <= 1,
             qPrintable(QString("last row top=%1 bottom=%2 viewport=%3").arg(lastRect.top()).arg(lastRect.bottom()).arg(list->height())));
    checkLeaves();
    QVERIFY(fixture.window->grabWindow().save(path + ".bottom.png"));

    const QRectF before(dialog->x(), dialog->y(), dialog->width(), dialog->height());
    QVERIFY(QMetaObject::invokeMethod(dialog, "resizeFrom", Q_ARG(QVariant, 10),
        Q_ARG(QVariant, 80), Q_ARG(QVariant, 60), Q_ARG(QVariant, before)));
    QVERIFY(QMetaObject::invokeMethod(dialog, "commitGeometry"));
    const QSizeF resized(dialog->width(), dialog->height());
    QVERIFY(resized != before.size());
    checkReportFits();
    const QString originalDialogName = dialog->objectName();
    // A new persistence object proves the size survives host restarts.
    WindowGeometryPersistence reader(nullptr, fixture.geometryDirectory.filePath("geometry.ini"));
    QCOMPARE(reader.dialogSize("mediainfo.report").value("w").toReal(), resized.width());
    QCOMPARE(reader.dialogSize("mediainfo.report").value("h").toReal(), resized.height());
    QVERIFY(QMetaObject::invokeMethod(dialog, "moveTo", Q_ARG(QVariant, dialog->x()+10),
                                     Q_ARG(QVariant, dialog->y()+10)));
    QVERIFY(QMetaObject::invokeMethod(dialog, "commitGeometry"));
    QVERIFY(QMetaObject::invokeMethod(dialog, "toggleMaximized"));
    QTest::qWait(30);
    QCOMPARE(reader.dialogSize("mediainfo.report").value("w").toReal(), resized.width());
    QCOMPARE(reader.dialogSize("mediainfo.report").value("h").toReal(), resized.height());
    QVERIFY(QMetaObject::invokeMethod(dialog, "toggleMaximized"));
    QTest::qWait(30);
    scene["dialogs"] = QVariantList{};
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!visualItemWithObjectName(root, originalDialogName));
    auto reopened = node;
    reopened["id"] = "reopened-mediainfo";
    reopened["title"] = "MediaInfo: another file";
    scene["dialogs"] = QVariantList{reopened};
    fixture.shell.setScene(scene);
    QTRY_VERIFY(visualItemWithObjectName(root, "semanticDialog-reopened-mediainfo"));
    dialog = visualItemWithObjectName(root, "semanticDialog-reopened-mediainfo");
    QTRY_COMPARE(QSizeF(dialog->width(), dialog->height()), resized);
    list = visualItemWithObjectName(root, prefix + "ListView");
    QVERIFY(list);
    QTest::qWait(150);
    checkLeaves();
    QVERIFY(fixture.window->grabWindow().save(path + ".restored.png"));
    fixture.window->resize(640, 480);
    QTest::qWait(150);
    QVERIFY(dialog->width() <= dialog->property("availableWidth").toReal());
    QVERIFY(dialog->height() <= dialog->property("availableHeight").toReal());
    QCOMPARE(reader.dialogSize("mediainfo.report").value("w").toReal(), resized.width());
    QCOMPARE(reader.dialogSize("mediainfo.report").value("h").toReal(), resized.height());
    checkReportFits();
    QVERIFY(fixture.window->grabWindow().save(path + ".small.png"));
    checkLeaves();
    QFile filteredFile(path + ".filtered");
    QVERIFY(filteredFile.open(QIODevice::ReadOnly));
    auto filtered = QJsonDocument::fromJson(filteredFile.readAll()).toVariant().toMap();
    filtered["id"] = reopened.value("id");
    scene["dialogs"] = QVariantList{filtered};
    fixture.shell.setScene(scene);
    QTRY_VERIFY((list = visualItemWithObjectName(root, prefix + "ListView")) && list->property("count").toInt() == 3);
    auto *matchedName = visualItemWithObjectName(root, prefix + "ListItemFieldText-0");
    auto *literalValue = visualItemWithObjectName(root, prefix + "ListItemText-0");
    QVERIFY(matchedName && literalValue);
    QVERIFY(matchedName->property("text").toString().contains("<font color="));
    QCOMPARE(literalValue->property("text").toString(), QString("A&B <movie>"));
    auto *matchedValue = visualItemWithObjectName(root, prefix + "ListItemText-1");
    QVERIFY(matchedValue);
    const auto styledValue = matchedValue->property("text").toString();
    QVERIFY(styledValue.contains("<font color=") && styledValue.contains("&lt;") && styledValue.contains("&amp;"));
    checkLeaves();
    QVERIFY(fixture.window->grabWindow().save(path + ".filtered.png"));
}

void F4QuickViewSurfaceTests::semanticTableDialog()
{
    auto scene = shellScene({}, 0);
    QVariantList rows;
    for (int i=0; i<50; ++i) rows.append(QVariantMap{{"cells", QStringList{QString("Command %1").arg(i), "Ctrl+F1", "Shell"}}});
    scene.insert("dialogs", QVariantList{QVariantMap{
        {"id", "hotkeys"}, {"kind", "dialog"}, {"title", "Hotkey configuration"},
        {"x", 2}, {"y", 2}, {"w", 80}, {"h", 25}, {"modal", true},
        {"children", QVariantList{QVariantMap{
            {"id", "keys"}, {"kind", "table"}, {"x", 4}, {"y", 4}, {"w", 74}, {"h", 18},
            {"visible", true}, {"focused", true}, {"quickSearch", true}, {"showHeader", true}, {"cursor", 0},
            {"columns", QVariantList{QVariantMap{{"title", "Command"}, {"width", 30}}, QVariantMap{{"title", "Key"}, {"width", 20}}, QVariantMap{{"title", "Area"}, {"width", 10}}}},
            {"rows", rows}
        }}}
    }});
    QuickViewFixture fixture(scene, true);
    QVERIFY(fixture.window);
    QTRY_VERIFY(visualItemWithText(fixture.window->contentItem(), "Command 0"));
    QTest::qWait(150);
    const auto dpr=fixture.window->devicePixelRatio();
    for (int column = 1; column < 3; ++column) {
        auto *divider = visualItemWithObjectName(fixture.window->contentItem(),
            QString("dialogWidget-keysTableDivider-%1").arg(column));
        QVERIFY(divider);
        const auto origin = divider->mapToItem(fixture.window->contentItem(), QPointF());
        QVERIFY(qAbs(origin.x()*dpr - qRound64(origin.x()*dpr)) < .001);
        QVERIFY(qAbs(origin.y()*dpr - qRound64(origin.y()*dpr)) < .001);
        QCOMPARE(divider->width()*dpr, 1.0);
        QVERIFY(qAbs(divider->height()*dpr - qRound64(divider->height()*dpr)) < .001);
    }

    QList<QQuickItem*> pending{fixture.window->contentItem()};
    int leaves=0;
    while (!pending.isEmpty()) {
        auto *leaf=pending.takeLast(); pending.append(leaf->childItems());
        if (!leaf->objectName().startsWith("dialogWidget-keysTable") || !QByteArray(leaf->metaObject()->className()).startsWith("QQuickText")) continue;
        const auto origin=leaf->mapToItem(fixture.window->contentItem(), QPointF());
        qInfo()<<leaf->objectName()<<origin*dpr;
        QVERIFY(qAbs(origin.x()*dpr-qRound64(origin.x()*dpr))<.001);
        QVERIFY(qAbs(origin.y()*dpr-qRound64(origin.y()*dpr))<.001);
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0))-origin,QPointF(1,0));
        QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1))-origin,QPointF(0,1));
        ++leaves;
    }
    QVERIFY(leaves>=7);
    QVERIFY(fixture.window->grabWindow().save(".diagnostics/hotkey-table-175.png"));
}

void F4QuickViewSurfaceTests::liveSelectionStatusUsesCompactPatches()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    auto *footer = fixture.item("panelStatus-0");
    auto *files = fixture.item("panelStatusFiles-0Text");
    auto *loader = fixture.item("galleryPanelContent-0");
    QVERIFY(footer && files && loader);
    QObject *content = loader->property("item").value<QObject *>();
    QVERIFY(content);
    auto *panel = fixture.item("filePanel-0");
    QVERIFY(panel);
    QVariantMap state = panel->property("panel").toMap();
    state.remove("entries");
    state.remove("highlightStyles");
    QSignalSpy scenes(&fixture.shell, &TestShell::sceneChanged);
    const QSizeF contentSize = loader->size();
    QList<qint64> durations;
    for (int selected = 1; selected <= 100; ++selected) {
        state["selectedCount"] = selected;
        state["selectedFiles"] = selected;
        state["selectedSize"] = selected * 1024;
        QElapsedTimer elapsed;
        elapsed.start();
        fixture.shell.deliverCompactPresentation({
            {"type", "scene_patch"}, {"side", 0}, {"panel", state}});
        QCOMPARE(files->property("text").toString(), QString::number(selected));
        QVERIFY(footer->property("selectionActive").toBool());
        QCOMPARE(loader->property("item").value<QObject *>(), content);
        QCOMPARE(loader->size(), contentSize);
        QCOMPARE(scenes.size(), 0);
        durations.append(elapsed.nsecsElapsed());
    }
    std::sort(durations.begin(), durations.end());
    qInfo() << "100 compact status updates, p95 microseconds" << durations.at(94) / 1000.0;
}

void F4QuickViewSurfaceTests::panelStatusFitsLongestRowWithoutWrapping()
{
    QuickViewFixture fixture(shellScene({}, 0), true);
    QVERIFY(fixture.window);
    fixture.window->resize(1300, 900);
    auto *footer = fixture.item("panelStatus-0");
    auto *files = fixture.item("panelStatusFiles-0");
    auto *folders = fixture.item("panelStatusFolders-0");
    auto *size = fixture.item("panelStatusSize-0");
    auto *disk = fixture.item("panelStatusDisk-0");
    QVERIFY(footer && files && folders && size && disk);
    const qreal dpr = fixture.window->devicePixelRatio();
    if (qAbs(dpr-1.75) > .001) QSKIP("Run with QT_SCALE_FACTOR=1.75");
    QVariantMap state = fixture.item("filePanel-0")->property("panel").toMap();
    state.remove("entries");
    state.remove("highlightStyles");
    state["freeSpaceKnown"] = true;
    state["diskTotalSpace"] = 12.7 * (1LL << 40);
    state["freeSpace"] = 135.0 * (1LL << 30);
    state["totalFiles"] = 3279;
    state["totalDirectories"] = 112;
    state["totalSize"] = 59.4 * (1LL << 30);
    state["selectedFiles"] = 1234567;
    state["selectedDirectories"] = 123456;
    state["selectedSize"] = 999.9 * (1LL << 30);
    QList<qreal> widths;
    for (int scenario = 0; scenario < 3; ++scenario) {
        state["selectedCount"] = scenario == 1 ? 1358023 : 0;
        if (scenario == 2) {
            state["totalFiles"] = 1;
            state["totalDirectories"] = 0;
            state["totalSize"] = 0;
        }
        fixture.shell.deliverCompactPresentation({{"type", "scene_patch"}, {"side", 0}, {"panel", state}});
        QTest::qWait(80);
        const auto origin = files->mapToItem(footer, QPointF());
        const auto sizeOrigin = size->mapToItem(footer, QPointF());
        qInfo() << "status scenario" << scenario << "width" << footer->width()
                << "files physical y" << files->mapToScene(QPointF()).y()*dpr
                << "size physical y" << size->mapToScene(QPointF()).y()*dpr;
        QCOMPARE(sizeOrigin.y(), origin.y());
        QCOMPARE(folders->mapToItem(footer, QPointF()).y(), origin.y());
        QVERIFY(sizeOrigin.x() > folders->mapToItem(footer, QPointF()).x());
        const auto padding = footer->property("padding").toReal();
        const auto summaryWidth = files->property("naturalWidth").toReal()
            + folders->property("naturalWidth").toReal() + size->property("naturalWidth").toReal()
            + 2*footer->property("gap").toReal();
        const auto expectedWidth = 2*padding + qMax(summaryWidth, disk->property("naturalWidth").toReal());
        QVERIFY(qAbs(footer->width()-expectedWidth)*dpr < 1.01);
        widths.append(footer->width());
        for (auto *metric : {files, folders, size, disk}) {
            QVERIFY(metric->width()+.001 >= metric->property("naturalWidth").toReal());
            for (auto *leaf : metric->childItems()) {
                if (!leaf->inherits("QQuickText") && !leaf->inherits("QQuickImage")) continue;
                QVERIFY(!leaf->objectName().isEmpty());
                const auto scene = leaf->mapToItem(fixture.window->contentItem(), QPointF());
                const auto physical = scene*dpr;
                QVERIFY2(qAbs(physical.x()-qRound64(physical.x())) < .01 && qAbs(physical.y()-qRound64(physical.y())) < .01,
                    qPrintable(QString("%1 physical %2,%3").arg(leaf->objectName()).arg(physical.x()).arg(physical.y())));
                QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(1,0))-scene, QPointF(1,0));
                QCOMPARE(leaf->mapToItem(fixture.window->contentItem(), QPointF(0,1))-scene, QPointF(0,1));
                if (leaf->inherits("QQuickText")) QVERIFY(!leaf->property("truncated").toBool());
            }
        }
        if (qEnvironmentVariableIsSet("F4_PANEL_STATUS_CAPTURE"))
            QVERIFY(fixture.window->grabWindow().save(qEnvironmentVariable("F4_PANEL_STATUS_CAPTURE")+QString("-width-%1.png").arg(scenario)));
    }
    QVERIFY(widths[1] > widths[2]);
    // Exercise sizes that land on different fractions of a logical pixel.
    state["freeSpaceKnown"] = false;
    for (int count = 1; count <= 200; ++count) {
        state["totalFiles"] = count * 3279;
        state["totalDirectories"] = count * 112;
        state["totalSize"] = count * (1LL << 30);
        fixture.shell.deliverCompactPresentation({{"type", "scene_patch"}, {"side", 0}, {"panel", state}});
        QTest::qWait(1);
        const auto fileY = files->mapToScene(QPointF()).y()*dpr;
        const auto sizeY = size->mapToScene(QPointF()).y()*dpr;
        QVERIFY2(qAbs(fileY-sizeY) < .01, qPrintable(QString("count %1: files physical y %2, size physical y %3, width %4")
            .arg(count).arg(fileY).arg(sizeY).arg(footer->width())));
    }
}
