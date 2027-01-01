#include "PointerRowAnchor.h"
#include "MarkdownDocument.h"
#include "OfficeCanvas.h"
#include <QBuffer>
#include <QPainter>
#include <QPdfWriter>
#include "DummyQWK.h"
#include <ZoinGallery/GalleryRuntime.h>
#include "TestExtUiStateController.h"
#ifdef Q_OS_WIN
#include "WindowsTerminalZoomShortcut.h"
#include <QKeyEvent>
#endif

#include <QCoreApplication>
#include <QClipboard>
#include <QScopeGuard>
#include <QElapsedTimer>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointF>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QAbstractItemModel>
#include <QAbstractTextDocumentLayout>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include "DocumentIconCheck.h"
#include <QScreen>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QTextTable>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QWheelEvent>
#include <QtQml>
#include <QtTest>

#include <algorithm>
#include <cmath>
#include <atomic>
#include <iterator>
#include <limits>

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
    Q_INVOKABLE void sendClipboardPaste() {}
    Q_INVOKABLE void sendQtText(const QString &) {}

signals:
    void keyboardActivity();
    void edgeNavigationAboutToForward(int key);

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
    int initialCols() const { return 90; }
    int initialRows() const { return 30; }

    void setScene(const QVariantMap &scene)
    {
        applyScene(scene);
    }

    void clearActions() { actions.clear(); }

    Q_INVOKABLE void sendUiAction(const QVariantMap &action)
    {
        actions.append(action);
        emit uiActionSent(action);
    }
    Q_INVOKABLE void sendQuit() {}
    Q_INVOKABLE void sendKey(int, int, bool, int) {}
    QVector<QVariantMap> actions;

signals:
    void uiActionSent(const QVariantMap &action);
};

class TestGallery final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QObject *viewerSession READ nullObject CONSTANT)
    Q_PROPERTY(bool viewerVisible READ viewerVisible CONSTANT)
    Q_PROPERTY(int viewerSide READ viewerSide CONSTANT)
    Q_PROPERTY(QUrl panelComponentUrl READ emptyUrl CONSTANT)
    Q_PROPERTY(QUrl viewerComponentUrl READ emptyUrl CONSTANT)
    Q_PROPERTY(bool benchmarkTraceEnabled READ benchmarkTraceEnabled CONSTANT)

public:
    bool available() const { return false; }
    QObject *nullObject() const { return nullptr; }
    bool viewerVisible() const { return false; }
    int viewerSide() const { return 0; }
    QUrl emptyUrl() const { return {}; }
    bool benchmarkTraceEnabled() const
    { return qEnvironmentVariableIntValue("F4_NAV_BENCHMARK_TRACE") != 0; }
    Q_INVOKABLE void recordDocumentWindowCommit(const QVariantMap &window)
    {
        qInfo() << "document transaction kind/prepare/rowsAndPlacement/finish ms"
                << window.value("kind") << window.value("prepareMs")
                << window.value("rowsAndPlacementMs") << window.value("finishMs");
    }

    Q_INVOKABLE QObject *sessionForSide(int) const { return nullptr; }
    Q_INVOKABLE void setScrollingMouseCursor(bool scrollingMode,
                                              int direction = 0,
                                              qreal devicePixelRatio = 0)
    {
        scrollingCursorRequests.append(QVariantMap{
            {QStringLiteral("scrollingMode"), scrollingMode},
            {QStringLiteral("direction"), direction},
            {QStringLiteral("devicePixelRatio"), devicePixelRatio},
        });
    }
    void clearScrollingCursorRequests() { scrollingCursorRequests.clear(); }
    Q_INVOKABLE void closeViewer() {}

    QVector<QVariantMap> scrollingCursorRequests;
};

class TestIcons final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(qulonglong revision READ revision CONSTANT)
    Q_PROPERTY(bool system READ system CONSTANT)
    Q_PROPERTY(bool fileIconsAreFullColor READ fileIconsAreFullColor CONSTANT)

public:
    qulonglong revision() const { return 1; }
    bool system() const { return false; }
    bool fileIconsAreFullColor() const { return false; }

    Q_INVOKABLE QUrl iconSource(const QString &name, int size, qreal scale) const
    {
        return rasterizedLucideSource(name, size, scale, QColor("#dce6ef"));
    }
    Q_INVOKABLE QUrl rasterizedLucideSource(const QString &name, int, qreal, const QColor &tint,
                                            qreal strokeWidth = 0) const
    {
        if (!renderMarkdownTools)
            return {};
        QFile file(":/F4QtHost/icons/lucide/" + name + ".svg");
        if (!file.open(QIODevice::ReadOnly))
            return {};
        auto svg = QString::fromUtf8(file.readAll()).replace("currentColor", tint.name());
        if (strokeWidth > 0)
            svg.replace(QRegularExpression(R"(stroke-width="[0-9.]+")"), QString("stroke-width=\"%1\"").arg(strokeWidth));
        return QUrl("data:image/svg+xml;base64," + svg.toUtf8().toBase64());
    }
    bool renderMarkdownTools = false;
    Q_INVOKABLE QUrl fileIconSource(const QString &, const QString &name, bool,
                                    int, qreal, qlonglong) const
    {
        if (name == "sample.exe")
            return QUrl("image://f4icons/file/sample.exe");
        if (name == "wide.svg")
            return QUrl(DocumentIconCheck::wideSvg());
        return QUrl(QStringLiteral(
            "qrc:/F4QtHost/icons/lucide/file-code.svg"));
    }
};

QVariantList byteRows(int firstOffset, int count, int stride = 10)
{
    QVariantList rows;
    rows.reserve(count);
    for (int index = 0; index < count; ++index) {
        const int start = firstOffset + index * stride;
        rows.append(QVariantMap{
            {QStringLiteral("offset"), start},
            {QStringLiteral("endOffset"), start + stride},
            {QStringLiteral("text"),
             QStringLiteral("byte row %1").arg(start)},
        });
    }
    return rows;
}

QVariantList editorRows(int firstRow, int count)
{
    QVariantList rows;
    rows.reserve(count);
    for (int index = 0; index < count; ++index) {
        const int visualRow = firstRow + index;
        rows.append(QVariantMap{
            {QStringLiteral("index"), index},
            {QStringLiteral("visualRow"), visualRow},
            {QStringLiteral("offset"), visualRow * 500 + 37},
            {QStringLiteral("endOffset"), visualRow * 500 + 137},
            {QStringLiteral("contentKey"),
             QStringLiteral("editor-row-%1-v1").arg(visualRow)},
            {QStringLiteral("text"),
             QStringLiteral("editor row %1").arg(visualRow)},
        });
    }
    return rows;
}

QVariantMap documentScene(const QVariantMap &frame)
{
    if (frame.value("kind").toString() == "terminal") {
        return {{"schema", "app"},
                {"workspaceTabs", QVariantMap{{"newTab", QVariantMap{}},
                                               {"counter", QVariantMap{}}}},
                {"shell", QVariantMap{{"terminalActive", true},
                                       {"showLeftPanel", false},
                                       {"showRightPanel", false},
                                       {"terminal", frame}}}};
    }
    return {
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("workspaceTabs"), QVariantMap{
             {QStringLiteral("newTab"), QVariantMap{}},
             {QStringLiteral("counter"), QVariantMap{}},
         }},
        {QStringLiteral("shell"), QVariantMap{
             {QStringLiteral("terminalActive"), false},
         }},
        {QStringLiteral("surface"), frame},
    };
}

QVariantMap viewerFrame(int firstOffset, int count, int viewportStart,
                        int generation, int stride = 10,
                        int contentExtent = 2000)
{
    const QVariantList rows = byteRows(firstOffset, count, stride);
    return {
        {QStringLiteral("id"), QStringLiteral("document-under-test")},
        {QStringLiteral("kind"), QStringLiteral("viewer")},
        {QStringLiteral("defaultBackground"), QStringLiteral("#242424")},
        {QStringLiteral("iconColor"), QStringLiteral("#8AE234")},
        {QStringLiteral("topBarLeft"), QStringLiteral(" window.txt")},
        {QStringLiteral("topBarRight"), QStringLiteral(" UTF-8 │ Text │ 42%     ")},
        {QStringLiteral("scrollUnit"), QStringLiteral("bytes")},
        {QStringLiteral("rows"), rows.mid(0, qMin(30, rows.size()))},
        {QStringLiteral("windowRows"), rows},
        {QStringLiteral("windowStart"), firstOffset},
        {QStringLiteral("windowEnd"), firstOffset + count * stride},
        {QStringLiteral("viewportStart"), viewportStart},
        {QStringLiteral("viewportSpan"), 30 * stride},
        {QStringLiteral("viewportRow"),
         qMax(0, (viewportStart - firstOffset) / stride)},
        {QStringLiteral("contentExtent"), contentExtent},
        {QStringLiteral("contentExtentKnown"), true},
        {QStringLiteral("windowGeneration"), generation},
    };
}

QVariantMap editorFrame(int firstRow, int count, int viewportStart,
                        int generation, int contentExtent = 500)
{
    const QVariantList rows = editorRows(firstRow, count);
    return {
        {QStringLiteral("id"), QStringLiteral("editor-window-test")},
        {QStringLiteral("kind"), QStringLiteral("editor")},
        {QStringLiteral("iconColor"), QStringLiteral("#8AE234")},
        {QStringLiteral("topBarLeft"), QStringLiteral(" window.txt")},
        {QStringLiteral("topBarRight"), QStringLiteral(" UTF-8 │ 41,2     ")},
        {QStringLiteral("scrollUnit"), QStringLiteral("rows")},
        {QStringLiteral("rows"), rows.mid(0, qMin(20, rows.size()))},
        {QStringLiteral("windowRows"), rows},
        {QStringLiteral("windowStart"), firstRow},
        {QStringLiteral("windowEnd"), firstRow + count},
        {QStringLiteral("viewportStart"), viewportStart},
        {QStringLiteral("viewportSpan"), 20},
        {QStringLiteral("viewportRow"),
         qMax(0, viewportStart - firstRow)},
        {QStringLiteral("contentExtent"), contentExtent},
        {QStringLiteral("contentExtentKnown"), true},
        {QStringLiteral("cursorAbsoluteRow"), viewportStart + 2},
        {QStringLiteral("cursorVisualColumn"), 0},
        {QStringLiteral("cursorVisible"), true},
        {QStringLiteral("windowGeneration"), generation},
    };
}

QVariantMap terminalFrame(int firstRow, int count, int viewportStart,
                          int generation, int contentExtent = 50'000,
                          bool followTail = false)
{
    const QVariantList rows = editorRows(firstRow, count);
    return {
        {QStringLiteral("id"), QStringLiteral("terminal-window-test")},
        {QStringLiteral("kind"), QStringLiteral("terminal")},
        {QStringLiteral("defaultBackground"), QStringLiteral("#000000")},
        {QStringLiteral("columns"), 90},
        {QStringLiteral("followTail"), followTail},
        {QStringLiteral("scrollUnit"), QStringLiteral("rows")},
        {QStringLiteral("scrollAction"), QStringLiteral("terminal.scroll")},
        {QStringLiteral("selectionEnabled"), true},
        {QStringLiteral("windowRows"), rows},
        {QStringLiteral("windowStart"), firstRow},
        {QStringLiteral("windowEnd"), firstRow + count},
        {QStringLiteral("viewportStart"), viewportStart},
        {QStringLiteral("viewportSpan"), 20},
        {QStringLiteral("viewportRow"),
         qMax(0, viewportStart - firstRow)},
        {QStringLiteral("viewportRows"), 20},
        {QStringLiteral("contentExtent"), contentExtent},
        {QStringLiteral("contentExtentKnown"), true},
        {QStringLiteral("cursorAbsoluteRow"), viewportStart + 2},
        {QStringLiteral("cursorX"), 3},
        {QStringLiteral("cursorShape"), QStringLiteral("block")},
        {QStringLiteral("cursorVisible"), true},
        {QStringLiteral("windowGeneration"), generation},
    };
}

void sendPixelWheel(QQuickWindow *window, const QPoint &position, int deltaY)
{
    QWheelEvent event(position,
                      window->mapToGlobal(position),
                      QPoint(0, deltaY),
                      {},
                      Qt::NoButton,
                      Qt::NoModifier,
                      Qt::NoScrollPhase,
                      false);
    QCoreApplication::sendEvent(window, &event);
}

qreal topExtent(QQuickItem *surface, QQuickItem *list)
{
    QVariant state;
    if (QMetaObject::invokeMethod(surface, "topState", Qt::DirectConnection,
                                  Q_RETURN_ARG(QVariant, state))) {
        const QVariantMap mapped = state.toMap();
        if (mapped.contains(QStringLiteral("extent")))
            return mapped.value(QStringLiteral("extent")).toReal();
    }
    const QVariantList rows = surface->property("displayedRows").toList();
    if (rows.isEmpty())
        return 0;

    const qreal rowHeight = surface->property("rowHeight").toReal();
    const qreal raw = qMax<qreal>(0, list->property("contentY").toReal())
            / rowHeight
        - surface->property("loadedSlotStart").toInt();
    const int index = qBound(0, static_cast<int>(std::floor(raw)),
                             rows.size() - 1);
    const qreal fraction = raw - std::floor(raw);
    const QVariantMap row = rows.at(index).toMap();
    const QString scrollUnit = surface->property("frame").toMap()
                                   .value(QStringLiteral("scrollUnit"))
                                   .toString();
    if (scrollUnit == QStringLiteral("rows"))
        return row.value(QStringLiteral("visualRow")).toReal() + fraction;

    const qreal start = row.value(QStringLiteral("offset")).toReal();
    qreal end = row.value(QStringLiteral("endOffset")).toReal();
    if (end <= start && index + 1 < rows.size()) {
        end = rows.at(index + 1).toMap()
                  .value(QStringLiteral("offset")).toReal();
    }
    return start + (end - start) * fraction;
}

QQuickItem *findEditorCursor(QObject *root)
{
    const auto items = root->findChildren<QQuickItem *>();
    for (QQuickItem *item : items) {
        if (item->property("windowRow").isValid())
            return item;
    }
    return nullptr;
}

class TestTerminalZoomShortcut final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QWindow *targetWindow MEMBER targetWindow NOTIFY targetWindowChanged)
public:
    QWindow *targetWindow = nullptr;
signals:
    void targetWindowChanged();
    void activated();
};

class TestOfficeTransport : public QObject {
    Q_OBJECT
public:
    QStringList queries;
    int delay = 0;
    int calls = 0;
    QStringList cancelled;
    QByteArray markdown = "# Preview\n\n**Hello** [Details](info.md)\n\n## Section\n\n"
                          "A paragraph to wrap on the right side of the panel.\n\n"
                          "```go\nfunc main() { }\n```\n";
    Q_INVOKABLE QString officeChunk(const QString &resource, const QString &query, int offset)
    {
        const QString id = QString::number(++calls);
        queries.append(query);
        QByteArray payload;
        const bool delimited = resource == "csv-test" || resource == "tsv-test";
        if (query == "markdown") {
            payload = markdown;
        } else if (delimited && query == "sheet:0:comma") {
            payload = R"({"Sheets":["Stock"],"Separator":",","Rows":2,"Cols":1,"Cells":[{"R":0,"C":0,"V":"Item;Code;Price"}]})";
        } else if (delimited && query == "sheet:0") {
            payload = R"({"Sheets":["Stock"],"Separator":";","Rows":4,"Cols":3,"Widths":{"0":24,"1":10,"2":12},
                "Cells":[{"R":0,"C":0,"V":"Item"},{"R":0,"C":1,"V":"Code"},{"R":0,"C":2,"V":"Price"},
                         {"R":1,"C":0,"V":"Boxes, small"},{"R":1,"C":1,"V":"0012"},{"R":1,"C":2,"V":"5,25"},
                         {"R":2,"C":0,"V":"Tape"},{"R":2,"C":1,"V":"0013"},{"R":2,"C":2,"V":"2,50"},
                         {"R":3,"C":0,"V":"Shipping\n\u0022labels\u0022"},{"R":3,"C":1,"V":"0022"},{"R":3,"C":2,"V":"8,99"}]})";
            if (resource == "tsv-test")
                payload.replace("\"Separator\":\";\"", "\"Separator\":\"\\t\"");
        } else if (query.startsWith("sheet:")) {
            payload = R"json({"Sheets":["Numbers","Second"],"Rows":2,"Cols":8,"FreezeRows":1,"More":true,
                "Cells":[{"R":0,"C":0,"V":"Inventory","S":1},{"R":0,"C":1,"V":"Quantity","S":2},
                         {"R":0,"C":2,"V":"Status","S":3},
                         {"R":1,"C":0,"V":"Boxes"},{"R":1,"C":1,"V":"45","F":"SUM(B3:B5)"}],
                         "Styles":{"1":{"Bold":true,"Color":"000000"},"2":{"Color":"643200","Fill":"FFE79A"},
                                   "3":{"Fill":"F5F5EF"}}})json";
        } else if (query == "more:2") {
            payload = R"({"Sheets":["Numbers","Second"],"Rows":100000,"Cols":8,"Cells":[{"R":99999,"C":4,"V":"Last item"}]})";
        } else if (query == "count") {
            payload = "2";
        } else {
            QBuffer buffer(&payload);
            buffer.open(QIODevice::WriteOnly);
            if (query.startsWith("page:")) {
                QPdfWriter writer(&buffer);
                writer.setResolution(96);
                QPainter painter(&writer);
                painter.drawText(50, 90, "Office preview");
            } else {
                // The raster fallback is 144 dpi. Use a Letter-sized page
                // so the same fit and scroll checks apply without Qt PDF.
                QImage page(1224, 1584, QImage::Format_RGB32);
                page.fill(Qt::white);
                page.save(&buffer, "PNG");
            }
        }
        const auto chunk = payload.mid(offset, offset == 0 ? 128 : -1);
        QTimer::singleShot(delay, this, [this, resource, id, chunk, size = payload.size()] {
            if (resource == "office-test" || resource == "csv-test" || resource == "tsv-test"
                || resource.startsWith("markdown-")) emit officeReady(id, chunk, size);
            else emit requestFailed(id, "badResource", "Wrong document");
        });
        return id;
    }
    Q_INVOKABLE void cancel(const QString &id) { cancelled.append(id); }
signals:
    void officeReady(QString id, QByteArray data, qint64 size);
    void requestFailed(QString id, QString code, QString error);
};

struct DocumentFixture {
    TestShell shell;
    TestGallery gallery;
    TestIcons icons;
    TestOfficeTransport office;
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    QQuickItem *surface = nullptr;
    QQuickItem *list = nullptr;
    QQuickItem *scrollBar = nullptr;

    explicit DocumentFixture(const QVariantMap &scene, int windowHeight = 600, QObject *nativeZoomShortcut = nullptr)
    {
        shell.setScene(scene);
        icons.renderMarkdownTools = scene.value("surface").toMap().contains("markdownSource")
            || scene.value("surface").toMap().contains("viewerModes")
            || scene.value("shell").toMap().contains("quickViews")
            || scene.value("surface").toMap().value("mode") == "office";
        engine.addImportPath(QStringLiteral(":"));
        engine.rootContext()->setContextProperty(QStringLiteral("qtShell"),
                                                  &shell);
        engine.rootContext()->setContextProperty(QStringLiteral("qtGallery"),
                                                  &gallery);
        engine.rootContext()->setContextProperty(QStringLiteral("qtIcons"),
                                                  &icons);
        engine.rootContext()->setContextProperty(QStringLiteral("qtOfficeMedia"), &office);
        if (nativeZoomShortcut)
            engine.rootContext()->setContextProperty(QStringLiteral("f4WindowsTerminalZoomShortcut"), nativeZoomShortcut);
        engine.rootContext()->setContextProperty(
            QStringLiteral("f4GuiFontFamily"),
#if defined(Q_OS_WIN)
            QStringLiteral("Consolas"));
#else
            QStringLiteral("Monaco"));
#endif
        engine.rootContext()->setContextProperty(QStringLiteral("f4GuiFontPixelSize"),
                                                  13);
        engine.rootContext()->setContextProperty(QStringLiteral("f4UsesQwk"),
                                                  false);
        DummyQWK::registerTypes(&engine);
        ZoinGallery::GalleryRuntime::registerTypes();
        engine.load(QUrl(QStringLiteral("qrc:/F4QtHost/qml/main.qml")));
        if (engine.rootObjects().isEmpty())
            return;

        window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        if (!window)
            return;
        window->resize(720, windowHeight);
        window->show();
        window->requestActivate();
        QCoreApplication::processEvents();
        const bool terminal = scene.value("shell").toMap().contains("terminal");
        surface = window->findChild<QQuickItem *>(terminal
            ? QStringLiteral("terminalDocumentSurface") : QStringLiteral("documentSurface"));
        if (!surface)
            return;
        list = surface->findChild<QQuickItem *>(QStringLiteral("documentList"));
        scrollBar = surface->findChild<QQuickItem *>(
            QStringLiteral("documentScrollBar"));
    }

    bool ready() const
    {
        return window && surface && list && scrollBar;
    }
};
}

class F4DocumentSurfaceTests final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void orderedDocumentExtentLookupIsBounded();
    void documentLeavesStayOnPhysicalPixelGridAt175Percent();
    void nativeMarkdownDocument();
    void documentKeyBarRoutesLocalShortcuts();
    void viewerModeMenu();
    void markdownCodeBlocks();
    void markdownSelectionInLongDocument();
    void markdownScrollBackAcrossTable();
    void nativeOfficeDocument_data();
    void nativeOfficeDocument();
    void quickViewDocuments();
    void quickViewCsvToggle();
    void officeSelectionAcrossWhitespace();
    void officeSelectionProfile();
    void markdownPanelScrolling();
    void markdownOutlineScrolling();
    void documentMarkupIsAlwaysLiteral();
    void denseDocumentOpenPresentationTiming();
    void realDocumentWindowPresentationTiming();
    void realEditorSelectionKeepsCurrentStyledRowsAfterViewer();
    void realEditorFirstViewportStartsOnExactRowBoundary();
    void nativeDocumentSlotsKeepNestedValuesAndBatchNotifications();
    void editorCursorFollowsActiveTheme();
    void shortEditorSelectionDoesNotScroll();
    void editorRectangularSelectionCoversEmptyRows();
    void editorBlockDragFeedbackDoesNotWaitForBackend_data();
    void editorBlockDragFeedbackDoesNotWaitForBackend();
    void editorStreamDragFeedbackDoesNotWaitForBackend_data();
    void editorStreamDragFeedbackDoesNotWaitForBackend();
    void nativeDocumentModelLifetimeMatchesPhysicalPool();
    void standaloneMetadataDoesNotCarryRowPayload();
    void sameDocumentWindowsDoNotResetShellInteraction();
    void openingDocumentKeepsHiddenPanelPresentationStable();
    void sameCountStyledRunsRetainVisualObjects();
    void editorSelectionAndOccurrenceStylesCommitTogether();
    void streamSelectionStateKeepsBaseRowsAndSuffixPixelsStable();
    void nativeStyledRunMutationIgnoresStaleContentKey();
    void recenteredWindowReplacesEachSlotOnlyOnce();
    void editorPageDownReusesOverlappingPoolSlots();
    void styledRunPlacementReadsGrowLinearly();
    void nativeEditorRowsStayInCpp();
    void repeatedEditorPlacementDoesNotMoveViewport();
    void editorPageNavigationWrapsPoolWithoutRebuildingRows();
    void nativeRowMovesPreservePersistentIndexes();
    void sparseTerminalRowsUpdateOnlyLoadedRanges();
    void unselectedEditorRowsDoNotCreateSelectionSurfaces();
    void inlineEditorTextUsesNaturalPhysicalBounds();
    void scrollbarLatestIntentAndLayoutEpochCommitAtomically();
    void homeEndRetiresQueuedScrollIntentBeforeForwarding();
    void homeEndKeepsPendingScrollWhenOverlayOwnsInput();
    void acknowledgedViewportMayClampToZero();
    void standaloneViewportIsNegotiatedBeforeOpening();
    void styledDocumentRunsAreVisible_data();
    void styledDocumentRunsAreVisible();
    void compactDocumentUpdatesKeepViewportActive();
    void closingDocumentDoesNotReprojectItsRows();
    void editorSelectionSurvivesDelegateDetachment();
    void nativeViewportSyncDoesNotOutliveController();
    void terminalRowUpdateKeepsViewportIdle();
    void unrelatedStreamsDoNotReprojectDocumentRows();
    void openingDocumentHasNoStaleOrUnpositionedFrame_data();
    void openingDocumentHasNoStaleOrUnpositionedFrame();
    void documentSurfaceDoesNotPaintItsOwnBackdrop();
    void documentHeaderShowsFullPathsForViewerAndEditor();
    void documentHeaderRetainsIconAspect();
    void documentHeaderRetainsFileIconColors();
    void nativeViewportExcludesHeaderAndKeepsBottomCursorVisible();
    void standaloneDocumentsEndAtSharedKeyBarSeparator();
    void finalViewportAlignsLastRowBelowFractionalBottom();
    void middleButtonAutoScrollsStandaloneDocuments_data();
    void middleButtonAutoScrollsStandaloneDocuments();
    void middleButtonAutoScrollsEmbeddedTerminal();
    void middleButtonTerminalScrollPreservesLivePosition();
    void middleButtonTerminalScrollPrefetchesBeforeBoundary();
    void middleButtonTerminalScrollKeepsAbsoluteSlots();
    void editorPointerEventsAreForwardedAsSemanticMouseActions_data();
    void editorPointerEventsAreForwardedAsSemanticMouseActions();
    void editorTripleClickSendsLineSelectionPress();
    void editorEdgeSelectionUsesCommittedSourceFragments();
    void fractionalPixelWheelCoalescesUntilAckAndPreservesAnchor();
    void activeFlickRebasesAtomicallyAcrossWindowAck();
    void activeUpwardEditorFlickKeepsStableSlotsAcrossAck();
    void frameOnlyEditorUpdateDoesNotResetLiveFlick();
    void overlappingEditorUpdateTouchesOnlyChangedSlots();
    void scrollBarReflectsGlobalExtentAndKnownState();
    void editorScrollBarEndpointMapsLastViewportToRowNinety();
    void editorCursorTracksAbsoluteWindowRowAndVisibility();
    void documentCursorBlinkSettles_data();
    void documentCursorBlinkSettles();
    void terminalScrollbackUsesBoundedWindowAndNativeViewport();
    void terminalAlternateScreenUsesVisibleGrid();
    void terminalLiveStyledRowsUpdateInPlace();
    void terminalSelectionRepaintRetainsRunItems();
    void terminalPanelBoxStrokesJoinAcrossCells_data();
    void terminalPanelBoxStrokesJoinAcrossCells();
    void terminalShortOutputHasNoScrollRange();
    void terminalZoomChangesFontAndPtyViewport();
    void nativeTerminalZoomShortcutTracksActiveWindow();
    void windowsNativeCtrlShiftZeroResetsTerminalZoom();
    void primaryTerminalZoomWithCommandEditorFocus_data();
    void primaryTerminalZoomWithCommandEditorFocus();
    void terminalForwardsTrackedPointerCells();
    void terminalFractionalRestDoesNotRequestCurrentRow();
    void terminalCompleteWindowDoesNotPrefetchBeforeContentStart();
    void viewerFractionalRestDoesNotRequestCurrentOffset();
    void terminalFollowTailTracksVisibleEndAndUserScroll();
    void terminalDragSelectionSendsAbsoluteClipboardRange();
    void terminalDragSelectionAutoScrollsBeyondViewportByDistance();
    void terminalSelectionUsesNearestInsertionBoundary();
    void terminalAltSelectionKeepsTheSameColumnsAcrossRows();
    void viewerAltSelectionKeepsTheSameColumnsAcrossRows();
    void viewerDoubleAndTripleClickSelectWordAndLine();
    void terminalSelectionFollowsOutputGravity();
    void terminalDoubleAndTripleClickSelectWordAndParagraph();
    void legacyRowsRemainScrollableWithoutWindowProtocol();
};

void F4DocumentSurfaceTests::officeSelectionAcrossWhitespace()
{
#if defined(QT_PDF_LIB)
    QByteArray pdf;
    {
        QBuffer buffer(&pdf);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QPdfWriter writer(&buffer);
        writer.setResolution(72);
        writer.setPageSize(QPageSize(QSizeF(480, 360), QPageSize::Point));
        writer.setPageMargins(QMarginsF());
        QPainter painter(&writer);
        QFont font = painter.font();
        font.setPixelSize(18);
        painter.setFont(font);
        painter.drawText(65, 100, "The first line here.");
        painter.drawText(65, 160, "Second");
        painter.drawText(65, 220, "And another long line.");
    }
    QQuickWindow window;
    window.setColor(Qt::darkGray);
    window.resize(840, 600);
    OfficeCanvas canvas(window.contentItem());
    canvas.setSize(window.size());
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QCOMPARE(canvas.appendChunk(pdf, pdf.size()), pdf.size());
    canvas.display("page");
    QVERIFY(canvas.searchable());
    const auto paper = window.grabWindow();
    QVERIFY(!paper.isNull());
    // Fit scale is 1.6 logical pixels per point, with 36 x 12 margins.
    const auto point = [](int x, int y) { return QPoint(36, 12) + QPointF(x * 1.6, y * 1.6).toPoint(); };
    const auto move = [&](QPoint pos) {
        QMouseEvent event(QEvent::MouseMove, pos, window.mapToGlobal(pos), Qt::NoButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &event);
        return window.grabWindow(); // Advance the frame and flush coalesced moves.
    };
    const auto copied = [&]() {
        canvas.copy();
        return QGuiApplication::clipboard()->text().remove('\r');
    };
    const auto anchor = point(110, 94);
    const auto right = QPoint(window.width() - 3, anchor.y());
    QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, anchor);
    QVERIFY(move(point(145, 94)) != paper);
    QVERIFY2(move(right) != paper, "Moving into the right margin cleared the highlight");
    const auto first = copied();
    QVERIFY2(first.endsWith("here.") && !first.contains("Second"), qPrintable(first));
    // The short second line must win over the longer lines above and below.
    const auto gap = QPoint(right.x(), point(0, 137).y());
    QVERIFY(move(gap) != paper);
    QCOMPARE(copied(), first + "\nSecond");
    QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, gap);
    QCOMPARE(copied(), first + "\nSecond");
    QVERIFY(window.grabWindow() != paper);

    const auto left = QPoint(3, anchor.y());
    QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, point(120, 214));
    QVERIFY(move(left) != paper);
    QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, left);
    const auto reverse = copied();
    QVERIFY2(reverse.startsWith("The first line here.\nSecond\n") && !reverse.endsWith("line."),
             qPrintable(reverse));

    // Starting in a blank margin must also yield a usable anchor.
    QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, left);
    QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, right);
    QCOMPARE(copied(), QString("The first line here."));
    QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, anchor);
    const auto bottom = QPoint(100, window.height() - 5);
    QVERIFY(move(bottom) != paper);
    QCOMPARE(copied(), first + "\nSecond\nAnd another long line.");
    QVERIFY(move(anchor) == paper);
    QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, anchor);
    QCOMPARE(window.grabWindow(), paper);
#endif
}

void F4DocumentSurfaceTests::officeSelectionProfile()
{
#if defined(QT_PDF_LIB)
    QByteArray pdf;
    if (qEnvironmentVariableIsSet("F4_OFFICE_PROFILE_PDF")) {
        QFile file(qEnvironmentVariable("F4_OFFICE_PROFILE_PDF"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        pdf = file.readAll();
    } else {
        QBuffer buffer(&pdf);
        buffer.open(QIODevice::WriteOnly);
        QPdfWriter writer(&buffer);
        writer.setResolution(96);
        QPainter painter(&writer);
        for (int i = 0; i < 38; ++i)
            painter.drawText(50, 90 + i * 22, "An Office document with several lines of selectable text.");
    }
    class CountingCanvas : public OfficeCanvas {
    public:
        using OfficeCanvas::OfficeCanvas;
        void paint(QPainter *p) override { ++paints; OfficeCanvas::paint(p); }
        int paints = 0;
    };
    QQuickWindow window;
    window.setColor(Qt::darkGray);
    window.resize(822, 1160);
    CountingCanvas canvas(window.contentItem());
    canvas.setSize(window.size());
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QCOMPARE(canvas.appendChunk(pdf, pdf.size()), pdf.size());
    QElapsedTimer clock;
    clock.start();
    canvas.display("page");
    const auto render = clock.nsecsElapsed();
    QVERIFY(canvas.searchable());
    QTest::qWait(50);
    const auto image = window.grabWindow();
    QVERIFY(!image.isNull());
    // Start drags on printed text regardless of margins, fonts and fit scale.
    QList<QPointF> samples;
    const auto ratio = window.effectiveDevicePixelRatio();
    int lastY = 0;
    for (int y = 0; y < image.height(); ++y) {
        int first = -1, last = -1;
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixelColor(x,y).lightness() > 80) continue;
            if (first < 0) first = x;
            last = x;
        }
        if (last - first > 100 && y - lastY > 10 * ratio) {
            for (int i = 1; i < 10; ++i)
                samples.append(QPointF(first + (last-first) * i / 10., y) / ratio);
            lastY = y;
        }
    }
    QVERIFY(samples.size() >= 18);
    const int paints = canvas.paints;
    QTest::mousePress(&window, Qt::LeftButton, Qt::NoModifier, samples.first().toPoint());
    QList<qint64> times;
    qint64 grabs = 0;
    for (int i = 0; i < 240; ++i) {
        const auto pos = samples.at((i * 13 + 7) % samples.size());
        QMouseEvent move(QEvent::MouseMove, pos, window.mapToGlobal(pos), Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        clock.restart();
        QCoreApplication::sendEvent(&window, &move);
        times.append(clock.nsecsElapsed());
        if (i % 8 == 0) {
            clock.restart();
            window.grabWindow();
            grabs += clock.nsecsElapsed();
        }
    }
    QTest::mouseRelease(&window, Qt::LeftButton, Qt::NoModifier, samples.last().toPoint());
    window.grabWindow();
    std::sort(times.begin(), times.end());
    qInfo() << "Office page render ms" << render / 1e6 << "drag median / p95 ms"
            << times.at(120) / 1e6 << times.at(228) / 1e6 << "grab mean ms" << grabs / 30e6
            << "page repaints" << canvas.paints - paints;
    QCOMPARE(canvas.paints, paints);
    const auto selected = window.grabWindow();
    QVERIFY(selected != image);
    bool highlighted = false;
    for (const auto &sample : samples) {
        const QColor c = selected.pixelColor((sample * ratio).toPoint());
        if (c.blue() > c.red() + 20) highlighted = true;
    }
    QVERIFY(highlighted);
#endif
}

static void verifyDocumentLeaves(QQuickWindow *window, QQuickItem *surface,
                                 bool checkSize, QQuickItem *dropdown = nullptr)
{
    QList<QQuickItem *> pending{surface};
    if (dropdown)
        pending.append(dropdown);
    int leaves = 0;
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        if (!item->isVisible()) continue;
        pending.append(item->childItems());
        const QByteArray type = item->metaObject()->className();
        if (!item->inherits("QQuickText") && !item->inherits("QQuickTextInput")
            && !item->inherits("QQuickTextEdit") && !item->inherits("QQuickImage")
            && !qobject_cast<OfficeCanvas *>(item))
            continue;
        ++leaves;
        const auto origin = item->mapToItem(window->contentItem(), QPointF());
        const auto pt = origin * window->devicePixelRatio();
        QVERIFY2(!item->objectName().isEmpty(), type.constData());
        if (item->inherits("QQuickImage")) {
            QVERIFY2(!item->property("source").toUrl().isEmpty(), qPrintable(item->objectName()));
            QCOMPARE(item->property("status").toInt(), 1); // Image.Ready
        }
        QVERIFY2(qAbs(pt.x() - qRound(pt.x())) < .001 && qAbs(pt.y() - qRound(pt.y())) < .001,
                 qPrintable(QString("%1 at %2,%3").arg(item->objectName()).arg(pt.x()).arg(pt.y())));
        QCOMPARE(item->mapToItem(window->contentItem(), QPointF(1,0)) - origin, QPointF(1,0));
        QCOMPARE(item->mapToItem(window->contentItem(), QPointF(0,1)) - origin, QPointF(0,1));
        if (checkSize) {
            const auto extent = item->size() * window->devicePixelRatio();
            QVERIFY2(qAbs(extent.width() - qRound(extent.width())) < .001
                        && qAbs(extent.height() - qRound(extent.height())) < .001,
                     qPrintable(QString("%1 size %2,%3").arg(item->objectName())
                         .arg(extent.width()).arg(extent.height())));
        }
    }
    QVERIFY2(leaves >= 9, qPrintable(QString("Only %1 visible document leaves").arg(leaves)));
}

static QVariantMap previewScene(const QString &resource, const QString &name, bool active = true)
{
    const QString mode = resource.isEmpty() ? "pending"
        : resource.startsWith("markdown-") ? "markdown" : "office";
    const QVariantMap document{{"id", "quick"}, {"kind", "quick_view"}, {"mode", mode},
        {"documentKey", resource}, {"baseName", name}, {"path", name}};
    const QVariantMap preview{{"id", "quick"}, {"kind", "quickViewPanel"}, {"side", 1},
        {"active", active}, {"sourceSide", 0}, {"sourcePanelId", "left"}, {"previewKind", mode},
        {"contentKey", resource}, {"name", name}, {"sizeText", "1.2 KB"}, {"surface", document}};
    const QVariantMap panel{{"id", "left"}, {"side", 0}, {"active", !active},
        {"path", "/tmp"}, {"title", "Files"}, {"presentation", "list"}, {"entries", QVariantList{}}};
    auto scene = documentScene({});
    scene.remove("surface");
    scene["presentation"] = "qml";
    scene["menuBar"] = QVariantMap{{"items", QVariantList{}}};
    scene["shell"] = QVariantMap{{"id", "shell"}, {"showPanels", true}, {"terminalActive", false},
        {"showLeftPanel", true}, {"showRightPanel", true}, {"activePanel", active ? 1 : 0},
        {"panels", QVariantList{panel}}, {"quickViews", QVariantList{preview}},
        {"commandLine", QVariantMap{{"visible", false}}}};
    return scene;
}

void F4DocumentSurfaceTests::quickViewCsvToggle()
{
    const auto pending = previewScene("", "Inventory.csv", false);
    const auto opened = previewScene("csv-test", "Inventory.csv", false);
    auto closed = pending;
    auto shell = closed.value("shell").toMap();
    shell["quickViews"] = QVariantList{};
    closed["shell"] = shell;
    DocumentFixture fixture(closed, 705);
    auto *window = fixture.window;
    QVERIFY(window);
    QSignalSpy resets(fixture.shell.surfaceRegistry(), &SurfaceRegistry::shellChanged);
    fixture.shell.setScene(pending);
    fixture.shell.setScene(opened);
    auto *dock = window->findChild<QQuickItem *>("quickViewPanel-1");
    QVERIFY(dock && dock->isVisible());
    QPointer<OfficeCanvas> canvas = dock->findChild<OfficeCanvas *>("officeCanvas");
    QVERIFY(canvas);
    QTRY_COMPARE(canvas->separator(), ";");
    QCOMPARE(resets.size(), 0);
    for (int i = 0; i < 3; ++i) {
        fixture.shell.setScene(closed);
        QCoreApplication::processEvents();
        QVERIFY(!dock->isVisible());
        QVERIFY(canvas && !canvas->isVisible() && canvas->sheets().isEmpty());
        if (i % 2 == 0)
            fixture.shell.setScene(pending);
        fixture.shell.setScene(opened);
        QCOMPARE(dock->findChild<OfficeCanvas *>("officeCanvas"), canvas.data());
        QTRY_VERIFY(canvas->isVisible());
        QCOMPARE(canvas->separator(), ";");
    }
    QCOMPARE(resets.size(), 0);
    fixture.office.delay = 80;
    fixture.shell.setScene(closed);
    fixture.shell.setScene(opened);
    const auto slow = QString::number(fixture.office.calls);
    fixture.shell.setScene(closed);
    QVERIFY(fixture.office.cancelled.contains(slow));
    QTest::qWait(100);
    QVERIFY(canvas && canvas->sheets().isEmpty());
    QCOMPARE(resets.size(), 0);
    // A real panel change must still reach the whole shell.
    shell["activePanel"] = 1;
    closed["shell"] = shell;
    fixture.shell.setScene(closed);
    QCOMPARE(resets.size(), 1);
}

void F4DocumentSurfaceTests::quickViewDocuments()
{
    DocumentFixture fixture(previewScene("csv-test", "Inventory.csv", false), 705);
    auto *window = fixture.window;
    QVERIFY(window);
    window->resize(1133, 705);
    QTRY_VERIFY(window->findChild<QQuickItem *>("quickViewPanel-1"));
    auto *dock = window->findChild<QQuickItem *>("quickViewPanel-1");
    QTRY_VERIFY(dock->isVisible());
    auto capture = [&](const QString &mode) {
        QTest::qWait(70);
        const auto image = window->grabWindow();
        QVERIFY(!image.isNull());
        if (qEnvironmentVariableIsSet("F4_OFFICE_CAPTURE")) {
            const QRectF rect(dock->mapToScene(QPointF()) * window->devicePixelRatio(),
                              dock->size() * window->devicePixelRatio());
            QVERIFY(image.copy(rect.toRect()).save(qEnvironmentVariable("F4_OFFICE_CAPTURE") + "dock-" + mode + ".png"));
        }
        verifyDocumentLeaves(window, dock, true);
        auto *size = dock->findChild<QQuickItem *>("quickViewSizeText-1");
        QVERIFY(size && size->isVisible());
        QVERIFY2(!size->property("truncated").toBool(), qPrintable(QString("Header size truncated at %1 physical pixels")
            .arg(size->width() * window->devicePixelRatio())));
    };
    auto show = [&](const QString &key, const QString &name) {
        fixture.shell.setScene(previewScene(key, name));
        QCoreApplication::processEvents();
    };
    QTRY_VERIFY(dock->findChild<OfficeCanvas *>("officeCanvas"));
    auto *canvas = dock->findChild<OfficeCanvas *>("officeCanvas");
    QTRY_COMPARE(canvas->separator(), ";");
    QVERIFY(canvas->isVisible());
    QVERIFY(!dock->findChild<QQuickItem *>("officeTitle")->isVisible());
    auto *grid = window->findChild<QQuickItem *>("vtuiGrid");
    QVERIFY(grid);
    grid->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Down);
    QVERIFY(canvas->cellInfo().startsWith("A1"));
    const int calls = fixture.office.calls;
    show("csv-test", "Inventory.csv");
    QTest::keyClick(window, Qt::Key_Down);
    QTRY_VERIFY(canvas->cellInfo().startsWith("A2"));
    QCOMPARE(fixture.office.calls, calls);
    QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
    QCOMPARE(QGuiApplication::clipboard()->text(), "Boxes, small");
    capture("csv");
    QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
    QTRY_VERIFY(dock->findChild<QQuickItem *>("officeFindInput")->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(grid->hasActiveFocus());

    QSignalSpy shellResets(fixture.shell.surfaceRegistry(), &SurfaceRegistry::shellChanged);
    QSignalSpy updates(fixture.shell.surfaceRegistry(), &SurfaceRegistry::quickViewWindowsChanged);
    fixture.office.delay = 80;
    show("tsv-test", "pending.tsv");
    QTRY_VERIFY(fixture.office.calls > calls);
    const auto slow = QString::number(fixture.office.calls);
    show("", "Book.xlsx");
    QVERIFY(fixture.office.cancelled.contains(slow));
    fixture.office.delay = 0;
    show("office-test", "Book.xlsx");
    QCOMPARE(dock->findChild<OfficeCanvas *>("officeCanvas"), canvas);
    QTRY_COMPARE(canvas->sheets().size(), 2);
    QTRY_COMPARE(canvas->moreRows(), 0);
    auto withTabs = previewScene("office-test", "Book.xlsx");
    withTabs["workspaceTabs"] = QVariantMap{{"visible", true}, {"tabs", QVariantList{
        QVariantMap{{"id", "workspace-tab-11"}, {"number", 1}, {"text", "First"}, {"active", true}},
        QVariantMap{{"id", "workspace-tab-18"}, {"number", 2}, {"text", "Second"}}}}};
    fixture.shell.setScene(withTabs);
    QCoreApplication::processEvents();
    QTest::keyClick(window, Qt::Key_PageDown, Qt::ControlModifier);
    QVERIFY(!fixture.office.queries.contains("sheet:1"));
    show("office-test", "Book.xlsx");
    QTest::keyClick(window, Qt::Key_PageDown, Qt::ControlModifier);
    QTRY_VERIFY(fixture.office.queries.contains("sheet:1"));
    QTest::qWait(100); // Deliver the obsolete transport callback as well.
    QCOMPARE(canvas->sheets().size(), 2);
    capture("workbook");
    window->resize(565, 533);
    capture("narrow");
    auto *next = dock->findChild<QQuickItem *>("officeNext");
    auto *search = dock->findChild<QQuickItem *>("officeSearch");
    QVERIFY(next && search);
    QVERIFY(next->mapToScene({next->width(), 0}).x() <= search->mapToScene(QPointF()).x());
    window->resize(1133, 705);
    show("", "Report.docx");
    show("office-test", "Report.docx");
    QTRY_VERIFY(!canvas->sheets().size() && canvas->isVisible());
    auto *office = dock->findChild<QQuickItem *>("officeSurface");
    QTRY_COMPARE(office->property("pages").toInt(), 2);
    QTest::keyClick(window, Qt::Key_PageDown);
    QTRY_COMPARE(office->property("page").toInt(), 1);
    QTRY_VERIFY(!office->property("busy").toBool());
    capture("word");

    show("markdown-1", "Guide.md");
    QTRY_VERIFY(dock->findChild<MarkdownDocument *>());
    auto *md = dock->findChild<MarkdownDocument *>();
    QTRY_COMPARE(md->headingCount(), 2);
    QCOMPARE(md->search("Hello"), 1);
    capture("markdown");
    QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
    QTRY_VERIFY(dock->findChild<QQuickItem *>("markdownSearchInput")->hasActiveFocus());
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(grid->hasActiveFocus());
    // Cross multiple publication boundaries. The formatting, anchor map and
    // selection must still refer to the same positions as the rendered text.
    auto *page = dock->findChild<QQuickItem *>("markdownText");
    auto *textDocument = page->property("textDocument").value<QQuickTextDocument *>();
    QVERIFY(textDocument);
    auto *original = textDocument->textDocument();
    fixture.office.markdown = QByteArray("# Start\n\n")
        + QByteArray("Repeated **paragraph**.\n\n").repeated(188)
        + "| Name | Value |\n|---|---|\n| One | 1 |\n| Two | 2 |\n\n"
        + QByteArray("More paragraphs.\n\n").repeated(380)
        + "## Final\n\n[End link](last.md)\n";
    QSignalSpy firstBlocks(md, &MarkdownDocument::firstBlocksReady);
    QSignalSpy complete(md, &MarkdownDocument::loaded);
    show("markdown-long", "Chapters.md");
    QTRY_COMPARE(complete.size(), 1);
    QCOMPARE(firstBlocks.size(), 1);
    QCOMPARE(original, textDocument->textDocument());
    QCOMPARE(md->search("Repeated paragraph."), 188);
    QCOMPARE(md->search("More paragraphs."), 380);
    QCOMPARE(md->search("Final"), 1);
    QCOMPARE(md->matchAt(0), md->anchorPosition("final"));
    QCOMPARE(md->search("End link"), 1);
    QCOMPARE(md->links().last().toMap().value("start").toInt(), md->matchAt(0));
    fixture.office.markdown = QByteArray("# Large\n\n") + QByteArray("## Many\n\nSome text\n\n").repeated(5000);
    show("markdown-2", "Large.md");
    QTRY_VERIFY(dock->findChild<QQuickItem *>("markdownSurface")->property("sourceReady").toBool());
    fixture.office.markdown = "# Last\n\nFinal preview";
    show("markdown-3", "Last.md");
    QTRY_COMPARE(md->headingCount(), 1);
    QCOMPARE(md->search("Final preview"), 1);
    show("csv-test", "Last.csv");
    QTRY_VERIFY(!dock->findChild<MarkdownDocument *>());
    QTRY_VERIFY(dock->findChild<OfficeCanvas *>("officeCanvas"));
    QTRY_COMPARE(dock->findChild<OfficeCanvas *>("officeCanvas")->separator(), ";");
    QCOMPARE(shellResets.size(), 0);
    QVERIFY(updates.size() >= 9);
}

void F4DocumentSurfaceTests::nativeOfficeDocument_data()
{
    QTest::addColumn<QString>("fileName");
    QTest::addColumn<QString>("resource");
    QTest::newRow("workbook") << QString("Inventory.xlsx") << QString("office-test");
    QTest::newRow("csv") << QString("Inventory.CsV") << QString("csv-test");
    QTest::newRow("tsv") << QString("Inventory.tsv") << QString("tsv-test");
}

void F4DocumentSurfaceTests::nativeOfficeDocument()
{
    QFETCH(QString, fileName);
    QFETCH(QString, resource);
    const bool delimited = resource != "office-test";
    auto frame = viewerFrame(0, 0, 0, 1);
    frame["mode"] = "office";
    frame["documentKey"] = resource;
    frame["baseName"] = fileName;
    auto scene = documentScene(frame);
    scene.insert("menuBar", QVariantMap{{"items", QVariantList{}}});
    DocumentFixture fixture(scene, 700);
    auto *window = fixture.window;
    QVERIFY(window);
    window->resize(1133, 705);
    auto *surface = window->findChild<QQuickItem *>("officeSurface");
    QVERIFY(surface);
    auto *canvas = surface->findChild<OfficeCanvas *>("officeCanvas");
    QVERIFY(canvas);
    auto checkGrid = [window, surface, canvas, delimited](QQuickItem *dropdown = nullptr) {
        QTest::qWait(100);
        const auto image = window->grabWindow();
        QVERIFY(!image.isNull());
        const auto center = (canvas->mapToScene(canvas->boundingRect().center())
                             * window->devicePixelRatio()).toPoint();
        if (!surface->property("grid").toBool()) {
            const auto paper = image.pixelColor(center);
            QVERIFY2(paper.lightness() > 245, qPrintable(QString("Paper at %1,%2 was %3")
                .arg(center.x()).arg(center.y()).arg(paper.name())));
        }
        if (qEnvironmentVariableIsSet("F4_OFFICE_CAPTURE")) {
            const QString mode = delimited ? QString::fromLatin1(QTest::currentDataTag()) + (dropdown ? "-menu" : "")
                : surface->property("finding").toBool() ? "find"
                : surface->property("grid").toBool() ? "grid" : "page";
            QVERIFY(image.save(qEnvironmentVariable("F4_OFFICE_CAPTURE") + mode + ".png"));
        }
        verifyDocumentLeaves(window, surface, delimited, dropdown);
        const auto end = canvas->mapToItem(window->contentItem(), QPointF(canvas->width(),canvas->height()))
            * window->devicePixelRatio();
        QVERIFY2(qAbs(end.x() - qRound(end.x())) < .001 && qAbs(end.y() - qRound(end.y())) < .001,
                 qPrintable(QString("Office canvas corner at %1,%2").arg(end.x()).arg(end.y())));
    };
    QTRY_VERIFY(!fixture.office.queries.isEmpty());
    QCOMPARE(fixture.office.queries.first(), "sheet:0");
    QTRY_COMPARE(canvas->sheets().size(), delimited ? 1 : 2);
    QTRY_COMPARE(canvas->moreRows(), 0);
    // Sample the painted grid with B2 active. A theme change must repaint the
    // existing canvas without restarting the stream or losing the selection.
    const auto checkSheetColors = [&](bool light) {
        const auto color = [window](const char *name) { return window->property(name).value<QColor>(); };
        const auto dpr = window->effectiveDevicePixelRatio();
        const auto origin = (canvas->mapToScene(QPointF()) * dpr).toPoint();
        const int row = qRound(27 * dpr), a = qRound(76 * dpr);
        const int b = a + qRound((delimited ? 204 : 124) * dpr);
        const int c = b + qRound((delimited ? 92 : 124) * dpr);
        const auto background = QColor::fromRgba(surface->property("color").value<QColor>().rgba());
        const auto *icon = window->findChild<QQuickItem *>("officeSearchIcon");
        QVERIFY(icon && icon->isVisible());
        QTRY_COMPARE(icon->property("status").toInt(), 1); // The tinted image is ready.
        QTRY_COMPARE_WITH_TIMEOUT(window->grabWindow().pixelColor(origin + QPoint(a + 5, row + 4)), background, 1000);
        const auto image = window->grabWindow();
        const auto pixel = [&](int x, int y) { return image.pixelColor(origin + QPoint(x, y)); };
        const auto hasInk = [&](int x, int right, int y, const QColor &ink) {
            for (int j = y + 3; j < y + row - 3; ++j) {
                for (int i = x + 3; i < right - 3; ++i) {
                    const auto p = pixel(i, j);
                    if (qAbs(p.red() - ink.red()) < 22 && qAbs(p.green() - ink.green()) < 22
                        && qAbs(p.blue() - ink.blue()) < 22)
                        return true;
                }
            }
            return false;
        };
        QCOMPARE(pixel(b - 1, row + 5), color("separatorColor"));
        QCOMPARE(pixel(b - 2, row + 5), background);
        QCOMPARE(pixel(b + 5, 2 * row + 5), color("panelSelectionBg"));
        QCOMPARE(pixel(b, 2 * row + 6), color("activeBorder"));
        QCOMPARE(pixel(b + 5, 5), color("selectedBg"));
        QCOMPARE(pixel(5, 2 * row + 5), color("selectedBg"));
        QVERIFY(hasInk(a, b, row, color("textColor")));
        if (delimited) {
            QCOMPARE(pixel(a + 5, 2 * row + 5), color("panelSelectionBg"));
            QCOMPARE(pixel(c + 10, 7 * row), background);
            if (light) {
                QCOMPARE(pixel(a + 5, 5), color("panelPathBg"));
                if (qEnvironmentVariableIsSet("F4_OFFICE_CAPTURE"))
                    QVERIFY(image.save(qEnvironmentVariable("F4_OFFICE_CAPTURE") + "csv-light.png"));
                const auto corner = (icon->mapToScene(QPointF()) * dpr).toPoint() - origin;
                QVERIFY(hasInk(corner.x(), corner.x() + qRound(icon->width() * dpr),
                               corner.y(), color("textColor")));
            }
        } else {
            // A default black font on the dark grid needs the themed ink.
            // Explicit high-contrast Excel colors and light fills stay intact.
            QCOMPARE(pixel(b + 5, row + 4), QColor("#ffe79a"));
            QVERIFY(hasInk(b, c, row, QColor("#643200")));
            QCOMPARE(pixel(c + 5, row + 4), QColor("#f5f5ef"));
            QVERIFY(hasInk(c, c + qRound(124 * dpr), row, Qt::black));
            QTest::keyClick(window, Qt::Key_Up);
            const auto selected = window->grabWindow().pixelColor(origin + QPoint(b + 5, row + 4));
            QVERIFY(selected != pixel(b + 5, row + 4));
            QVERIFY(selected != color("panelSelectionBg"));
            QTest::keyClick(window, Qt::Key_Down);
        }
    };
    if (delimited) {
        auto find = [window](const char *name) { return window->findChild<QQuickItem *>(name); };
        auto *separator = find("officeSeparator");
        QVERIFY(separator && separator->isVisible());
        QCOMPARE(separator->property("currentIndex").toInt(), 0);
        const auto expected = resource == "csv-test" ? ";" : "Tab";
        QVERIFY(separator->property("displayText").toString().contains(expected));
        for (auto *name : {"officeMode", "officePrevious", "officeNext", "officePosition", "officeTab-0"})
            QVERIFY2(!find(name) || !find(name)->isVisible(), name);
        QCOMPARE(canvas->cellInfo(), QString("A1    Item"));
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(canvas->cellInfo(), QString("B2    0012"));
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QString("Boxes, small\t0012"));
        checkGrid();
        checkSheetColors(false);
        if (resource == "csv-test") {
            const auto calls = fixture.office.calls;
            auto *palette = window->property("themePaletteObject").value<QObject *>();
            QVERIFY(palette);
            const QMap<QByteArray, QColor> light{
                {"windowBackgroundColor", QColor("#fbfcff")}, {"galleryPanelBackgroundColor", QColor("#1000467b")},
                {"panelPathBg", QColor("#dce6f0")}, {"separatorColor", QColor("#b3c2d2")},
                {"selectedBg", QColor("#afcff5")}, {"panelSelectionBg", QColor("#d1e6fb")},
                {"activeBorder", QColor("#135a9d")}, {"textColor", QColor("#152538")},
                {"mutedText", QColor("#526377")}, {"controlBg", QColor("#fafcff")},
                {"controlBorder", QColor("#708bad")}, {"titleBarBg", QColor("#e6ecf2")},
                {"chromeText", QColor("#314960")}
            };
            QMap<QByteArray, QVariant> original;
            const auto restore = qScopeGuard([&] {
                for (auto it = original.cbegin(); it != original.cend(); ++it)
                    palette->setProperty(it.key().constData(), it.value());
            });
            for (auto it = light.cbegin(); it != light.cend(); ++it) {
                original.insert(it.key(), palette->property(it.key().constData()));
                QVERIFY(palette->setProperty(it.key().constData(), it.value()));
            }
            checkSheetColors(true);
            QCOMPARE(canvas->cellInfo(), QString("B2    0012"));
            QCOMPARE(fixture.office.calls, calls);
        }
        checkSheetColors(false);
        QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Home);
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text().remove('\r'), QString("Shipping\n\"labels\""));
        QTest::keyClick(window, Qt::Key_Right, Qt::ShiftModifier);
        QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text().remove('\r'), QString("\"Shipping\n\"\"labels\"\"\"\t0022"));
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(surface->property("finding").toBool());
        QTest::keyClick(window, Qt::Key_T);
        QTest::keyClick(window, Qt::Key_A);
        QTRY_COMPARE(canvas->cellInfo(), QString("A3    Tape"));
        QTest::keyClick(window, Qt::Key_Escape);
        const auto anchor = separator->mapToScene(separator->boundingRect().center()).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, anchor);
        QTRY_VERIFY(find("semanticMenuPopup-officeSeparator"));
        auto *menu = find("semanticMenuPopup-officeSeparator");
        QTRY_VERIFY(menu->parentItem()->property("dropdownOpenSettled").toBool());
        QVERIFY(menu->mapToScene(QPointF()).y() >= window->property("menuTop").toReal() - .001);
        checkGrid(menu);
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(fixture.office.queries.contains("sheet:0:comma"));
        QTRY_COMPARE(canvas->cellInfo(), QString("A1    Item;Code;Price"));
        QTest::keyClick(window, Qt::Key_Down);
        QTRY_VERIFY(canvas->cellInfo().startsWith("A2"));
        for (const auto &query : std::as_const(fixture.office.queries))
            QVERIFY2(query.startsWith("sheet:"), qPrintable(query));
        return;
    }
    QVERIFY(fixture.office.queries.contains("more:2"));
    QCOMPARE(fixture.office.queries.count("sheet:0"), 2);
    QCOMPARE(canvas->cellInfo(), QString("A1    Inventory"));
    QTest::keyClick(window, Qt::Key_Right);
    QTest::keyClick(window, Qt::Key_Down);
    QCOMPARE(canvas->cellInfo(), QString("B2    =SUM(B3:B5)"));
    checkSheetColors(false);
    QTest::keyClick(window, Qt::Key_Left, Qt::ShiftModifier);
    QTest::keyClick(window, Qt::Key_C, Qt::ControlModifier);
    QCOMPARE(QGuiApplication::clipboard()->text(), QString("Boxes\t45"));
    QTest::keyClick(window, Qt::Key_PageDown, Qt::ControlModifier);
    QTRY_COMPARE(canvas->sheets().size(), 2);
    QTRY_COMPARE(canvas->moreRows(), 0);
    QVERIFY(fixture.office.queries.contains("sheet:1"));
    checkGrid();
    QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
    QTRY_VERIFY(surface->property("finding").toBool());
    for (auto key : {Qt::Key_L, Qt::Key_A, Qt::Key_S, Qt::Key_T}) QTest::keyClick(window, key);
    QTRY_VERIFY(canvas->cellInfo().contains("E100000"));
    QVERIFY(canvas->yPosition() > .99);
    checkGrid();
    QTest::keyClick(window, Qt::Key_Escape);
    auto *mode = surface->findChild<QQuickItem *>("officeMode");
    QVERIFY(mode);
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, mode->mapToScene(mode->boundingRect().center()).toPoint());
    QTRY_VERIFY2(!surface->property("grid").toBool(), qPrintable(fixture.office.queries.join(",")));
    QTRY_VERIFY(!surface->property("busy").toBool());
    QVERIFY2(surface->property("failure").toString().isEmpty(), qPrintable(surface->property("failure").toString()));
    QTRY_COMPARE(surface->property("pages").toInt(), 2);
    QVERIFY(!surface->property("grid").toBool());
    QVERIFY(canvas->isVisible());
    const auto paperCenter = (canvas->mapToScene(canvas->boundingRect().center())
                              * window->devicePixelRatio()).toPoint();
    fixture.office.delay = 75;
    QTest::keyClick(window, Qt::Key_PageDown);
    QVERIFY(surface->property("busy").toBool());
    QVERIFY(canvas->isVisible());
    QTest::qWait(20);
    QVERIFY(window->grabWindow().pixelColor(paperCenter).lightness() > 245);
    fixture.office.delay = 0;
    QTRY_VERIFY(!surface->property("busy").toBool());
    QCOMPARE(surface->property("page").toInt(), 1);
#if defined(QT_PDF_LIB)
    QVERIFY(canvas->find("preview", false));
#endif
    checkGrid();
    auto *highlights = canvas->findChild<QQuickItem *>("officeHighlights");
    QVERIFY(highlights);
    QCOMPARE(highlights->mapToScene(QPointF()), canvas->mapToScene(QPointF()));
    const qreal ratio = window->devicePixelRatio();
    const auto rect = canvas->mapRectToScene(canvas->boundingRect());
    const auto bitmap = window->grabWindow();
    const auto bg = surface->property("color").value<QColor>();
    QCOMPARE(bitmap.pixelColor((rect.topLeft() * ratio).toPoint() + QPoint(8,8)), bg);
    QCOMPARE(bitmap.pixelColor((rect.bottomRight() * ratio).toPoint() - QPoint(8,8)), bg);
    QVERIFY(qAbs((rect.bottom() - surface->mapToScene(QPointF(0, surface->height())).y()) * ratio) < 1);
#if defined(QT_PDF_LIB)
    int marked = 0;
    QPoint marker;
    for (int y = 0; y < bitmap.height(); ++y) {
        for (int x = bitmap.width() / 4; x < bitmap.width() * 3 / 4; ++x) {
            const auto c = bitmap.pixelColor(x,y);
            if (c.blue() > c.red() + 40) {
                ++marked;
                marker = QPoint(x,y);
            }
        }
    }
    QVERIFY2(marked > 4 && rect.contains(marker / ratio), qPrintable(
        QString("Office selection has %1 pixels ending at %2,%3, canvas top %4")
            .arg(marked).arg(marker.x()).arg(marker.y()).arg(rect.top() * ratio)));
#endif
    const int fit = canvas->zoom();
    QVERIFY(fit > 0 && fit < 100);
    QCOMPARE(canvas->xSpan(), 1.);
    QCOMPARE(canvas->ySpan(), 1.);
    frame["officeCommand"] = "Viewer.OfficeZoomIn";
    frame["officeSequence"] = 1;
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE(canvas->zoom(), fit + 10);
    frame["officeSequence"] = 2;
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE(canvas->zoom(), fit + 20);
    auto *motion = surface->findChild<QObject *>("officeWheelMotion");
    auto *input = surface->findChild<QQuickItem *>("officeScrollInput");
    auto *scroll = surface->findChild<QQuickItem *>("officeScroll");
    QVERIFY(motion && scroll && input);
    const auto y = [scroll] { return scroll->property("contentY").toReal(); };
    const QPoint center = rect.center().toPoint();
    auto wheel = [&](int angle, int pixels = 0, Qt::ScrollPhase phase = Qt::NoScrollPhase) {
        QWheelEvent event(center, window->mapToGlobal(center), QPoint(0, pixels),
                          QPoint(0, angle), Qt::NoButton, Qt::NoModifier, phase, false);
        QCoreApplication::sendEvent(window, &event);
    };
    canvas->setZoom(150);
    canvas->scrollTo(0,0);
    wheel(-120);
    QVERIFY(motion->property("running").toBool());
    QTRY_COMPARE(y(), qRound(120 * ratio) / ratio);
    QVERIFY(canvas->yPosition() > 0);
    const qreal previous = y();
    wheel(0, 0, Qt::ScrollBegin);
    wheel(-120, -13, Qt::ScrollUpdate);
    QCOMPARE(y(), previous + 13);
    wheel(0, 0, Qt::ScrollEnd);
    QTest::mouseClick(window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY(input->property("scrollingMode").toBool());
    QTest::mouseMove(window, center + QPoint(0,140));
    QTRY_VERIFY(y() > previous + 16);
    QTest::mouseClick(window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY(!input->property("scrollingMode").toBool());
    QTest::keyClick(window, Qt::Key_0, Qt::ControlModifier);
    QTRY_COMPARE(canvas->zoom(), fit);
    const int calls = fixture.office.calls;
    wheel(120);
    QTRY_COMPARE(surface->property("page").toInt(), 0);
    QCOMPARE(fixture.office.calls, calls);
    QTest::qWait(200);
    QTest::mouseClick(window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY(input->property("scrollingMode").toBool());
    QTest::mouseMove(window, center + QPoint(0,175));
    QTRY_COMPARE(surface->property("page").toInt(), 1);
    QTest::mouseClick(window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY(!input->property("scrollingMode").toBool());
    QCOMPARE(fixture.office.calls, calls);
    window->resize(975, 540);
    QTRY_VERIFY(canvas->zoom() < fit);
    QCOMPARE(canvas->ySpan(), 1.);
    checkGrid();
    fixture.shell.setScene(documentScene(viewerFrame(0, 0, 0, 1)));
    QTRY_VERIFY(!window->findChild<QQuickItem *>("officeSurface"));
}

void F4DocumentSurfaceTests::markdownCodeBlocks()
{
    auto frame = viewerFrame(0, 0, 0, 1);
    frame["mode"] = "markdown";
    frame["documentKey"] = "code-blocks";
    frame["markdownSource"] = QStringLiteral(
        "Before `inline` text.\n\n"
        "```json\n{\n  \"ключ\": 42,\n\n  \"valid\": true\n}\n```\n\n"
        "```json\n{\"next\": \"value\"}\n```\n\n"
        "After\n\n```python\ndef twice(x):\n    return x * 2  # result\n```\n\n"
        "```\nconst flag = true;\n```\n\n"
        "```text\nconst flag = false;\n```\n\n"
        "```cpp\n/* starts\n   ends */ int count = 0;\n```\n\nEnd");
    DocumentFixture fixture(documentScene(frame), 828);
    auto *w = fixture.window;
    QVERIFY(w);
    auto *page = w->findChild<QQuickItem *>("markdownText");
    auto *scroll = w->findChild<QQuickItem *>("markdownScroll");
    auto *background = w->findChild<QQuickItem *>("markdownCodeBackground");
    QVERIFY(page && scroll && background);
    QTRY_VERIFY(page->height() > 200);
    QTest::qWait(100);
    auto *target = page->property("textDocument").value<QQuickTextDocument *>();
    QVERIFY(target && target->textDocument());
    auto *doc = target->textDocument();
    const auto dpr = w->devicePixelRatio();
    const auto origin = page->mapToScene(QPointF());
    QCOMPARE(background->mapToScene(QPointF()), origin);
    QCOMPARE(background->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
    QCOMPARE(background->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
    for (const auto edge : {origin, background->mapToScene(QPointF(background->width(), background->height()))}) {
        QVERIFY(qAbs(edge.x() * dpr - qRound(edge.x() * dpr)) < .001);
        QVERIFY(qAbs(edge.y() * dpr - qRound(edge.y() * dpr)) < .001);
    }
    const auto colorAt = [doc](const QString &word) -> QColor {
        const auto cursor = doc->find(word, 0, QTextDocument::FindCaseSensitively);
        if (cursor.isNull())
            return {};
        const int offset = cursor.selectionStart() - cursor.block().position();
        const auto spans = cursor.block().layout()->formats();
        for (const auto &span : spans)
            if (span.start <= offset && offset < span.start + span.length)
                return span.format.foreground().color();
        return {};
    };
    const auto key = colorAt("ключ"), number = colorAt("42"), literal = colorAt("true");
    QVERIFY(key.isValid() && number.isValid() && literal.isValid());
    QVERIFY(key != number && number != literal && literal != key);
    QVERIFY(colorAt("value").isValid() && colorAt("value") != key);
    QVERIFY(colorAt("def").isValid() && colorAt("def") != colorAt("twice"));
    QVERIFY(colorAt("result").isValid());
    QCOMPARE(colorAt("starts"), colorAt("result"));
    QCOMPARE(colorAt("ends"), colorAt("result"));
    QVERIFY(colorAt("int").isValid() && colorAt("int") != colorAt("ends"));
    QVERIFY(colorAt("const").isValid()); // No language on this fence.
    QVERIFY(!colorAt("false").isValid()); // Explicit plain text.
    QVERIFY(!colorAt("After").isValid());
    QVERIFY(doc->find("inline").charFormat().background().style() != Qt::NoBrush);
    QCOMPARE(doc->find("valid").charFormat().background().style(), Qt::NoBrush);
    QVERIFY(doc->toPlainText().contains("42,\n\n  \"valid\": true"));
    const auto image = w->grabWindow();
    QVERIFY(!image.isNull());
    if (qEnvironmentVariableIsSet("F4_MARKDOWN_CODE_CAPTURE"))
        QVERIFY(image.save(qEnvironmentVariable("F4_MARKDOWN_CODE_CAPTURE")));
    const auto rectAt = [doc](const QString &word) {
        return doc->documentLayout()->blockBoundingRect(doc->find(word).block());
    };
    // Sample the composited pixels. The theme's panel shade is translucent.
    const auto row = [&](const QString &word) {
        return qRound((origin.y() + rectAt(word).center().y()) * dpr);
    };
    const auto right = qRound((origin.x() + page->width() - 12) * dpr);
    const auto plain = image.pixel(right, row("Before"));
    const auto shade = image.pixel(right, row("42"));
    QVERIFY(shade != plain);
    for (int y = row("{"); y <= row("}"); ++y)
        QCOMPARE(image.pixel(right, y), shade);
    QCOMPARE(image.pixel(qRound((origin.x() + 5) * dpr), row("valid")), shade);
    QCOMPARE(image.pixel(right, (row("}") + row("next")) / 2), plain);
    QCOMPARE(image.pixel(right, row("next")), shade);
    QCOMPARE(image.pixel(right, row("After")), plain);

    // The text node must actually render the extra QTextLayout formats.
    const auto jsonLine = rectAt("42").translated(origin);
    const auto hasInk = [&](QColor ink) {
        for (int y = qRound(jsonLine.top() * dpr); y < qRound(jsonLine.bottom() * dpr); ++y) {
            for (int x = qRound(jsonLine.left() * dpr); x < right; ++x) {
                const auto pixel = image.pixelColor(x, y);
                if (qAbs(pixel.red() - ink.red()) < 24 && qAbs(pixel.green() - ink.green()) < 24
                    && qAbs(pixel.blue() - ink.blue()) < 24)
                    return true;
            }
        }
        return false;
    };
    QVERIFY(hasInk(key));
    QVERIFY(hasInk(number));

    // Reflow and selection preserve the same syntax ranges.
    const auto original = doc->find("valid").block().layout()->formats();
    const auto selected = doc->find("ключ");
    QVERIFY(QMetaObject::invokeMethod(page, "select", Q_ARG(int, selected.selectionStart()),
                                     Q_ARG(int, selected.selectionEnd())));
    QCOMPARE(page->property("selectedText").toString(), QStringLiteral("ключ"));
    w->resize(580, 665);
    QTRY_VERIFY(page->width() < 560);
    QTest::qWait(50);
    QCOMPARE(doc->find("valid").block().layout()->formats(), original);
    const auto resized = w->grabWindow();
    const auto edge = (page->mapToScene(QPointF(page->width() - 12, rectAt("42").center().y())) * dpr).toPoint();
    QCOMPARE(resized.pixel(edge), shade);
    QCOMPARE(resized.pixel(edge + QPoint(qRound(20 * dpr), 0)), plain);
}

void F4DocumentSurfaceTests::documentKeyBarRoutesLocalShortcuts()
{
    auto frame = viewerFrame(0, 0, 0, 1);
    frame["mode"] = "markdown";
    frame["markdownSource"] = "# Guide\n\nRead me";
    auto scene = documentScene(frame);
    QVariantList items;
    for (int i = 1; i <= 12; ++i)
        items.append(QVariantMap{{"key", QString("F%1").arg(i)}, {"text", i == 3 ? "Exit" : "Action"}});
    items[8] = QVariantMap{{"key", "F9"}, {"text", "Main menu"}, {"icon", "menu"},
        {"alternatives", QVariantList{
            QVariantMap{{"modifier", "shift"}, {"text", "Main menu"}, {"icon", "menu"}},
            QVariantMap{{"modifier", "alt"}, {"text", "Toggle window size"}, {"icon", "maximize-2"}}
        }}};
    scene["keyBar"] = QVariantMap{{"visible", true}, {"items", items}};
    DocumentFixture fixture(scene);
    QVERIFY(fixture.window);
    auto *bar = fixture.window->findChild<QQuickItem *>("keyBar");
    auto *surface = fixture.window->findChild<QQuickItem *>("markdownSurface");
    QVERIFY(bar && surface);
    QTRY_VERIFY(surface->property("ready").toBool());
    const auto click = [&](int number, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        const auto point = bar->mapToScene(QPointF(bar->width() * (number - .5) / 12, bar->height() / 2));
        QTest::mouseClick(fixture.window, Qt::LeftButton, mods, point.toPoint());
    };
    click(7);
    QTRY_VERIFY(surface->property("finding").toBool());
    auto *query = surface->findChild<QQuickItem *>("markdownSearchInput");
    QVERIFY(query && query->hasActiveFocus());
    const auto barObject = fixture.engine.newQObject(bar);
    const auto f3 = [&]() { return barObject.property("ordinaryItems").property(2); };
    QCOMPARE(f3().property("text").toString(), "Next match");
    QCOMPARE(f3().property("alternatives").property(1).property("text").toString(), "Previous match");
    click(3);
    QVERIFY(surface->property("finding").toBool());
    QTest::keyClick(fixture.window, Qt::Key_Escape);
    QTRY_VERIFY(!surface->property("finding").toBool());
    QCOMPARE(f3().property("text").toString(), "Exit");
    const auto f9 = bar->mapToScene(QPointF(bar->width() * 8.5 / 12, bar->height() / 2));
    QTest::mouseClick(fixture.window, Qt::RightButton, Qt::NoModifier, f9.toPoint());
    auto *popup = fixture.window->findChild<QObject *>("keyBarAlternativeMenu");
    QVERIFY(popup);
    QTRY_VERIFY(popup->property("opened").toBool());
    const auto alternatives = fixture.engine.newQObject(popup).property("menuItems");
    QVERIFY(!barObject.property("keyBar").property("popup").toBool());
    QVERIFY(!fixture.window->property("localPopupKeyContext").value<QObject *>());
    QCOMPARE(alternatives.property("length").toInt(), 1);
    QCOMPARE(alternatives.property(0).property("shortcut").toString(), "Alt+F9");
    QTest::keyClick(fixture.window, Qt::Key_Escape);
    QTRY_VERIFY_WITH_TIMEOUT(!popup->property("visible").toBool(), 1000);
    fixture.shell.actions.clear();
    click(12, Qt::ShiftModifier);
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "presentation.toggle");
}

void F4DocumentSurfaceTests::viewerModeMenu()
{
    auto frame = viewerFrame(0, 0, 0, 1);
    frame["mode"] = "text";
    frame["viewerModes"] = QVariantList{
        QVariantMap{{"id", "text"}, {"text", "Text"}, {"icon", "file-text"}},
        QVariantMap{{"id", "hex"}, {"text", "Hex"}, {"icon", "binary"}},
        QVariantMap{{"id", "decode"}, {"text", "Disasm"}, {"icon", "file-code"}},
        QVariantMap{{"id", "markdown"}, {"text", "Markdown"}, {"icon", "book-open"}},
        QVariantMap{{"id", "office"}, {"text", "Office"}, {"icon", "file-type"}}
    };
    auto scene = documentScene(frame);
    QVariantList items;
    for (int i = 1; i <= 12; ++i)
        items.append(QVariantMap{{"key", QString("F%1").arg(i)}, {"text", i == 4 ? "Hex" : "Action"}});
    items[3] = QVariantMap{{"key", "F4"}, {"text", "Hex"}, {"icon", "binary"},
        {"alternatives", QVariantList{QVariantMap{{"modifier", "shift"}, {"text", "Other"}, {"icon", "search"}}}}};
    scene["keyBar"] = QVariantMap{{"visible", true}, {"items", items}};
    DocumentFixture fixture(scene);
    auto *w = fixture.window;
    QVERIFY(w);
    w->resize(1143, 657);
    auto *bar = w->findChild<QQuickItem *>("keyBar");
    auto *popup = w->findChild<QObject *>("keyBarAlternativeMenu");
    auto *list = w->findChild<QQuickItem *>("keyBarAlternativeList");
    QVERIFY(bar && popup && list);
    const auto click = [w](QQuickItem *item, Qt::MouseButton button) {
        QTest::mouseClick(w, button, Qt::NoModifier, item->mapToScene(item->boundingRect().center()).toPoint());
    };
    const auto find = [](QQuickItem *root, const QString &name) -> QQuickItem * {
        QList<QQuickItem *> pending{root};
        while (!pending.empty()) {
            auto *p = pending.takeLast();
            if (p->objectName() == name && p->isVisible())
                return p;
            pending.append(p->childItems());
        }
        return nullptr;
    };
    QTRY_VERIFY(qAbs(bar->width() - w->width()) < 1);
    QTRY_VERIFY(find(bar, "key-bar-action-4"));
    click(find(bar, "key-bar-action-4"), Qt::RightButton);
    QTRY_VERIFY(popup->property("opened").toBool());
    QTRY_VERIFY(find(list, "keyBarAlternative-shift"));
    const auto dpr = w->devicePixelRatio();
    auto *check = find(list, "keyBarAlternativeIcon-text");
    QVERIFY(check);
    QCOMPARE(check->property("source").toUrl(), fixture.icons.rasterizedLucideSource(
        "check", 16, dpr, w->property("textColor").value<QColor>(), 1.5));
    const auto image = w->grabWindow();
    QVERIFY(!image.isNull());
    if (qEnvironmentVariableIsSet("F4_VIEWER_MENU_CAPTURE"))
        QVERIFY(image.save(qEnvironmentVariable("F4_VIEWER_MENU_CAPTURE")));
    for (const auto &id : {"shift", "text", "hex", "decode", "markdown", "office"}) {
        for (const auto &part : {"Icon", "Label", "Shortcut"}) {
            const auto name = QString("keyBarAlternative%1-%2").arg(part, id);
            auto *leaf = find(list, name);
            QVERIFY2(leaf, qPrintable(name));
            const auto origin = leaf->mapToScene(QPointF());
            const auto pos = origin * dpr;
            const auto details = QString("%1 at (%2, %3) physical px").arg(name).arg(pos.x()).arg(pos.y());
            QVERIFY2(qAbs(pos.x() - qRound(pos.x())) < .001 && qAbs(pos.y() - qRound(pos.y())) < .001,
                     qPrintable(details));
            QCOMPARE(leaf->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0));
            QCOMPARE(leaf->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1));
            if (leaf->property("text").isValid() && leaf->property("text").toString().isEmpty())
                continue;
            const auto rect = QRect(pos.toPoint(), (leaf->size() * dpr).toSize()).intersected(image.rect());
            bool ink = false;
            for (int y = rect.top(); !ink && y <= rect.bottom(); ++y)
                for (int x = rect.left(); x <= rect.right(); ++x)
                    if (image.pixelColor(x, y).lightness() > 100) {
                        ink = true;
                        break;
                    }
            QVERIFY2(ink, qPrintable(name));
        }
    }
    QCOMPARE(list->property("count").toInt(), 6);
    QVERIFY(find(bar, "key-bar-label-4"));
    QVERIFY(!find(bar, "popup-key-row"));
    QCOMPARE(find(list, "keyBarAlternativeShortcut-hex")->property("text").toString(), "F4");
    QCOMPARE(fixture.engine.newQObject(popup).property("menuItems").property(0).property("icon").toString(), "check");
    fixture.shell.actions.clear();
    click(find(list, "keyBarAlternative-markdown"), Qt::LeftButton);
    QTRY_VERIFY(!popup->property("visible").toBool());
    QTRY_VERIFY(!fixture.shell.actions.empty());
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "viewer.setMode");
    QCOMPARE(fixture.shell.actions.last().value("target"), frame["id"]);
    QCOMPARE(fixture.shell.actions.last().value("mode").toString(), "markdown");

    // File Markdown uses the compact shortcut strip inherited from HelpView.
    frame["mode"] = "markdown";
    frame["markdownSource"] = "# Title";
    frame["id"] = "formatted";
    scene["surface"] = frame;
    scene["keyBar"] = QVariantMap{{"visible", true}, {"popup", true}, {"items", QVariantList{
        QVariantMap{{"key", "F4"}, {"vk", 115}, {"label", "Text"}, {"icon", "file-text"}}}}};
    fixture.shell.setScene(scene);
    QTRY_VERIFY(find(bar, "popup-key-action-0"));
    click(find(bar, "popup-key-action-0"), Qt::RightButton);
    QTRY_VERIFY(popup->property("opened").toBool());
    QTRY_VERIFY(find(list, "keyBarAlternative-office"));
    QVERIFY(find(bar, "popup-key-action-0"));
    QCOMPARE(find(list, "keyBarAlternativeShortcut-text")->property("text").toString(), "F4");
    fixture.shell.actions.clear();
    click(find(list, "keyBarAlternative-office"), Qt::LeftButton);
    QTRY_VERIFY(!fixture.shell.actions.empty());
    QCOMPARE(fixture.shell.actions.last().value("mode").toString(), "office");
    QCOMPARE(fixture.shell.actions.last().value("target").toString(), "formatted");
}

void F4DocumentSurfaceTests::nativeMarkdownDocument()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    QImage picture(940, 48, QImage::Format_RGB32);
    picture.fill(QColor("#1b79a6"));
    QVERIFY(picture.save(folder.filePath("test image.png")));
    auto frame = viewerFrame(0, 0, 0, 1);
    frame["localPath"] = folder.filePath("Guide.md");
    frame["mode"] = "markdown";
    frame["documentKey"] = "guide";
    frame["baseName"] = "Guide.md";
    const QString source = QStringLiteral(
        "# Quick start\n\nRead **bold text**, *italics*, ~~removed~~ and `code`. "
        "[Skip to examples](#examples)\n\n"
        "> Test a quote in the reader.\n\n"
        "- [x] First task\n- [ ] Second task\n\n"
        "| Feature | Status |\n|---|---|\n| Tables | Supported |\n\n"
        "```cpp\nint answer = 42;\n```\n\n"
        "## Пример\n\n![offline](https://example.org/image.png)\n\n")
        + QStringLiteral("An example paragraph that wraps at the available width. "
                         "A second sentence makes it span multiple lines in a narrow window.\n\n").repeated(40)
        + QStringLiteral("## Examples\n\nAnother test.\n\n## Examples\n\nTest done.\n\n"
                         "![illustration](test%20image.png)");
    frame["markdownSource"] = source;
    auto scene = documentScene(frame);
    scene.insert("menuBar", QVariantMap{{"items", QVariantList{}}});
    DocumentFixture fixture(scene, 700);
    QVERIFY(fixture.window);
    auto *window = fixture.window;
    window->resize(1133, 705);
    auto *surface = window->findChild<QQuickItem *>("markdownSurface");
    QVERIFY(surface);
    QTRY_VERIFY(surface->property("ready").toBool());
    auto *md = surface->findChild<MarkdownDocument *>();
    auto *page = surface->findChild<QQuickItem *>("markdownText");
    auto *scroll = surface->findChild<QQuickItem *>("markdownScroll");
    QVERIFY(md && page && scroll);
    auto *target = page->property("textDocument").value<QQuickTextDocument *>();
    QVERIFY(target);
    const QPointer<QTextDocument> accessibleDocument = target->textDocument();
    const auto *doc = target->textDocument();
    QCOMPARE(md->headings().size(), 4);
    QCOMPARE(md->links().size(), 1);
    QVERIFY(md->anchorPosition("examples-1") > md->anchorPosition("examples"));
    QVERIFY(md->anchorPosition(QStringLiteral("пример")) > 0);
    QVERIFY(doc->toPlainText().contains("bold text"));
    QVERIFY(!doc->toPlainText().contains("**"));
    QVERIFY(doc->toPlainText().contains("offline"));
    QVERIFY(!doc->toPlainText().contains("illustration"));
    auto imageFormat = [&] {
        return target->textDocument()->find(QString(QChar::ObjectReplacementCharacter))
            .charFormat().toImageFormat();
    };
    QVERIFY(imageFormat().name().startsWith("f4-image:"));
    QVERIFY(doc->find("bold text").charFormat().fontWeight() >= QFont::Bold);
    QVERIFY(doc->find("Tables").currentTable());
    QCOMPARE(doc->find("Tables").currentTable()->columns(), 2);
    QCOMPARE(doc->find("Tables").currentTable()->format().cellPadding(), 7.);
    QTRY_VERIFY(scroll->property("contentHeight").toReal() > 900);
    QTest::keyClick(window, Qt::Key_Tab);
    QTRY_COMPARE(page->property("selectedText").toString(), QString("Skip to examples"));
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_VERIFY(scroll->property("contentY").toReal() > 300);
    QTest::keyClick(window, Qt::Key_Backspace);
    QTRY_VERIFY(scroll->property("contentY").toReal() < 50);
    QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
    QTRY_VERIFY(surface->property("finding").toBool());
    for (auto key : {Qt::Key_T, Qt::Key_E, Qt::Key_S, Qt::Key_T})
        QTest::keyClick(window, key);
    QTRY_COMPARE(page->property("selectedText").toString(), QString("Test"));
    QTest::keyClick(window, Qt::Key_Return);
    QTRY_VERIFY(scroll->property("contentY").toReal() > 300);
    QTest::keyClick(window, Qt::Key_Return, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_VERIFY(scroll->property("contentY").toReal() < 100);
    QTest::qWait(120);
    const auto image = window->grabWindow();
    QVERIFY(!image.isNull());
    if (qEnvironmentVariableIsSet("F4_MARKDOWN_CAPTURE"))
        QVERIFY(image.save(qEnvironmentVariable("F4_MARKDOWN_CAPTURE")));
    QList<QQuickItem *> pending{surface};
    int leaves = 0;
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        if (!item->isVisible()) continue;
        pending.append(item->childItems());
        const QByteArray type = item->metaObject()->className();
        if (!type.startsWith("QQuickText") && !item->inherits("QQuickTextEdit")
                && !type.contains("Image"))
            continue;
        ++leaves;
        const QPointF origin = item->mapToItem(window->contentItem(), QPointF());
        const QPointF physical = origin * window->devicePixelRatio();
        QVERIFY2(!item->objectName().isEmpty(), type.constData());
        QVERIFY2(qAbs(physical.x() - qRound(physical.x())) < .001
                 && qAbs(physical.y() - qRound(physical.y())) < .001,
                 qPrintable(QString("%1 at %2,%3").arg(item->objectName())
                    .arg(physical.x()).arg(physical.y())));
        QCOMPARE(item->mapToItem(window->contentItem(), QPointF(1,0)) - origin, QPointF(1,0));
        QCOMPARE(item->mapToItem(window->contentItem(), QPointF(0,1)) - origin, QPointF(0,1));
    }
    QVERIFY(leaves >= 10);
    QTest::keyClick(window, Qt::Key_Escape);
    QTRY_VERIFY(!surface->property("finding").toBool());
    QTest::keyClick(window, Qt::Key_Equal, Qt::ControlModifier);
    QTRY_COMPARE(surface->property("zoom").toInt(), 110);
    QTest::keyClick(window, Qt::Key_0, Qt::ControlModifier);
    QTRY_COMPARE(surface->property("zoom").toInt(), 100);
    QTest::qWait(60);
    // Windows accessibility holds onto the TextEdit's original document.
    QCOMPARE(target->textDocument(), accessibleDocument.data());
    const qreal wide = scroll->property("contentHeight").toReal();
    window->resize(540, 555);
    QTRY_VERIFY(page->width() < 510);
    auto *toggle = surface->findChild<QQuickItem *>("markdownTool-panel-left");
    QVERIFY(toggle);
    if (!surface->property("outlineOpen").toBool())
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          toggle->mapToScene(toggle->boundingRect().center()).toPoint());
    QTRY_VERIFY_WITH_TIMEOUT(page->width() < 360, 1500);
    QTRY_VERIFY_WITH_TIMEOUT(scroll->property("contentHeight").toReal() > wide, 1500);
    QTRY_VERIFY(imageFormat().width() <= page->width());
    auto editor = editorFrame(0, 60, 0, 1);
    editor["markdownSource"] = "# Pending edit";
    fixture.shell.setScene(documentScene(editor));
    QTRY_VERIFY(surface->property("split").toBool());
    QTRY_COMPARE(md->headings().size(), 1);
    QTRY_VERIFY(qAbs(surface->width() - fixture.surface->width()) < 1);
    editor.remove("markdownSource");
    fixture.shell.setScene(documentScene(editor));
    QTRY_VERIFY(!window->findChild<QQuickItem *>("markdownSurface"));
    QTRY_COMPARE(fixture.surface->width(), window->contentItem()->width());
}

void F4DocumentSurfaceTests::markdownSelectionInLongDocument()
{
    auto frame = viewerFrame(0, 0, 0, 1);
    frame["mode"] = "markdown";
    frame["documentKey"] = "selection";
    frame["markdownSource"] = QStringLiteral(
        "Select this **formatted text** and more.\n\n"
        "| Name | Description |\n|---|---|\n| Value | **Bold** |\n\n"
        "Another paragraph with a [link](#end).\n\n").repeated(100)
        + QStringLiteral("## End\n\nThe last line of the long document.");
    DocumentFixture fixture(documentScene(frame), 680);
    auto *w = fixture.window;
    QVERIFY(w);
    auto *page = w->findChild<QQuickItem *>("markdownText");
    auto *scroll = w->findChild<QQuickItem *>("markdownScroll");
    QVERIFY(page && scroll);
    QTRY_VERIFY(page->height() > scroll->height() * 10);
    // Text is inserted through QTextCursor, bypassing TextEdit.setText().
    // Without viewport observation each selection redraw submits the entire page.
    QVERIFY(page->flags().testFlag(QQuickItem::ItemObservesViewport));
    QCOMPARE(page->viewportItem(), scroll);
    const qreal dpr = w->devicePixelRatio();
    const QPoint start = page->mapToScene(QPointF(1, 9)).toPoint();
    const QPoint end = start + QPoint(195, 0);
    const auto capture = [&] {
        const auto top = scroll->mapToScene(QPointF(12, 0)) * dpr;
        const QSize size = (QSizeF(scroll->width() - 36, scroll->height()) * dpr).toSize();
        return w->grabWindow().copy(QRect(top.toPoint(), size));
    };
    QTest::qWait(80);
    const QImage original = capture();
    QVERIFY(!original.isNull());
    QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(w, end);
    QVERIFY(page->property("selectedText").toString().startsWith("Select"));
    QTRY_VERIFY(capture() != original);
    QTest::mouseMove(w, start + QPoint(65, 0));
    QVERIFY(page->property("selectedText").toString().size() < 15);
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, start + QPoint(65, 0));
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, end);
    QVERIFY(page->property("selectedText").toString().isEmpty());
    // Partial redraws used to stack translucent table headers on each drag.
    QTRY_VERIFY_WITH_TIMEOUT(capture() == original, 500);
    QTest::keyClick(w, Qt::Key_End);
    QTRY_VERIFY(scroll->property("contentY").toReal() > page->height() * .8);
    const QImage bottom = capture();
    QVERIFY(bottom != original);
    const auto textColor = page->property("color").value<QColor>();
    bool hasText = false;
    for (int y = qRound(bottom.height() - 65 * dpr); y < bottom.height() && !hasText; ++y)
        for (int x = 0; x < bottom.width() && !hasText; ++x)
            hasText = bottom.pixelColor(x, y).rgb() == textColor.rgb();
    QVERIFY(hasText);
    QTest::keyClick(w, Qt::Key_Home);
    QTRY_VERIFY_WITH_TIMEOUT(capture() == original, 500);
}

void F4DocumentSurfaceTests::markdownScrollBackAcrossTable()
{
    auto frame = viewerFrame(0, 0, 0, 1);
    frame["mode"] = "markdown";
    frame["documentKey"] = "scroll-back";
    QString section = QStringLiteral("## Section\n\n");
    for (int i = 1; i <= 36; ++i)
        section += QStringLiteral("Paragraph **%1** before the table.\n\n").arg(i);
    section += QStringLiteral("| Name | Description |\n|---|---|\n| First | **Bold** |\n| Second | Text |\n\n");
    frame["markdownSource"] = section.repeated(6);
    DocumentFixture fixture(documentScene(frame), 760);
    auto *w = fixture.window;
    QVERIFY(w);
    w->resize(1160, 760);
    auto *page = w->findChild<QQuickItem *>("markdownText");
    auto *scroll = w->findChild<QQuickItem *>("markdownScroll");
    QVERIFY(page && scroll);
    QTRY_VERIFY(page->height() > scroll->height() * 5);
    auto *target = page->property("textDocument").value<QQuickTextDocument *>();
    QVERIFY(target && target->textDocument());
    auto *doc = target->textDocument();
    QVERIFY(!doc->rootFrame()->childFrames().isEmpty());
    QTest::qWait(80);
    const qreal dpr = w->devicePixelRatio();
    // Keep paragraphs and the first table in the same viewport. Returning
    // here used to restore only the table and leave the top of the page blank.
    auto *table = doc->rootFrame()->childFrames().first();
    const auto bounds = doc->documentLayout()->frameBoundingRect(table).translated(0, page->y());
    const qreal start = qRound((bounds.top() - scroll->height() * .65) * dpr) / dpr;
    QVERIFY(start > 0);
    const auto capture = [&] {
        const auto top = scroll->mapToScene(QPointF(12, 0)) * dpr;
        const QSize size = (QSizeF(scroll->width() - 36, scroll->height() - 20) * dpr).toSize();
        return w->grabWindow().copy(QRect(top.toPoint(), size));
    };
    scroll->setProperty("contentY", start);
    QTest::qWait(50);
    const QImage original = capture();
    QVERIFY(!original.isNull());
    const auto origin = page->mapToItem(w->contentItem(), QPointF());
    const auto physical = origin * dpr;
    QVERIFY(qAbs(physical.x() - qRound(physical.x())) < .001);
    QVERIFY(qAbs(physical.y() - qRound(physical.y())) < .001);
    QCOMPARE(page->mapToItem(w->contentItem(), QPointF(1, 0)) - origin, QPointF(1, 0));
    QCOMPARE(page->mapToItem(w->contentItem(), QPointF(0, 1)) - origin, QPointF(0, 1));
    const auto center = scroll->mapToScene(scroll->boundingRect().center()).toPoint();
    const auto wheel = [&](int delta) {
        for (int step = 0; step < 7; ++step) {
            sendPixelWheel(w, center, delta);
            QTest::qWait(20);
        }
    };
    wheel(-120);
    QVERIFY(scroll->property("contentY").toReal() > bounds.bottom());
    QVERIFY(capture() != original);
    wheel(120);
    QCOMPARE(scroll->property("contentY").toReal(), start);
    QTRY_VERIFY_WITH_TIMEOUT(capture() == original, 500);
    QTest::keyClick(w, Qt::Key_End);
    QTRY_VERIFY(scroll->property("contentY").toReal() > page->height() * .8);
    QVERIFY(capture() != original);
    scroll->setProperty("contentY", start);
    QTRY_VERIFY_WITH_TIMEOUT(capture() == original, 500);
}

void F4DocumentSurfaceTests::markdownPanelScrolling()
{
    auto frame = viewerFrame(0, 0, 0, 1);
    frame["mode"] = "markdown";
    frame["documentKey"] = "scroll";
    frame["markdownSource"] = QStringLiteral("Select this text with the mouse.\n\n").repeated(150);
    DocumentFixture fixture(documentScene(frame), 700);
    auto *window = fixture.window;
    QVERIFY(window);
    auto *surface = window->findChild<QQuickItem *>("markdownSurface");
    QVERIFY(surface);
    QTRY_VERIFY(surface->property("ready").toBool());
    auto *page = surface->findChild<QQuickItem *>("markdownText");
    auto *scroll = surface->findChild<QQuickItem *>("markdownScroll");
    auto *input = surface->findChild<QQuickItem *>("markdownScrollInput");
    auto *motion = surface->findChild<QObject *>("markdownWheelMotion");
    QVERIFY(page && scroll && input && motion);
    QTRY_VERIFY(scroll->property("contentHeight").toReal() > 2000);
    QTest::qWait(60);
    const auto y = [&] { return scroll->property("contentY").toReal(); };
    const QPoint center = scroll->mapToScene(scroll->boundingRect().center()).toPoint();
    const QPoint lower = center + QPoint(0, 145);
    const auto wheel = [&](int angle, int pixels = 0, Qt::ScrollPhase phase = Qt::NoScrollPhase,
                           Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QWheelEvent event(center, window->mapToGlobal(center), QPoint(0, pixels),
                          QPoint(0, angle), Qt::NoButton, modifiers, phase, false);
        QCoreApplication::sendEvent(window, &event);
    };

    const QPoint start = page->mapToScene(QPointF(2, 9)).toPoint();
    QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(window, start + QPoint(74, 0));
    QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, start + QPoint(74, 0));
    QTRY_VERIFY(!page->property("selectedText").toString().isEmpty());
    const auto running = motion->metaObject()->property(motion->metaObject()->indexOfProperty("running"));
    QSignalSpy transitions(motion, running.notifySignal());
    // Each detent targets a whole physical pixel, even on a scaled monitor
    // where 120 logical pixels do not span an integer number of pixels.
    const qreal dpr = window->devicePixelRatio();
    const qreal detent = qRound(120 * dpr) / dpr;
    wheel(-120);
    wheel(-120);
    QVERIFY(motion->property("running").toBool());
    QCOMPARE(motion->property("to").toReal(), 2 * detent);
    QCOMPARE(transitions.size(), 1); // One frame clock, even across wheel retargets.
    QTRY_COMPARE(y(), 2 * detent);
#if defined(Q_OS_WIN)
    // A conventional wheel may also supply a smaller pixel estimate.
    // The panel uses the angle packet for a detent on Windows.
    wheel(-120, -5);
    QTRY_COMPARE_WITH_TIMEOUT(y(), 3 * detent, 1000);
#endif
    wheel(-120);
    wheel(0, 0, Qt::ScrollBegin);
    QVERIFY(!motion->property("running").toBool());
    const qreal base = y();
    wheel(-120, -13, Qt::ScrollUpdate);
    QCOMPARE(y(), base + 13);
    wheel(0, -7, Qt::ScrollMomentum);
    QCOMPARE(y(), base + 20);
    wheel(0, 0, Qt::ScrollEnd);
    QVERIFY(qAbs(y() - base - 20) < .5);
    sendPixelWheel(window, center, -12);
    QVERIFY(qAbs(y() - base - 32) < .5);
    fixture.gallery.clearScrollingCursorRequests();
    QTest::mouseClick(window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY(input->property("scrollingMode").toBool());
    QVERIFY(!fixture.gallery.scrollingCursorRequests.isEmpty());
    QVERIFY(fixture.gallery.scrollingCursorRequests.last().value("scrollingMode").toBool());
    QTest::mouseMove(window, center + QPoint(0, 18));
    QVERIFY(!input->property("animationRunning").toBool());
    const qreal initial = y();
    QTest::mouseMove(window, lower);
    QTRY_VERIFY(y() > initial + 2);
    QCOMPARE(fixture.gallery.scrollingCursorRequests.last().value("direction").toInt(), 1);
    QTest::mouseClick(window, Qt::MiddleButton, Qt::NoModifier, lower);
    QTRY_VERIFY(!input->property("scrollingMode").toBool());
    QVERIFY(!fixture.gallery.scrollingCursorRequests.last().value("scrollingMode").toBool());
    QTest::mousePress(window, Qt::MiddleButton, Qt::NoModifier, lower);
    QTest::mouseMove(window, center);
    QTRY_VERIFY(input->property("scrollingStarted").toBool());
    QTest::mouseRelease(window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY(!input->property("scrollingMode").toBool());
    QVERIFY(qAbs(y() * window->devicePixelRatio() - qRound(y() * window->devicePixelRatio())) < .001);
    wheel(120, 0, Qt::NoScrollPhase, Qt::ControlModifier);
    QTRY_COMPARE(surface->property("zoom").toInt(), 110);
}

void F4DocumentSurfaceTests::markdownOutlineScrolling()
{
    auto frame = viewerFrame(0, 0, 0, 1);
    frame["mode"] = "markdown";
    frame["documentKey"] = "outline-scroll";
    frame["markdownSource"] = QStringLiteral("# Title\n\nParagraph\n\n").repeated(80);
    DocumentFixture fixture(documentScene(frame), 700);
    auto *window = fixture.window;
    QVERIFY(window);
    window->resize(1120, 700);
    auto *surface = window->findChild<QQuickItem *>("markdownSurface");
    QVERIFY(surface);
    QTRY_VERIFY(surface->property("ready").toBool());
    auto *body = surface->findChild<QQuickItem *>("markdownScroll");
    auto *outline = surface->findChild<QQuickItem *>("markdownOutline");
    auto *input = surface->findChild<QQuickItem *>("markdownScrollInput");
    QVERIFY(body && outline && input);
    QTRY_VERIFY(outline->isVisible());
    QTest::qWait(80);
    const QPoint start = outline->mapToScene(outline->boundingRect().center()).toPoint();
    // Crossing the divider during a gesture must not change its target.
    const QPoint lower = body->mapToScene(body->boundingRect().center()).toPoint() + QPoint(0, 155);
    QTest::mouseClick(window, Qt::MiddleButton, Qt::NoModifier, start);
    QVERIFY(input->property("scrollingMode").toBool());
    auto *list = outline->findChild<QQuickItem *>("markdownSections");
    QVERIFY(list);
    const auto y = [](QQuickItem *item) { return item->property("contentY").toReal(); };
    const qreal first = y(list);
    QTest::mouseMove(window, lower);
    QTRY_VERIFY_WITH_TIMEOUT(y(list) > first + 2, 1000);
    QCOMPARE(y(body), 0.);
    QTest::mouseClick(window, Qt::MiddleButton, Qt::NoModifier, lower);
    QVERIFY(!input->property("scrollingMode").toBool());
    const qreal before = y(list);
    sendPixelWheel(window, start, -18);
    QVERIFY(qAbs(y(list) - before - 18) < .5);
    QCOMPARE(y(body), 0.);

    // A short outline has no scroll range. Input there belongs to the page.
    frame["markdownSource"] = QStringLiteral("# First\n\n## Second\n\n")
        + QStringLiteral("Paragraph\n\n").repeated(150);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY(list->property("count").toInt() == 2);
    QTest::qWait(80);
    sendPixelWheel(window, start, -32);
    QVERIFY(qAbs(y(body) - 32) < .5);
    QTest::mouseClick(window, Qt::MiddleButton, Qt::NoModifier, start);
    QTest::mouseMove(window, lower);
    QTRY_VERIFY_WITH_TIMEOUT(y(body) > 34, 1000);
    QTest::keyClick(window, Qt::Key_Escape);
    QVERIFY(!input->property("scrollingMode").toBool());
}

void F4DocumentSurfaceTests::documentLeavesStayOnPhysicalPixelGridAt175Percent()
{
    if (qAbs(qGuiApp->devicePixelRatio() - 1.75) > 0.01)
        QSKIP("Run this regression with QT_SCALE_FACTOR=1.75");
    QVariantMap frame = editorFrame(0, 60, 0, 1);
    QVariantList rows = frame.value("windowRows").toList();
    QVariantMap first = rows[0].toMap();
    first.insert("runs", QVariantList{
        QVariantMap{{"text", "abc"}, {"foreground", "#39dc85"}},
        QVariantMap{{"text", " secondary"}, {"foreground", "#ffffff"}},
    });
    first.insert("visualWidth", 13);
    rows[0] = first;
    frame.insert("windowRows", rows);
    frame.insert("selection", true);
    frame.insert("selectionAnchorRow", 0);
    frame.insert("selectionAnchorColumn", 0);
    frame.insert("cursorAbsoluteRow", 0);
    frame.insert("cursorAbsoluteColumn", 3);
    frame.insert("selectionForeground", "#ffffff");
    frame.insert("selectionBackground", "#3b6290");
    frame.insert("selectionBold", false);
    frame.insert("selectionUnderline", false);
    frame.insert("selectionStrikeout", false);
    frame.insert("secondaryCarets", QVariantList{
        QVariantMap{{"cursorAbsoluteRow", 0}, {"cursorAbsoluteColumn", 12},
                    {"selection", true}, {"selectionAnchorRow", 0}, {"selectionAnchorColumn", 5}},
    });
    auto scene = documentScene(frame);
    // Include the production menu lane so the titlebar reserves its height;
    // otherwise its empty mock background covers the document header capture.
    scene.insert("menuBar", QVariantMap{{"items", QVariantList{}}});
    DocumentFixture fixture(scene, 599);
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QTest::qWait(80);
    int textLeaves = 0;
    QList<QQuickItem *> pending{fixture.surface};
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        if (!item->isVisible())
            continue;
        if (item->objectName() == "editorSecondaryCursor-0") {
            const auto origin = item->mapToItem(fixture.window->contentItem(), QPointF()) * fixture.window->devicePixelRatio();
            const qreal physicalWidth = item->width() * fixture.window->devicePixelRatio();
            const qreal physicalHeight = item->height() * fixture.window->devicePixelRatio();
            qInfo() << "secondary caret" << origin << physicalWidth << physicalHeight;
            QVERIFY(qAbs(origin.x() - qRound64(origin.x())) < .001 && qAbs(origin.y() - qRound64(origin.y())) < .001);
            QVERIFY(qAbs(physicalWidth - qRound64(physicalWidth)) < .001 && qAbs(physicalHeight - qRound64(physicalHeight)) < .001);
        }
        const QByteArray type = item->metaObject()->className();
        if (!type.startsWith("QQuickText") && !type.contains("Image")
            && item->objectName() != "documentHeaderLucideIcon")
            continue;
        const QPointF origin = item->mapToItem(fixture.window->contentItem(), QPointF());
        const qreal dpr = fixture.window->devicePixelRatio();
        const QPointF physical = origin * dpr;
        qInfo() << "document leaf" << item->objectName() << type << physical;
        QVERIFY2(!item->objectName().isEmpty(), "Every document text/image leaf needs an objectName");
        QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < 0.001
                     && qAbs(physical.y() - qRound64(physical.y())) < 0.001,
                 qPrintable(QString("%1 physical origin (%2,%3)")
                                .arg(item->objectName()).arg(physical.x()).arg(physical.y())));
        const QPointF unitX = item->mapToItem(fixture.window->contentItem(), QPointF(1, 0)) - origin;
        const QPointF unitY = item->mapToItem(fixture.window->contentItem(), QPointF(0, 1)) - origin;
        QVERIFY(qAbs(unitX.x() - 1) < 0.001 && qAbs(unitX.y()) < 0.001);
        QVERIFY(qAbs(unitY.y() - 1) < 0.001 && qAbs(unitY.x()) < 0.001);
        if (item->objectName() == "documentRunText"
            && !item->property("text").toString().isEmpty()) {
            const qreal advance = item->implicitWidth() / item->property("text").toString().size();
            QVERIFY(qAbs(advance - fixture.surface->property("terminalCellWidth").toReal()) < .05);
        }
        ++textLeaves;
    }
    QVERIFY(textLeaves > 4);
    // A fractional ancestor move must update every actual text/image leaf,
    // not merely the document container's origin.
    auto *pixelAncestor = fixture.surface->parentItem();
    pixelAncestor->setPosition(pixelAncestor->position() + QPointF(.17, .29));
    QTest::qWait(30);
    QList<QQuickItem *> movedItems{fixture.surface};
    while (!movedItems.isEmpty()) {
        auto *item = movedItems.takeLast();
        movedItems.append(item->childItems());
        const QByteArray type = item->metaObject()->className();
        if (!item->isVisible() || (!type.startsWith("QQuickText") && !type.contains("Image")
            && item->objectName() != "documentHeaderLucideIcon"))
            continue;
        const QPointF physical = item->mapToItem(fixture.window->contentItem(), QPointF())
                * fixture.window->devicePixelRatio();
        QVERIFY2(qAbs(physical.x() - qRound64(physical.x())) < .001
                     && qAbs(physical.y() - qRound64(physical.y())) < .001,
                 qPrintable(QString("moved %1 origin (%2,%3)")
                                .arg(item->objectName()).arg(physical.x()).arg(physical.y())));
    }
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    const QString capturePath = qEnvironmentVariable("F4_DOCUMENT_PIXEL_CAPTURE");
    if (!capturePath.isEmpty())
        QVERIFY(capture.save(capturePath));
}

void F4DocumentSurfaceTests::orderedDocumentExtentLookupIsBounded()
{
    DocumentFixture fixture(documentScene(editorFrame(0, 60, 0, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto surface = fixture.engine.newQObject(fixture.surface);
    auto lookup = surface.property("indexForExtent");
    QVERIFY(lookup.isCallable());
    auto rows = fixture.engine.evaluate(R"JS(
        var extentReads = 0;
        Array.from({length:4096}, (_,i) => ({
            get visualRow() { ++extentReads; return i*2; }
        }))
    )JS");
    QVERIFY2(!rows.isError(),qPrintable(rows.toString()));
    for (const auto &pair : {qMakePair(8190.0,4095), qMakePair(8190.5,4095),
                            qMakePair(8191.0,-1), qMakePair(-1.0,-1),
                            qMakePair(101.0,-1), qMakePair(100.25,50)}) {
        fixture.engine.globalObject().setProperty("extentReads",0);
        const auto result = lookup.callWithInstance(surface,{QJSValue(pair.first),rows});
        QVERIFY2(!result.isError(),qPrintable(result.toString()));
        QCOMPARE(result.toInt(),pair.second);
        const int reads = fixture.engine.globalObject().property("extentReads").toInt();
        QVERIFY2(reads < 64,qPrintable(QString("extent lookup read %1 rows").arg(reads)));
    }
}

void F4DocumentSurfaceTests::documentMarkupIsAlwaysLiteral()
{
    QVariantMap frame = viewerFrame(0, 80, 0, 1);
    frame.insert("topBarLeft", "<b>file.txt</b>");
    QVariantList rows = frame.value("windowRows").toList();
    auto plain = rows[0].toMap();
    plain.insert("text", "<b>literal document markup</b>");
    rows[0] = plain;
    auto styled = rows[1].toMap();
    styled.insert("runs", QVariantList{QVariantMap{{"text", "<i>literal styled markup</i>"}}});
    rows[1] = styled;
    frame.insert("windowRows", rows);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    int checked = 0;
    QList<QQuickItem *> items{fixture.surface};
    while (!items.isEmpty()) {
        auto *item = items.takeLast();
        items.append(item->childItems());
        if (item->objectName() == "documentPlainText" && !item->isVisible())
            QVERIFY2(item->property("text").toString().isEmpty(),
                     "Hidden plain fallback must not duplicate styled text layout");
        if (!item->isVisible() || !item->property("text").toString().contains("<"))
            continue;
        QCOMPARE(item->property("textFormat").toInt(), 0); // QQuickText::PlainText
        ++checked;
    }
    QVERIFY(checked >= 3);
}

void F4DocumentSurfaceTests::nativeDocumentModelLifetimeMatchesPhysicalPool()
{
    DocumentFixture fixture(documentScene(viewerFrame(0, 80, 0, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    const auto models = fixture.surface->findChildren<DocumentRowsModel *>();
    QCOMPARE(models.size(), 1);
    for (int repeat = 0; repeat < 3; ++repeat) {
        QVERIFY(fixture.surface->setProperty("embedded", true));
        QCoreApplication::processEvents();
        QVERIFY(fixture.surface->setProperty("embedded", false));
        QCoreApplication::processEvents();
        QCOMPARE(fixture.surface->findChildren<DocumentRowsModel *>(), models);
    }
}

void F4DocumentSurfaceTests::standaloneMetadataDoesNotCarryRowPayload()
{
    auto frame = viewerFrame(0, 80, 0, 1);
    frame.insert("documentKey", "metadata-only-viewer");
    frame.insert("rows", frame.value("windowRows"));
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    const QVariantMap metadata = fixture.surface->property("frame").toMap();
    QVERIFY(!metadata.contains("rows"));
    QVERIFY(!metadata.contains("windowRows"));
    QCOMPARE(fixture.surface->property("displayedRows").toList(),
             frame.value("windowRows").toList());
    // The authoritative native transaction remains complete for reducer
    // validation. Only presentation metadata crosses scalar QML bindings.
    QCOMPARE(fixture.shell.surfaceRegistry()->document().value("windowRows"),
             frame.value("windowRows"));
    auto *registry = fixture.shell.surfaceRegistry();
    const qulonglong publication = metadata.value("nativeWindowRevision").toULongLong();
    QCOMPARE(registry->documentWindowRows("metadata-only-viewer", publication),
             frame.value("windowRows"));
    QVERIFY(!registry->documentWindowRows("other-document", publication).isValid());
    auto next = frame;
    next.insert("viewportStart", 10);
    registry->applyDocument(next, registry->documentRevision() + 1);
    QVERIFY(!registry->documentWindowRows("metadata-only-viewer", publication).isValid());
    const auto nextMetadata = registry->documentMetadata();
    const auto nextPublication = nextMetadata.value("nativeWindowRevision").toULongLong();
    QVERIFY(nextPublication > publication);
    QCOMPARE(registry->documentWindowRows("metadata-only-viewer", nextPublication),
             frame.value("windowRows"));
}

void F4DocumentSurfaceTests::sameDocumentWindowsDoNotResetShellInteraction()
{
    auto frame = editorFrame(0, 80, 0, 1);
    frame.insert("documentKey", "interaction-document");
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto *store = fixture.window->findChild<QObject *>("shellSceneStore");
    QVERIFY(store);
    QSignalSpy reset(store, SIGNAL(sceneReset()));
    QSignalSpy structural(store, SIGNAL(structuralSurfaceUpdated()));
    QVERIFY(reset.isValid());
    QVERIFY(structural.isValid());
    frame.insert("windowGeneration", 2);
    frame.insert("viewportStart", 1);
    fixture.shell.setScene(documentScene(frame));
    QCOMPARE(reset.size(), 0);
    QCOMPARE(structural.size(), 0);
    frame.insert("documentKey", "next-interaction-document");
    fixture.shell.setScene(documentScene(frame));
    QCOMPARE(reset.size(), 0);
    QCOMPARE(structural.size(), 1);
    fixture.shell.setScene(documentScene({}));
    QCOMPARE(reset.size(), 0);
    QCOMPARE(structural.size(), 2);
    // The retained frame deliberately survives close. Reopening that exact
    // document is nevertheless an active-surface transition: focus/gallery
    // coordination must run once without restoring broad sceneReset churn.
    fixture.shell.setScene(documentScene(frame));
    QCOMPARE(reset.size(), 0);
    QCOMPARE(structural.size(), 3);
}

void F4DocumentSurfaceTests::openingDocumentKeepsHiddenPanelPresentationStable()
{
    const auto scene = documentScene(viewerFrame(0, 80, 0, 1));
    const auto shell = scene.value("shell").toMap();
    DocumentFixture fixture(scene);
    QVERIFY(fixture.ready());
    auto *loader = fixture.window->findChild<QQuickItem *>("persistentPanelsLayer");
    QVERIFY(loader);
    auto *panels = qobject_cast<QQuickItem *>(loader->property("item").value<QObject *>());
    QVERIFY(panels);
    QSignalSpy frames(panels, SIGNAL(frameChanged()));
    QVERIFY(frames.isValid());
    auto *registry = fixture.shell.surfaceRegistry();
    registry->applyShell({}, registry->shellRevision() + 1);
    QVERIFY(!registry->hasShell());
    QCOMPARE(panels->property("frame").toMap(), shell);
    // Clearing the active shell changes visibility, not the retained hidden
    // panel presentation. Equal native->retained map rebinding fans out over
    // every panel/control even though no displayed panel data changed.
    QCOMPARE(frames.size(), 0);
    registry->applyShell(shell, registry->shellRevision() + 1);
    QVERIFY(registry->hasShell());
    QCOMPARE(panels->property("frame").toMap(), shell);
    auto changed = shell;
    changed.insert("title", "updated while visible");
    registry->applyShell(changed, registry->shellRevision() + 1);
    QCOMPARE(panels->property("frame").toMap(), changed);
    QVERIFY(frames.size() > 0);
}

void F4DocumentSurfaceTests::sameCountStyledRunsRetainVisualObjects()
{
    auto frame = editorFrame(0, 80, 0, 1);
    frame.insert("documentKey", "stable-run-objects");
    auto rows = frame.value("windowRows").toList();
    auto row = rows.first().toMap();
    row.remove("text");
    QVariantList runs{QVariantMap{{"text", "literal <b>"}, {"foreground", "#15bcad"}},
                      QVariantMap{{"text", " secondary"}, {"foreground", "#eeeeee"}}};
    row.insert("runs", runs);
    rows[0] = row;
    frame.insert("windowRows", rows);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto findRun = [&fixture](const QString &text) -> QQuickItem * {
        QList<QQuickItem *> pending{fixture.surface};
        while (!pending.isEmpty()) {
            auto *item = pending.takeLast();
            pending.append(item->childItems());
            if (item->isVisible() && item->objectName() == "documentRunText"
                && item->property("text").toString() == text)
                return item;
        }
        return nullptr;
    };
    QPointer<QQuickItem> original = findRun("literal <b>");
    QVERIFY(original);
    const auto textProperty = original->metaObject()->property(
        original->metaObject()->indexOfProperty("text"));
    QSignalSpy textChanges(original, textProperty.notifySignal());
    QVERIFY(textChanges.isValid());
    auto firstRun = runs[0].toMap();
    firstRun.insert("foreground", "#fa318a");
    runs[0] = firstRun;
    row.insert("runs", runs);
    row.insert("contentKey", "styled-v2");
    rows[0] = row;
    frame.insert("windowRows", rows);
    fixture.shell.setScene(documentScene(frame));
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow", Qt::DirectConnection));
    QVERIFY2(original, "same-count style update destroyed the existing Text leaf");
    QCOMPARE(findRun("literal <b>"), original.data());
    QCOMPARE(original->property("color").value<QColor>(), QColor("#fa318a"));
    QCOMPARE(textChanges.size(), 0);
    firstRun.insert("text", "changed literal");
    runs[0] = firstRun;
    row.insert("runs", runs);
    row.insert("contentKey", "styled-v3");
    rows[0] = row;
    frame.insert("windowRows", rows);
    fixture.shell.setScene(documentScene(frame));
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow", Qt::DirectConnection));
    QCOMPARE(findRun("changed literal"), original.data());
    QCOMPARE(textChanges.size(), 1);
    runs.append(QVariantMap{{"text", " new third run"}, {"foreground", "#18bade"}});
    row.insert("runs", runs);
    row.insert("contentKey", "styled-v4");
    rows[0] = row;
    frame.insert("windowRows", rows);
    fixture.shell.setScene(documentScene(frame));
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow", Qt::DirectConnection));
    QVERIFY(findRun(" new third run"));
    runs = QVariantList{firstRun};
    row.insert("runs", runs);
    row.insert("contentKey", "styled-v5");
    rows[0] = row;
    frame.insert("windowRows", rows);
    fixture.shell.setScene(documentScene(frame));
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow", Qt::DirectConnection));
    QVERIFY(findRun("changed literal"));
    QVERIFY(!findRun(" secondary"));
    QVERIFY(!findRun(" new third run"));
}

void F4DocumentSurfaceTests::editorSelectionAndOccurrenceStylesCommitTogether()
{
    auto frame = editorFrame(0, 12, 0, 1, 12);
    frame.insert("documentKey", "editor-occurrence-transition");
    frame.insert("viewportColumns", 40);
    frame.insert("defaultBackground", "#202020");
    frame.insert("cursorAbsoluteRow", 0);
    frame.insert("cursorAbsoluteColumn", 0);
    frame.insert("selection", false);
    frame.insert("selectionBackground", "#3050a0");
    auto rows = frame.value("windowRows").toList();
    auto row = rows.first().toMap();
    row.remove("text");
    row.insert("visualWidth", 16);
    const auto run = [](const QString &text, const QString &background) {
        return QVariantMap{{"text", text}, {"foreground", "#ffffff"},
                           {"background", background}};
    };
    const QVariantList plainRuns{run("Host alpha alpha", "#202020")};
    const auto setRuns = [&](const QVariantList &runs, const QString &key) {
        row.insert("runs", runs);
        row.insert("contentKey", key);
        rows[0] = row;
        frame.insert("windowRows", rows);
        frame.insert("windowContentKey", key);
    };
    setRuns(plainRuns, "plain");
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto *registry = fixture.shell.surfaceRegistry();
    auto moved = frame;
    moved.insert("cursorAbsoluteColumn", 5);
    moved.insert("cursorVisualColumn", 5);
    auto state = moved;
    state.remove("windowRows");
    state.remove("rows");
    registry->applyDocumentState(moved, 2);
    emit fixture.shell.compactPresentationChanged({{"surfaceState", state}});
    const auto cursor = [&] { return fixture.surface->property("cursorFrame").toMap(); };
    QCOMPARE(cursor().value("cursorAbsoluteColumn").toInt(), 5);

    const QColor occurrence("#d63391");
    const auto visualRuns = [&] {
        QList<QQuickItem *> matches;
        QList<QQuickItem *> pending{fixture.list};
        while (!pending.isEmpty()) {
            auto *item = pending.takeLast();
            pending.append(item->childItems());
            if (item->isVisible() && item->objectName() == "documentRunBackground"
                    && item->property("color").value<QColor>() == occurrence)
                matches.append(item);
        }
        return matches;
    };
    const qreal dpr = fixture.window->devicePixelRatio();
    const qreal cell = fixture.surface->property("terminalCellWidth").toReal();
    const qreal inset = fixture.surface->property("textHorizontalInset").toReal();
    QList<qreal> firstSelectionFrame;
    bool selectedFrameObserved = false;
    QObject::connect(fixture.window, &QQuickWindow::afterAnimating,
        fixture.surface, [&] {
            if (selectedFrameObserved || !cursor().value("selection").toBool())
                return;
            selectedFrameObserved = true;
            for (auto *item : visualRuns())
                firstSelectionFrame.append((item->x() - inset) * dpr);
            std::sort(firstSelectionFrame.begin(), firstSelectionFrame.end());
        });
    frame.insert("selection", true);
    frame.insert("selectionAnchorRow", 0);
    frame.insert("selectionAnchorColumn", 5);
    frame.insert("cursorAbsoluteColumn", 11);
    frame.insert("cursorVisualColumn", 11);
    setRuns({run("Host ", "#202020"), run("alpha", occurrence.name()),
             run(" ", "#202020"), run("alpha", occurrence.name())}, "selected");
    registry->applyDocument(frame, 3);
    const int columnBeforeRowsCommit = cursor().value("cursorAbsoluteColumn").toInt();
    QTRY_VERIFY(selectedFrameObserved);
    QCOMPARE(firstSelectionFrame.size(), 2);
    QVERIFY2(qAbs(firstSelectionFrame[0] - 5 * cell * dpr) < 1,
        qPrintable(QStringLiteral("First occurrence begins at physical x=%1, expected %2")
                   .arg(firstSelectionFrame[0]).arg(5 * cell * dpr)));
    QVERIFY(qAbs(firstSelectionFrame[1] - 11 * cell * dpr) < 1);
    QCOMPARE(columnBeforeRowsCommit, 5);

    const auto matches = visualRuns();
    QCOMPARE(matches.size(), 2);
    auto *selectedRow = matches.first()->parentItem();
    QVERIFY(selectedRow);
    int visibleLeaves = 0;
    QList<QQuickItem *> pending{selectedRow};
    while (!pending.isEmpty()) {
        auto *leaf = pending.takeLast();
        pending.append(leaf->childItems());
        if (!leaf->isVisible() || (leaf->objectName() != "documentRunText"
                && leaf->objectName() != "documentEditorSelectedText"))
            continue;
        const auto origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
        const QPointF physical = origin * dpr;
        QVERIFY2(QLineF(physical, physical.toPoint()).length() < 0.001,
            qPrintable(QStringLiteral("%1 at physical (%2, %3)")
                       .arg(leaf->objectName()).arg(physical.x()).arg(physical.y())));
        const auto dx = leaf->mapToItem(fixture.window->contentItem(), QPointF(1, 0)) - origin;
        const auto dy = leaf->mapToItem(fixture.window->contentItem(), QPointF(0, 1)) - origin;
        QVERIFY(QLineF(dx, QPointF(1, 0)).length() < 0.001);
        QVERIFY(QLineF(dy, QPointF(0, 1)).length() < 0.001);
        ++visibleLeaves;
    }
    QCOMPARE(visibleLeaves, 5);
    const auto sampleAt = [&](qreal column) {
        return (selectedRow->mapToItem(fixture.window->contentItem(),
            QPointF(inset + column * cell, 2 / dpr)) * dpr).toPoint();
    };
    const QPoint prefixPixel = sampleAt(2);
    const QPoint selectedPixel = sampleAt(7);
    const QPoint matchPixel = sampleAt(13);
    const QImage selectedImage = fixture.window->grabWindow();
    QVERIFY(selectedImage.rect().contains(prefixPixel));
    QVERIFY(selectedImage.rect().contains(selectedPixel));
    QVERIFY(selectedImage.rect().contains(matchPixel));
    QVERIFY(selectedImage.pixelColor(prefixPixel) != occurrence);
    QCOMPARE(selectedImage.pixelColor(selectedPixel), QColor("#3050a0"));
    QCOMPARE(selectedImage.pixelColor(matchPixel), occurrence);

    frame.insert("selection", false);
    frame.insert("cursorAbsoluteColumn", 5);
    frame.insert("cursorVisualColumn", 5);
    setRuns(plainRuns, "cleared");
    registry->applyDocument(frame, 4);
    auto movedAfterClear = frame;
    movedAfterClear.insert("cursorAbsoluteColumn", 6);
    movedAfterClear.insert("cursorVisualColumn", 6);
    state = movedAfterClear;
    state.remove("windowRows");
    state.remove("rows");
    registry->applyDocumentState(movedAfterClear, 5);
    emit fixture.shell.compactPresentationChanged({{"surfaceState", state}});
    QVERIFY(cursor().value("selection").toBool());
    QCOMPARE(cursor().value("cursorAbsoluteColumn").toInt(), 11);
    QTRY_VERIFY(!cursor().value("selection").toBool());
    QCOMPARE(cursor().value("cursorAbsoluteColumn").toInt(), 6);
    QVERIFY(visualRuns().isEmpty());
    const QImage clearedImage = fixture.window->grabWindow();
    QVERIFY(clearedImage.rect().contains(matchPixel));
    QCOMPARE(clearedImage.pixelColor(prefixPixel), selectedImage.pixelColor(prefixPixel));
    QCOMPARE(clearedImage.pixelColor(selectedPixel), clearedImage.pixelColor(prefixPixel));
    QCOMPARE(clearedImage.pixelColor(matchPixel), clearedImage.pixelColor(prefixPixel));
}

void F4DocumentSurfaceTests::streamSelectionStateKeepsBaseRowsAndSuffixPixelsStable()
{
    auto frame = editorFrame(0, 60, 0, 1);
    frame.insert("documentKey", "stream-selection-overlay");
    frame.insert("layoutRevision", 4);
    frame.insert("scrollLeft", 2);
    frame.insert("viewportColumns", 32);
    frame.insert("cursorVisible", false); // Keep intentional caret blink out of captures.
    frame.insert("cursorAbsoluteRow", 0);
    frame.insert("cursorAbsoluteColumn", 5);
    frame.insert("cursorVisualColumn", 3);
    frame.insert("selection", true);
    frame.insert("selectionAnchorRow", 0);
    frame.insert("selectionAnchorColumn", 3);
    frame.insert("selectionForeground", "#f8f8f2");
    frame.insert("selectionBackground", "#3b6290");
    frame.insert("selectionBold", false);
    frame.insert("selectionUnderline", false);
    frame.insert("selectionStrikeout", false);
    auto rows = frame.value("windowRows").toList();
    auto first = rows.first().toMap();
    first.remove("text");
    first.insert("runs", QVariantList{
        QVariantMap{{"text", QString::fromUtf8("界45    ")},
                    {"foreground", "#39dc85"}},
        QVariantMap{{"text", "9 suffix-stable-abcdefgh"},
                    {"foreground", "#eeeeee"}},
    });
    first.insert("visualWidth", 30);
    first.insert("contentKey", "immutable-base-row");
    rows[0] = first;
    auto second = rows[1].toMap();
    second.insert("visualWidth", 12);
    rows[1] = second;
    frame.insert("windowRows", rows);

    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto findText = [&fixture](const QString &objectName,
                               const QString &text) -> QQuickItem * {
        QList<QQuickItem *> pending{fixture.surface};
        while (!pending.isEmpty()) {
            auto *item = pending.takeLast();
            pending.append(item->childItems());
            if (item->objectName() == objectName
                && item->property("text").toString() == text)
                return item;
        }
        return nullptr;
    };
    auto findVisibleClip = [&fixture](const QString &rowText) -> QQuickItem * {
        QList<QQuickItem *> pending{fixture.surface};
        while (!pending.isEmpty()) {
            auto *candidate = pending.takeLast();
            pending.append(candidate->childItems());
            if (candidate->objectName() == "documentEditorSelectedText"
                && candidate->isVisible()
                && candidate->property("text").toString() == rowText) {
                return candidate->parentItem();
            }
        }
        return nullptr;
    };
    const QString firstRun = QString::fromUtf8("界45    ");
    const QString secondRun = QStringLiteral("9 suffix-stable-abcdefgh");
    const QString completeRow = firstRun + secondRun;
    QTRY_VERIFY(findText("documentRunText", firstRun));
    QTRY_VERIFY(findText("documentRunText", secondRun));
    QTRY_VERIFY(findText("documentEditorSelectedText", completeRow));
    QPointer<QQuickItem> baseFirst = findText("documentRunText", firstRun);
    QPointer<QQuickItem> baseSecond = findText("documentRunText", secondRun);
    QPointer<QQuickItem> selectedText = findText(
        "documentEditorSelectedText", completeRow);
    QQuickItem *clip = selectedText->parentItem();
    QVERIFY(clip && clip->objectName() == "documentEditorSelectionClip");
    QCOMPARE(clip->property("color").value<QColor>(), QColor("#3b6290"));
    QCOMPARE(selectedText->property("color").value<QColor>(), QColor("#f8f8f2"));

    const auto textProperty = baseSecond->metaObject()->property(
        baseSecond->metaObject()->indexOfProperty("text"));
    QSignalSpy suffixTextChanges(baseSecond, textProperty.notifySignal());
    QVERIFY(suffixTextChanges.isValid());
    const auto selectedProperty = selectedText->metaObject()->property(
        selectedText->metaObject()->indexOfProperty("text"));
    QSignalSpy selectedTextChanges(selectedText, selectedProperty.notifySignal());
    QVERIFY(selectedTextChanges.isValid());
    auto *rowItem = baseFirst->parentItem();
    while (rowItem && rowItem->objectName() != "documentRowDelegate")
        rowItem = rowItem->parentItem();
    QVERIFY(rowItem);
    auto captureSuffix = [&]() {
        fixture.window->update();
        QTest::qWait(20);
        const QImage image = fixture.window->grabWindow();
        const qreal dpr = fixture.window->devicePixelRatio();
        const qreal cell = fixture.surface->property("terminalCellWidth").toReal();
        const qreal inset = fixture.surface->property("textHorizontalInset").toReal();
        const QPointF start = rowItem->mapToItem(
            fixture.window->contentItem(), QPointF(inset + 14 * cell, 2));
        const QRect area(qRound(start.x() * dpr), qRound(start.y() * dpr),
                         qMax(1, qRound(10 * cell * dpr)),
                         qMax(1, qRound((rowItem->height() - 4) * dpr)));
        return image.copy(area.intersected(image.rect()));
    };
    const QImage stableSuffix = captureSuffix();
    QVERIFY(!stableSuffix.isNull());
    fixture.surface->setProperty("poolSlotWriteCount", 0);
    QSignalSpy documentChanges(fixture.shell.surfaceRegistry(),
                               &SurfaceRegistry::documentChanged);

    int revision = 2;
    for (const int focusColumn : {6, 4, 8, 1, 5}) {
        frame.insert("cursorAbsoluteColumn", focusColumn);
        frame.insert("cursorVisualColumn", focusColumn - 2);
        fixture.shell.surfaceRegistry()->applyDocumentState(frame, revision++);
        QVariantMap state;
        for (const char *name : {
                 "id", "documentKey", "layoutRevision", "windowGeneration",
                 "cursorLine", "cursorPos", "cursorVisualRow",
                 "cursorVisualColumn", "cursorVisible", "cursorShape",
                 "cursorAbsoluteRow", "cursorAbsoluteColumn", "selection",
                 "selectionAnchorRow", "selectionAnchorColumn",
                 "selectionForeground", "selectionBackground", "selectionBold",
                 "selectionUnderline", "selectionStrikeout", "topBarRight"}) {
            const QString key = QString::fromLatin1(name);
            state.insert(key, frame.value(key));
        }
        emit fixture.shell.compactPresentationChanged({{"surfaceState", state}});
        QCoreApplication::processEvents();
        QTRY_VERIFY(findVisibleClip(completeRow));
        QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt(), 0);
        QCOMPARE(documentChanges.size(), 0);
        QCOMPARE(findText("documentRunText", firstRun), baseFirst.data());
        QCOMPARE(findText("documentRunText", secondRun), baseSecond.data());
        QCOMPARE(findText("documentEditorSelectedText", completeRow),
                 selectedText.data());
        QCOMPARE(suffixTextChanges.size(), 0);
        QCOMPARE(selectedTextChanges.size(), 0);
        QCOMPARE(captureSuffix(), stableSuffix);
    }

    // Multiline selection uses each row's shared projected visual width; it
    // still changes only overlay geometry and never the row model.
    frame.insert("cursorAbsoluteRow", 1);
    frame.insert("cursorAbsoluteColumn", 4);
    frame.insert("cursorVisualRow", 1);
    frame.insert("cursorVisualColumn", 2);
    fixture.shell.surfaceRegistry()->applyDocumentState(frame, revision++);
    QVariantMap state;
    for (const char *name : {
             "id", "documentKey", "layoutRevision", "windowGeneration",
             "cursorLine", "cursorPos", "cursorVisualRow", "cursorVisualColumn",
             "cursorVisible", "cursorShape", "cursorAbsoluteRow",
             "cursorAbsoluteColumn", "selection", "selectionAnchorRow",
             "selectionAnchorColumn", "selectionForeground",
             "selectionBackground", "selectionBold", "selectionUnderline",
             "selectionStrikeout", "topBarRight"}) {
        const QString key = QString::fromLatin1(name);
        state.insert(key, frame.value(key));
    }
    emit fixture.shell.compactPresentationChanged({{"surfaceState", state}});
    QCoreApplication::processEvents();
    QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt(), 0);
    QCOMPARE(documentChanges.size(), 0);
    QCOMPARE(findText("documentRunText", firstRun), baseFirst.data());
    QCOMPARE(findText("documentRunText", secondRun), baseSecond.data());
    QCOMPARE(suffixTextChanges.size(), 0);

    // QML keeps the compact overlay fenced even if a legacy embedding emits a
    // stale override directly. Production rejects these before emission too.
    const QList<QPair<QString, QVariant>> staleFences{
        {QStringLiteral("documentKey"), QStringLiteral("other-document")},
        {QStringLiteral("layoutRevision"), 3},
        {QStringLiteral("windowGeneration"), 0},
    };
    for (const auto &[field, value] : staleFences) {
        QVariantMap stale = state;
        stale.insert(field, value);
        stale.insert(QStringLiteral("cursorAbsoluteColumn"), 19);
        emit fixture.shell.compactPresentationChanged({{"surfaceState", stale}});
        QCoreApplication::processEvents();
        QCOMPARE(fixture.surface->property("cursorFrame").toMap()
                     .value(QStringLiteral("cursorAbsoluteColumn")).toInt(), 5);
        emit fixture.shell.compactPresentationChanged({{"surfaceState", state}});
        QCoreApplication::processEvents();
        QCOMPARE(fixture.surface->property("cursorFrame").toMap()
                     .value(QStringLiteral("cursorAbsoluteColumn")).toInt(), 4);
    }

    // An inactive selection is an explicit complete compact state, not an
    // omitted value which could leave the previous overlay alive.
    state.insert(QStringLiteral("selection"), false);
    state.insert(QStringLiteral("selectionAnchorRow"), 0);
    state.insert(QStringLiteral("selectionAnchorColumn"), 0);
    emit fixture.shell.compactPresentationChanged({{"surfaceState", state}});
    QCoreApplication::processEvents();
    QTRY_VERIFY(!clip->isVisible());
    QVERIFY(!fixture.surface->property("cursorFrame").toMap()
                 .value(QStringLiteral("selection")).toBool());
    QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt(), 0);
    QCOMPARE(documentChanges.size(), 0);
    QCOMPARE(findText("documentRunText", firstRun), baseFirst.data());
    QCOMPARE(findText("documentRunText", secondRun), baseSecond.data());
    QCOMPARE(suffixTextChanges.size(), 0);
    QCOMPARE(captureSuffix(), stableSuffix);
}

void F4DocumentSurfaceTests::editorRectangularSelectionCoversEmptyRows()
{
    auto frame = editorFrame(0, 3, 0, 1);
    auto rows = frame.value(QStringLiteral("windowRows")).toList();
    auto emptyRow = rows.at(1).toMap();
    emptyRow.insert(QStringLiteral("text"), QString());
    emptyRow.insert(QStringLiteral("visualWidth"), 0);
    rows[1] = emptyRow;
    frame.insert(QStringLiteral("windowRows"), rows);
    frame.insert(QStringLiteral("viewportColumns"), 10);
    frame.insert(QStringLiteral("scrollLeft"), 0);
    const QVariantMap rectSelection{
        {QStringLiteral("rectSelection"), true},
        {QStringLiteral("rectAnchorRow"), 0},
        {QStringLiteral("rectAnchorColumn"), 1},
        {QStringLiteral("rectFocusRow"), 1},
        {QStringLiteral("rectFocusColumn"), 3},
    };
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());

    QVariant result;
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "editorSelectionRangeForRow", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, QVariant(1)),
        Q_ARG(QVariant, QVariant(0)), Q_ARG(QVariant, QVariant(rectSelection))));
    const QVariantMap range = result.toMap();
    QVERIFY(range.value(QStringLiteral("valid")).toBool());
    QCOMPARE(range.value(QStringLiteral("start")).toInt(), 1);
    QCOMPARE(range.value(QStringLiteral("end")).toInt(), 3);
}

void F4DocumentSurfaceTests::editorBlockDragFeedbackDoesNotWaitForBackend_data()
{
    QTest::addColumn<bool>("releaseAck");
    QTest::addColumn<bool>("styledRows");
    QTest::newRow("legacy coordinates") << false << false;
    QTest::newRow("legacy styled rows") << false << true;
    QTest::newRow("committed styled rows") << true << true;
}

void F4DocumentSurfaceTests::editorBlockDragFeedbackDoesNotWaitForBackend()
{
    QFETCH(bool, releaseAck);
    QFETCH(bool, styledRows);
    auto frame = editorFrame(0, 60, 0, 1);
    if (releaseAck)
        frame.insert("pointerReleaseId", "");
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    const qreal height = fixture.surface->property("rowHeight").toReal();
    const qreal cell = fixture.surface->property("terminalCellWidth").toReal();
    const qreal inset = fixture.surface->property("textHorizontalInset").toReal();
    auto send = [&](int column, const QString &phase) {
        QVariantMap point{{"x", inset + (column + 0.25) * cell}, {"y", height * 1.5},
            {"button", int(Qt::LeftButton)}, {"buttons", phase == "release" ? 0 : int(Qt::LeftButton)},
            {"modifiers", int(Qt::AltModifier)}};
        return QMetaObject::invokeMethod(fixture.surface, "sendEditorMouse", Qt::DirectConnection,
            Q_ARG(QVariant, point), Q_ARG(QVariant, phase),
            Q_ARG(QVariant, phase == "move"), Q_ARG(QVariant, false));
    };
    // An Alt-click toggles a caret in Go. It must not publish a rectangle
    // or start waiting for a drag acknowledgement.
    QVERIFY(send(1, "press"));
    QVERIFY(send(1, "move"));
    QVERIFY(send(1, "release"));
    QVERIFY(!fixture.surface->property("selectionCursorFrame").toMap().value("rectSelection").toBool());
    QVERIFY(!fixture.shell.actions.last().contains("pointerReleaseId"));
    QVERIFY(send(1, "press"));
    QVERIFY(send(5, "move"));
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "releaseEditorMouse", Qt::DirectConnection));
    QCOMPARE(fixture.shell.actions.last().value("phase").toString(), "cancel");
    QVERIFY(!fixture.shell.actions.last().contains("pointerReleaseId"));
    QVERIFY(!fixture.surface->property("selectionCursorFrame").toMap().value("rectSelection").toBool());
    QVERIFY(send(1, "press"));
    QElapsedTimer timer;
    qint64 total = 0, worst = 0;
    for (int i = 0; i < 500; ++i) {
        timer.start();
        const int column = 2 + i % 30;
        QVERIFY(send(column, "move"));
        const auto selection = fixture.surface->property("selectionCursorFrame").toMap();
        QVERIFY(selection.value("rectSelection").toBool());
        QCOMPARE(selection.value("rectFocusColumn").toInt(), column);
        const auto elapsed = timer.nsecsElapsed();
        total += elapsed;
        worst = qMax(worst, elapsed);
    }
    qInfo() << "ALT_EDITOR mouse-to-selection synchronous us average" << total / 500.0 / 1000
            << "max" << worst / 1000.0;
    QVERIFY(send(21, "release"));
    const auto releaseId = fixture.shell.actions.last().value("pointerReleaseId").toString();
    QCOMPARE(!releaseId.isEmpty(), releaseAck);
    // The final preview stays visible while the authoritative echo is pending.
    QVERIFY(fixture.surface->property("selectionCursorFrame").toMap().value("rectSelection").toBool());
    frame.insert("rectSelection", true);
    frame.insert("rectAnchorRow", 1);
    frame.insert("rectAnchorColumn", 1);
    frame.insert("rectFocusRow", 1);
    frame.insert("rectFocusColumn", 3);
    fixture.shell.setScene(documentScene(frame));
    QCoreApplication::processEvents();
    QCOMPARE(fixture.surface->property("selectionCursorFrame").toMap().value("rectFocusColumn").toInt(), 21);
    if (styledRows) {
        // Go paints the committed rectangle in its row runs. The full
        // publication contains no rectangle coordinates to compare.
        for (const auto key : {"rectSelection", "rectAnchorRow", "rectAnchorColumn", "rectFocusRow", "rectFocusColumn"})
            frame.remove(key);
        frame.insert("cursorAbsoluteRow", 1);
        frame.insert("cursorAbsoluteColumn", 21);
        if (releaseAck)
            frame.insert("pointerReleaseId", releaseId);
        auto rows = frame.value("windowRows").toList();
        auto row = rows.at(1).toMap();
        row.insert("runs", QVariantList{QVariantMap{{"text", "selected"}, {"background", "#ee11ee"}}});
        rows[1] = row;
        frame.insert("windowRows", rows);
        fixture.shell.setScene(documentScene(frame));
        QVERIFY(fixture.surface->property("selectionCursorFrame").toMap().value("rectSelection").toBool());
        QTRY_COMPARE(fixture.surface->property("presentationFrame").toMap().value("cursorAbsoluteColumn").toInt(), 21);
        QVERIFY(!fixture.surface->property("selectionCursorFrame").toMap().value("rectSelection").toBool());
        return;
    }
    frame.insert("rectFocusColumn", 21);
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE(fixture.surface->property("cursorFrame").toMap().value("rectFocusColumn").toInt(), 21);
    frame.insert("rectSelection", false);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY(!fixture.surface->property("selectionCursorFrame").toMap().value("rectSelection").toBool());
}

void F4DocumentSurfaceTests::editorStreamDragFeedbackDoesNotWaitForBackend_data()
{
    QTest::addColumn<QString>("acknowledgement");
    QTest::newRow("legacy coalesced windows") << QStringLiteral("legacy");
    QTest::newRow("tagged coalesced windows") << QStringLiteral("full");
    QTest::newRow("tagged compact cursor") << QStringLiteral("compact");
}

void F4DocumentSurfaceTests::editorStreamDragFeedbackDoesNotWaitForBackend()
{
    QFETCH(QString, acknowledgement);
    auto frame = editorFrame(200, 60, 200, 1);
    frame.insert("documentKey", frame.value("id"));
    frame.insert("layoutRevision", 1);
    if (acknowledgement != "legacy")
        frame.insert("pointerReleaseId", "");
    frame.insert("viewportColumns", 80);
    frame.insert("occurrenceBackground", "#d63391");
    auto rows = frame.value("windowRows").toList();
    for (auto &value : rows) {
        auto row = value.toMap();
        row.insert("visualWidth", 40);
        row.insert("logicalLine", row.value("visualRow"));
        row.insert("text", "xxxalpha ale alpha");
        row.insert("occurrenceText", "xxxalpha ale alpha");
        value = row;
    }
    frame.insert("windowRows", rows);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    const qreal height = fixture.surface->property("rowHeight").toReal();
    const qreal cell = fixture.surface->property("terminalCellWidth").toReal();
    const qreal inset = fixture.surface->property("textHorizontalInset").toReal();
    auto send = [&](int row, int column, const QString &phase) {
        QVariantMap point{{"x", inset + (column + 0.25) * cell}, {"y", height * (row + 0.5)},
            {"button", int(Qt::LeftButton)}, {"buttons", phase == "release" ? 0 : int(Qt::LeftButton)},
            {"modifiers", 0}};
        return QMetaObject::invokeMethod(fixture.surface, "sendEditorMouse", Qt::DirectConnection,
            Q_ARG(QVariant, point), Q_ARG(QVariant, phase),
            Q_ARG(QVariant, phase == "move"), Q_ARG(QVariant, false));
    };
    QVERIFY(send(4, 3, "press"));
    auto *caret = findEditorCursor(fixture.surface);
    QVERIFY(caret);
    for (const int column : {5, 8, 4, 8, 5}) {
        QVERIFY(send(4, column, "move"));
        QCOMPARE(caret->property("windowRow").toInt(), 4);
        const qreal ratio = fixture.window->devicePixelRatio();
        QCOMPARE(caret->x(), qRound((inset + column * cell) * ratio) / ratio);
        QCOMPARE(caret->opacity(), 1.0);
        const auto highlights = fixture.surface->property("pointerOccurrences").toMap();
        QCOMPARE(highlights.value("204").toList().size(), column == 4 ? 0 : column == 5 ? 2 : 1);
    }
    QElapsedTimer horizontal;
    horizontal.start();
    for (int step = 0; step < 100; ++step) {
        const int col = step % 2 ? 5 : 8;
        QVERIFY(send(4, col, "move"));
        const auto hits = fixture.surface->property("pointerOccurrences").toMap().value("204").toList();
        QCOMPARE(hits.size(), col == 5 ? 2 : 1);
        for (const auto &hit : hits)
            QVERIFY(hit.toMap().value("start").toInt() >= col);
    }
    qInfo() << "Horizontal drag, synchronous cursor and occurrence update (us/event):"
            << horizontal.nsecsElapsed() / 100000.0;
    const QImage preview = fixture.window->grabWindow();
    QVERIFY(!preview.isNull());
    const qreal dpr = fixture.window->devicePixelRatio();
    const QPointF match = caret->parentItem()->mapToItem(fixture.window->contentItem(),
        QPointF(inset + 9.5 * cell, caret->y() + 1));
    QCOMPARE(preview.pixelColor((match * dpr).toPoint()), QColor("#d63391"));
    QList<QQuickItem *> pending{fixture.list};
    int checked = 0;
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        if (!item->isVisible() || item->objectName() != "documentPointerOccurrence")
            continue;
        const auto pos = item->mapToItem(fixture.window->contentItem(), QPointF()) * dpr;
        QVERIFY(qAbs(pos.x() - qRound(pos.x())) < 0.001);
        QVERIFY(qAbs(pos.y() - qRound(pos.y())) < 0.001);
        ++checked;
    }
    QVERIFY(checked > 0);
    const QPointF origin = caret->mapToItem(fixture.window->contentItem(), QPointF()) * dpr;
    QVERIFY2(qAbs(origin.x() - qRound(origin.x())) < 0.001, qPrintable(QString("caret physical x=%1 y=%2 DPR=%3").arg(origin.x()).arg(origin.y()).arg(dpr)));
    QVERIFY(qAbs(origin.y() - qRound(origin.y())) < 0.001);

    QElapsedTimer timer;
    qint64 total = 0, worst = 0;
    for (int i = 0; i < 500; ++i) {
        const int row = 1 + i % 8;
        timer.start();
        QVERIFY(send(row, 5, "move"));
        const auto selection = fixture.surface->property("selectionCursorFrame").toMap();
        QVERIFY2(selection.value("selection").toBool(), "drag feedback waited for backend echo");
        QCOMPARE(selection.value("selectionAnchorRow").toInt(), 204);
        QCOMPARE(selection.value("selectionAnchorColumn").toInt(), 3);
        QCOMPARE(selection.value("cursorAbsoluteRow").toInt(), 200 + row);
        QCOMPARE(selection.value("cursorAbsoluteColumn").toInt(), 5);
        const auto elapsed = timer.nsecsElapsed();
        total += elapsed;
        worst = qMax(worst, elapsed);
    }
    qInfo() << "STREAM_EDITOR mouse-to-selection synchronous us average" << total / 500.0 / 1000
            << "max" << worst / 1000.0;
    QVERIFY(send(6, 75, "release"));
    const auto release = fixture.shell.actions.last();
    const auto finalMove = fixture.shell.actions.at(fixture.shell.actions.size() - 2);
    QCOMPARE(release.value("phase").toString(), "release");
    QCOMPARE(finalMove.value("phase").toString(), "move");
    QCOMPARE(finalMove.value("rowOffset"), rows.at(6).toMap().value("offset"));
    QCOMPARE(finalMove.value("column").toInt(), 75);
    QCOMPARE(finalMove.value("button").toString(), "left");
    const auto releaseId = release.value("pointerReleaseId").toString();
    QCOMPARE(!releaseId.isEmpty(), acknowledgement != "legacy");
    QCOMPARE(fixture.surface->property("selectionCursorFrame").toMap().value("cursorAbsoluteColumn").toInt(), 40);
    frame.insert("selection", true);
    frame.insert("selectionAnchorRow", 204);
    frame.insert("selectionAnchorColumn", 3);
    frame.insert("cursorAbsoluteRow", acknowledgement == "legacy" ? 205 : 206);
    frame.insert("cursorAbsoluteColumn", 5);
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE(fixture.surface->property("cursorFrame").toMap().value("cursorAbsoluteColumn").toInt(), 5);
    QCOMPARE(fixture.surface->property("selectionCursorFrame").toMap().value("cursorAbsoluteColumn").toInt(), 40);
    frame.insert("cursorAbsoluteRow", 206);
    // The backend can snap a guessed cell column to a character boundary.
    frame.insert("cursorAbsoluteColumn", 39);
    if (acknowledgement != "legacy")
        frame.insert("pointerReleaseId", releaseId);
    if (acknowledgement == "compact") {
        QVariantMap state{{"id", frame.value("id")}, {"documentKey", frame.value("documentKey")},
                          {"layoutRevision", 1}, {"windowGeneration", 1}, {"pointerReleaseId", releaseId},
                          {"selection", true}, {"selectionAnchorRow", 204}, {"selectionAnchorColumn", 3},
                          {"cursorAbsoluteRow", 206}, {"cursorAbsoluteColumn", 39}};
        emit fixture.shell.compactPresentationChanged({{"surfaceState", state}});
        QTRY_COMPARE(fixture.surface->property("selectionCursorFrame").toMap().value("cursorAbsoluteColumn").toInt(), 39);
    } else {
        // The released selection and a subsequent keyboard deselection can
        // arrive before a single render boundary.
        fixture.shell.setScene(documentScene(frame));
    }
    frame.insert("selection", false);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY(!fixture.surface->property("selectionCursorFrame").toMap().value("selection").toBool());
}

void F4DocumentSurfaceTests::nativeStyledRunMutationIgnoresStaleContentKey()
{
    auto frame = editorFrame(0, 80, 0, 1);
    frame.insert("documentKey", "native-styled-row-mutation");
    auto rows = frame.value("windowRows").toList();
    auto row = rows.first().toMap();
    row.remove("text");
    const QString staleContentKey = row.value("contentKey").toString();
    QVariantList runs{QVariantMap{{"text", "selected bytes"},
                                  {"foreground", "#eeeeee"}}};
    row.insert("runs", runs);
    rows[0] = row;
    frame.insert("windowRows", rows);

    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto findRun = [&fixture]() -> QQuickItem * {
        QList<QQuickItem *> items{fixture.surface};
        while (!items.isEmpty()) {
            auto *item = items.takeLast();
            items.append(item->childItems());
            if (item->isVisible() && item->objectName() == "documentRunText"
                && item->property("text").toString() == "selected bytes")
                return item;
        }
        return nullptr;
    };
    QPointer<QQuickItem> runLabel = findRun();
    QVERIFY(runLabel);
    auto *runBackground = runLabel->parentItem();
    QVERIFY(runBackground);
    QCOMPARE(runBackground->property("color").value<QColor>(),
             QColor(Qt::transparent));

    // contentKey is an optimization hint supplied by another process. A
    // stale hint must never suppress authoritative nested run/style data.
    auto selectedRun = runs.first().toMap();
    selectedRun.insert("background", "#3b6290");
    runs[0] = selectedRun;
    row.insert("runs", runs);
    QCOMPARE(row.value("contentKey").toString(), staleContentKey);
    rows[0] = row;
    frame.insert("windowRows", rows);
    fixture.shell.setScene(documentScene(frame));
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow",
                                      Qt::DirectConnection));

    QVERIFY2(runLabel, "style mutation destroyed the stable run Text leaf");
    QCOMPARE(findRun(), runLabel.data());
    QCOMPARE(runBackground->property("color").value<QColor>(),
             QColor("#3b6290"));
}

void F4DocumentSurfaceTests::editorCursorFollowsActiveTheme()
{
    DocumentFixture fixture(documentScene(editorFrame(0, 60, 0, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto *cursor = findEditorCursor(fixture.surface);
    QVERIFY(cursor);
    auto *palette = fixture.window->property("themePaletteObject").value<QObject *>();
    QVERIFY(palette);
    QVERIFY(palette->setProperty("textColor", QColor("#14d5a9")));
    QTRY_COMPARE(cursor->property("color").value<QColor>(), QColor("#14d5a9"));
    QVERIFY(palette->setProperty("textColor", QColor("#f160a8")));
    QTRY_COMPARE(cursor->property("color").value<QColor>(), QColor("#f160a8"));
}

void F4DocumentSurfaceTests::nativeDocumentSlotsKeepNestedValuesAndBatchNotifications()
{
    DocumentRowsModel model;
    QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
    QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
    model.ensureCapacity(120);
    QCOMPARE(model.rowCount(), 120);
    QCOMPARE(inserted.size(), 1);
    model.ensureCapacity(120);
    QCOMPARE(inserted.size(), 1);
    const QVariantMap row{{"offset", 123}, {"runs", QVariantList{
        QVariantMap{{"text", "literal <b> & script"}, {"foreground", "#13579b"}}}}};
    const QVariantMap slot{{"loaded", true}, {"rowData", row}};
    model.set(10, slot);
    model.set(12, slot);
    QCOMPARE(changed.size(), 0);
    QCOMPARE(model.data(model.index(10), DocumentRowsModel::RowDataRole).toMap(), row);
    model.commit();
    QCOMPARE(changed.size(), 2);
    QCOMPARE(changed.first()[0].value<QModelIndex>().row(), 10);
    QCOMPARE(changed.first()[1].value<QModelIndex>().row(), 10);
    QCOMPARE(changed.last()[0].value<QModelIndex>().row(), 12);
    QCOMPARE(changed.last()[1].value<QModelIndex>().row(), 12);
    model.set(10, slot);
    model.commit();
    QCOMPARE(changed.size(), 2);
    QCOMPARE(model.get(10), slot);
}

void F4DocumentSurfaceTests::realDocumentWindowPresentationTiming()
{
    const QString fixturePath = qEnvironmentVariable("F4_DOCUMENT_TIMING_FIXTURE");
    if (fixturePath.isEmpty())
        QSKIP("Set F4_DOCUMENT_TIMING_FIXTURE to an exported semantic document window");
    QFile input(fixturePath);
    QVERIFY(input.open(QIODevice::ReadOnly));
    const QVariantMap source = QJsonDocument::fromJson(input.readAll()).object().toVariantMap();
    QVERIFY(!source.value("windowRows").toList().isEmpty());
    DocumentFixture fixture(documentScene({}), 1186);
    QVERIFY(fixture.window);
    fixture.window->resize(2208, 1186);
    QTRY_VERIFY((fixture.surface = fixture.window->findChild<QQuickItem *>("documentSurface")));
    QTRY_COMPARE(fixture.surface->property("reportedViewportColumns").toInt(),
        int(fixture.surface->property("prospectiveViewportWidth").toDouble()
            / fixture.surface->property("terminalCellWidth").toDouble()));
    for (int cycle = 0; cycle < 6; ++cycle) {
        auto frame = source;
        const QString key = QString("real-document-%1").arg(cycle);
        frame.insert("documentKey", key);
        frame.insert("geometryRevision", fixture.surface->property("geometryRevision"));
        bool swapped = false;
        QElapsedTimer timer;
        std::atomic<qint64> animatedNs{0}, synchronizedNs{0};
        const auto animatedConnection = QObject::connect(fixture.window, &QQuickWindow::afterAnimating,
            fixture.window, [&] {
                if (!animatedNs.load() && fixture.surface->property("appliedDocumentKey").toString() == key)
                    animatedNs.store(timer.nsecsElapsed());
            });
        const auto syncConnection = QObject::connect(fixture.window, &QQuickWindow::beforeSynchronizing,
            fixture.window, [&] {
                if (animatedNs.load() && !synchronizedNs.load())
                    synchronizedNs.store(timer.nsecsElapsed());
            }, Qt::DirectConnection);
        const auto connection = QObject::connect(fixture.window, &QQuickWindow::frameSwapped,
            fixture.window, [&] {
                if (fixture.surface->property("appliedDocumentKey").toString() == key)
                    swapped = true;
            });
        timer.start();
        fixture.shell.setScene(documentScene(frame));
        const qint64 stateNs = timer.nsecsElapsed();
        while (!swapped && timer.elapsed() < 5000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QVERIFY(swapped);
        qInfo() << "real document cycle/state apply/afterAnimating/beforeSync/ready swap ms"
                << cycle << stateNs / 1e6 << animatedNs.load() / 1e6
                << synchronizedNs.load() / 1e6 << timer.nsecsElapsed() / 1e6;
        int activeRows = 0, textLeaves = 0, inViewportLeaves = 0;
        qsizetype shapedCharacters = 0;
        QList<QQuickItem *> demandItems{fixture.surface};
        while (!demandItems.isEmpty()) {
            auto *item = demandItems.takeLast();
            demandItems.append(item->childItems());
            if (item->objectName() == "documentRowDelegate"
                && item->property("contentActive").toBool())
                ++activeRows;
            if ((item->objectName() == "documentRunText"
                 || item->objectName() == "documentPlainText")
                && !item->property("text").toString().isEmpty()) {
                ++textLeaves;
                shapedCharacters += item->property("text").toString().size();
                const qreal top = item->mapToItem(fixture.list, QPointF()).y();
                if (top + item->height() > 0 && top < fixture.list->height())
                    ++inViewportLeaves;
            }
        }
        qInfo() << "real document activeRows/nonemptyText/inViewportText/shapedChars/sourceRows"
                << activeRows << textLeaves << inViewportLeaves << shapedCharacters
                << source.value("windowRows").toList().size();
        QObject::disconnect(connection);
        QObject::disconnect(animatedConnection);
        QObject::disconnect(syncConnection);
        fixture.shell.surfaceRegistry()->applyDocument({}, cycle * 2 + 2);
        QCoreApplication::processEvents();
        // Match the live F3/Esc/F4/Esc workload: the editor occupies the same
        // physical row slots between viewer opens, so rows must really change.
        auto editor = editorFrame(0, source.value("windowRows").toList().size(), 0, 1);
        const QString editorKey = QString("real-intermediate-editor-%1").arg(cycle);
        editor.insert("documentKey", editorKey);
        fixture.shell.setScene(documentScene(editor));
        QTRY_COMPARE(fixture.surface->property("appliedDocumentKey").toString(), editorKey);
        fixture.shell.surfaceRegistry()->applyDocument({}, cycle * 2 + 3);
        QCoreApplication::processEvents();
    }
}

void F4DocumentSurfaceTests::realEditorSelectionKeepsCurrentStyledRowsAfterViewer()
{
    const QString path = qEnvironmentVariable("F4_EDITOR_SELECTION_FIXTURE");
    if (path.isEmpty())
        QSKIP("Set F4_EDITOR_SELECTION_FIXTURE to the real editor style fixture");
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto source = QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
    auto plain = source.value("plain").toMap();
    auto selected = source.value("selected").toMap();
    QVERIFY(!plain.isEmpty() && !selected.isEmpty());
    auto viewer = viewerFrame(15000, 138, 17000, 0);
    QFile viewerFile(qEnvironmentVariable("F4_DOCUMENT_TIMING_FIXTURE"));
    if (viewerFile.open(QIODevice::ReadOnly))
        viewer = QJsonDocument::fromJson(viewerFile.readAll()).object().toVariantMap();
    viewer.insert("documentKey", "preceding-viewer");
    DocumentFixture fixture(documentScene({}), 250);
    QVERIFY(fixture.ready());
    fixture.window->resize(579, 250);
    QVERIFY(fixture.window->setProperty("ch", 23.0));
    QTRY_VERIFY(qAbs(fixture.surface->property("rowHeight").toReal()
                     * fixture.window->devicePixelRatio() - 40.0) < 0.001);
    QTRY_COMPARE(
        fixture.surface->property("reportedViewportColumns").toInt(),
        int(fixture.surface->property("prospectiveViewportWidth").toReal()
            / fixture.surface->property("terminalCellWidth").toReal()));
    QVERIFY(fixture.surface->property("reportedViewportColumns").toInt() > 0);
    viewer.remove("geometryRevision");
    fixture.shell.setScene(documentScene(viewer));
    QTRY_COMPARE(fixture.surface->property("appliedDocumentKey").toString(), QString("preceding-viewer"));
    fixture.shell.setScene(documentScene({}));
    QTRY_VERIFY(!fixture.surface->property("interactionActive").toBool());
    plain.insert("documentKey", "selected-editor");
    selected.insert("documentKey", "selected-editor");
    plain.remove("geometryRevision");
    selected.remove("geometryRevision");
    fixture.shell.setScene(documentScene(plain));
    QTRY_COMPARE(fixture.surface->property("appliedDocumentKey").toString(), QString("selected-editor"));
    const auto firstRow = plain.value("windowRows").toList().first().toMap();
    const QString expected = firstRow.value("runs").toList().first().toMap().value("text").toString();
    QVERIFY(expected.startsWith("MZ"));
    auto verifyFirstRow = [&] {
        QQuickItem *firstText = nullptr;
        qreal firstY = 1e9, firstX = 1e9;
        QList<QQuickItem *> pending{fixture.surface};
        while (!pending.isEmpty()) {
            auto *item = pending.takeLast();
            pending.append(item->childItems());
            if (item->objectName() != "documentRunText" || item->property("text").toString().isEmpty())
                continue;
            const auto at = item->mapToItem(fixture.list, QPointF());
            if (at.y() + item->height() <= 0 || at.y() >= fixture.list->height())
                continue;
            if (at.y() < firstY - 1 || (qAbs(at.y() - firstY) < 1 && at.x() < firstX)) {
                firstText = item;
                firstY = at.y(); firstX = at.x();
            }
        }
        QVERIFY(firstText);
        qInfo() << "editor first presented run" << firstText->property("text").toString().left(32)
                << "contentY" << fixture.list->property("contentY") << "top" << topExtent(fixture.surface, fixture.list);
        QVERIFY(firstText->property("text").toString().startsWith("MZ"));
    };
    verifyFirstRow();
    QCOMPARE(plain.value("windowGeneration"), selected.value("windowGeneration"));
    QCOMPARE(plain.value("windowContentKey"), selected.value("windowContentKey"));
    QCOMPARE(plain.value("windowRows"), selected.value("windowRows"));
    fixture.shell.setScene(documentScene(selected));
    QTRY_COMPARE(fixture.surface->property("displayedRows").toList(), selected.value("windowRows").toList());
    verifyFirstRow();
    QSignalSpy settledFrames(fixture.window, &QQuickWindow::frameSwapped);
    for (int update = 0; update < 40; ++update) {
        const auto &next = update % 2 == 0 ? plain : selected;
        fixture.shell.setScene(documentScene(next));
        QTRY_COMPARE(fixture.surface->property("displayedRows").toList(),
                     next.value("windowRows").toList());
        fixture.window->update();
        QTRY_VERIFY(settledFrames.size() > update);
        QCOMPARE(topExtent(fixture.surface, fixture.list), 0.0);
    }
    verifyFirstRow();
    fixture.window->update();
    QTest::qWait(30);
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    int selectedPixels = 0;
    for (int y = 0; y < capture.height(); ++y)
        for (int x = 0; x < capture.width(); ++x)
            if (capture.pixelColor(x, y).rgb() == QColor("#3b6290").rgb())
                ++selectedPixels;
    const QString capturePath = qEnvironmentVariable("F4_EDITOR_SELECTION_CAPTURE");
    if (!capturePath.isEmpty())
        QVERIFY(capture.save(capturePath));
    qInfo() << "editor selected background pixels" << selectedPixels;
    QVERIFY(selectedPixels > 100);
}

void F4DocumentSurfaceTests::realEditorFirstViewportStartsOnExactRowBoundary()
{
#if defined(Q_OS_WIN)
    QVERIFY(QFontDatabase::addApplicationFont(
                QStringLiteral("C:/Windows/Fonts/consola.ttf")) >= 0);
#endif
    const QString path = qEnvironmentVariable("F4_EDITOR_SELECTION_FIXTURE");
    if (path.isEmpty())
        QSKIP("Set F4_EDITOR_SELECTION_FIXTURE to the real editor style fixture");
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto source = QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
    auto editor = source.value("plain").toMap();
    QVERIFY(!editor.value("windowRows").toList().isEmpty());

    // The clipboard image is 1013x437 physical pixels at 168 DPI: a
    // 579x250 logical window at 175%. GuiFontSize=18 resolves to a 23
    // logical-pixel console cell, while semantic glyphs remain 13 px.
    DocumentFixture fixture(documentScene({}), 250);
    QVERIFY(fixture.ready());
    fixture.window->resize(579, 250);
    QVERIFY(fixture.window->setProperty("ch", 23.0));
    QTRY_VERIFY_WITH_TIMEOUT(qAbs(
        fixture.surface->property("rowHeight").toReal()
            * fixture.window->devicePixelRatio() - 40.0) < 0.001, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("reportedViewportRows").toInt() > 0, 3000);

    auto viewer = viewerFrame(15000, 138, 17000, 1, 125, 100000);
    QFile viewerFile(qEnvironmentVariable("F4_DOCUMENT_TIMING_FIXTURE"));
    if (viewerFile.open(QIODevice::ReadOnly))
        viewer = QJsonDocument::fromJson(viewerFile.readAll()).object().toVariantMap();
    viewer.insert("documentKey", "preceding-production-viewer");
    viewer.remove("geometryRevision");
    fixture.shell.setScene(documentScene(viewer));
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.surface->property("appliedDocumentKey").toString(),
        QString("preceding-production-viewer"), 3000);
    fixture.shell.setScene(documentScene({}));
    QTRY_VERIFY_WITH_TIMEOUT(
        !fixture.surface->property("interactionActive").toBool(), 3000);

    editor.insert("documentKey", "production-pyw-editor-reused-address");
    editor.remove("geometryRevision");
    fixture.shell.setScene(documentScene(editor));
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.surface->property("appliedDocumentKey").toString(),
        QString("production-pyw-editor-reused-address"), 3000);

    // A semantic document key used to be the Go object address. Exercise the
    // real allocator-reuse failure: an old editor can leave an unacknowledged
    // local scroll in the retained ListView, close, and a new editor can then
    // reopen at the same address with the same top-of-file transaction.
    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    const int loadedSlotStart = fixture.surface->property("loadedSlotStart").toInt();
    QVERIFY(fixture.list->setProperty(
        "contentY", (loadedSlotStart + 30) * rowHeight));
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.list->property("contentY").toReal()
            >= (loadedSlotStart + 29.9) * rowHeight, 3000);
    const qulonglong firstPublication =
        fixture.surface->property("frame").toMap()
            .value("nativeWindowRevision").toULongLong();
    fixture.shell.setScene(documentScene({}));
    QTRY_VERIFY_WITH_TIMEOUT(
        !fixture.surface->property("interactionActive").toBool(), 3000);
    QCOMPARE(fixture.surface->property("appliedDocumentKey").toString(),
             QString());
    QVERIFY(!fixture.surface->property("windowInitialized").toBool());
    QVERIFY(!fixture.list->property("visible").toBool());
    fixture.shell.setScene(documentScene(editor));
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("interactionActive").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("frame").toMap()
            .value("nativeWindowRevision").toULongLong() > firstPublication,
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);

    QQuickItem *firstRow = nullptr;
    QQuickItem *firstText = nullptr;
    qreal firstTextY = std::numeric_limits<qreal>::max();
    qreal firstTextX = std::numeric_limits<qreal>::max();
    QList<QQuickItem *> pending{fixture.surface};
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        if (!item->isVisible() || item->objectName() != "documentRunText"
            || item->property("text").toString().isEmpty())
            continue;
        const QPointF at = item->mapToItem(fixture.list, QPointF());
        if (at.y() + item->height() <= 0 || at.y() >= fixture.list->height())
            continue;
        if (at.y() < firstTextY - 1
            || (qAbs(at.y() - firstTextY) < 1 && at.x() < firstTextX)) {
            firstText = item;
            firstTextY = at.y();
            firstTextX = at.x();
        }
    }
    QVERIFY(firstText);
    firstRow = firstText->parentItem();
    while (firstRow && firstRow->objectName() != "documentRowDelegate")
        firstRow = firstRow->parentItem();
    QVERIFY(firstRow);
    QVERIFY2(firstText->property("text").toString().startsWith("MZ"),
             qPrintable(QString("first visible row is '%1'")
                            .arg(firstText->property("text").toString().left(32))));
    auto *cursor = findEditorCursor(fixture.surface);
    QVERIFY(cursor);
    QTRY_VERIFY_WITH_TIMEOUT(cursor->isVisible(), 3000);

    const qreal rowTop = firstRow->mapToItem(fixture.list, QPointF()).y();
    const qreal textTop = firstText->mapToItem(fixture.list, QPointF()).y();
    const qreal cursorTop = cursor->mapToItem(fixture.list, QPointF()).y();
    qInfo() << "real pyw first row/text/cursor/contentY/originY/slot/height/dpr"
            << rowTop << textTop << cursorTop
            << fixture.list->property("contentY")
            << fixture.list->property("originY")
            << fixture.surface->property("loadedSlotStart")
            << fixture.surface->property("rowHeight")
            << fixture.window->devicePixelRatio();
    QVERIFY2(qAbs(rowTop) < 0.001,
             qPrintable(QString("first editor row starts at %1 logical px")
                            .arg(rowTop, 0, 'f', 6)));
    QVERIFY(textTop >= -0.001);
    QVERIFY(textTop + firstText->height() <= firstRow->height() + 0.001);
    QCOMPARE(cursor->property("windowRow").toInt(), 0);
    QVERIFY(qAbs(cursorTop - (rowTop + 2.0))
            <= 0.5 / fixture.window->devicePixelRatio() + 0.001);
    QVERIFY(cursorTop >= 0.0);
    QVERIFY(cursorTop + cursor->height() <= firstRow->height() + 0.001);
}

void F4DocumentSurfaceTests::recenteredWindowReplacesEachSlotOnlyOnce()
{
    auto frame = viewerFrame(0, 80, 0, 1);
    frame.insert("documentKey", "replace-once-old");
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    fixture.surface->setProperty("poolSlotWriteCount", 0);
    frame = viewerFrame(10000, 80, 10000, 1);
    frame.insert("documentKey", "replace-once-new");
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE(fixture.surface->property("appliedDocumentKey").toString(),
                 QString("replace-once-new"));
    QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt(), 80);
    QCOMPARE(fixture.surface->property("displayedRows").toList(), frame.value("windowRows").toList());
}

void F4DocumentSurfaceTests::editorPageDownReusesOverlappingPoolSlots()
{
    DocumentFixture fixture(documentScene(editorFrame(0, 60, 20, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    const int firstSlot = fixture.surface->property("loadedSlotStart").toInt();
    fixture.surface->setProperty("poolSlotWriteCount", 0);
    fixture.shell.setScene(documentScene(editorFrame(20, 60, 40, 2)));
    QTRY_COMPARE(fixture.surface->property("appliedWindowGeneration").toInt(), 2);
    QCOMPARE(fixture.surface->property("loadedSlotStart").toInt(), firstSlot + 20);
    QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt(), 40);
}

void F4DocumentSurfaceTests::styledRunPlacementReadsGrowLinearly()
{
    DocumentFixture fixture(documentScene(editorFrame(0, 60, 0, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QQuickItem *row = nullptr;
    QList<QQuickItem *> pending{fixture.surface};
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        if (item->objectName() == "documentRowDelegate"
                && item->property("loaded").toBool()
                && item->property("index").toInt()
                    == fixture.surface->property("loadedSlotStart").toInt()) {
            row = item;
            break;
        }
    }
    QVERIFY(row);
    const auto data = fixture.engine.evaluate(R"JS(
        var runReads = 0;
        var measuredRuns = Array.from({length:128}, () => ({text:"abc ", foreground:"#eeeeee"}));
        var countedRuns = [];
        for (let i = 0; i < measuredRuns.length; ++i)
            Object.defineProperty(countedRuns, i, {get() { ++runReads; return measuredRuns[i]; }});
        ({visualRow:0, runs:countedRuns})
    )JS");
    QVERIFY2(!data.isError(), qPrintable(data.toString()));
    QVERIFY(row->setProperty("rowData", QVariant::fromValue(data)));
    QCoreApplication::processEvents();
    QVERIFY(!fixture.window->grabWindow().isNull());
    const int reads = fixture.engine.globalObject().property("runReads").toInt();
    qInfo() << "128 syntax runs indexed reads" << reads;
    QVERIFY(reads >= 128);
    QVERIFY2(reads < 128 * 16,
             qPrintable(QString("128 runs required %1 indexed reads").arg(reads)));
}

void F4DocumentSurfaceTests::nativeEditorRowsStayInCpp()
{
    const auto frame = editorFrame(0, 60, 0, 1);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto *registry = fixture.shell.surfaceRegistry();
    const auto publication = registry->documentMetadata().value("nativeWindowRevision").toULongLong();
    const auto key = frame.value("id").toString();
    const auto coordinates = registry->documentWindowCoordinates(key, publication).toList();
    QCOMPARE(coordinates.size(), 60);
    QCOMPARE(coordinates.first().toInt(), 0);
    QCOMPARE(coordinates.last().toInt(), 59);
    DocumentRowsModel model;
    model.ensureCapacity(100);
    QCOMPARE(registry->replaceDocumentWindow(&model, key, publication, 10, 0, 0, false, true), 60);
    QCOMPARE(model.get(10).value("rowData"), frame.value("windowRows").toList().first());
    model.commit();
    QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);
    registry->applyDocument(editorFrame(20, 60, 20, 2), registry->documentRevision() + 1);
    QVERIFY(!registry->documentWindowCoordinates(key, publication).isValid());
    QCOMPARE(registry->replaceDocumentWindow(&model, key, publication, 0, 10, 70, false, true), -1);
    QCOMPARE(model.get(10).value("rowData"), frame.value("windowRows").toList().first());
    const auto nextPublication = registry->documentMetadata().value("nativeWindowRevision").toULongLong();
    QCOMPARE(registry->replaceDocumentWindow(&model, key, nextPublication,
                                              30, 10, 70, false, true), 40);
    model.commit();
    QVERIFY(!model.get(10).value("loaded").toBool());
    QCOMPARE(model.get(10).value("rowData"), frame.value("windowRows").toList().first());
    QCOMPARE(changes.size(), 2);
    QCOMPARE(changes.first().at(2).value<QList<int>>(), QList<int>{DocumentRowsModel::LoadedRole});
}

void F4DocumentSurfaceTests::repeatedEditorPlacementDoesNotMoveViewport()
{
    DocumentFixture fixture(documentScene(editorFrame(0, 60, 20, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto *presenter = fixture.surface->findChild<QObject *>("documentWindowPresenter");
    QVERIFY(presenter);
    auto surface = fixture.engine.newQObject(presenter);
    auto place = surface.property("placeAtExtent");
    QVERIFY(place.isCallable());
    QVERIFY(!place.callWithInstance(surface, {QJSValue(20), QJSValue(.25)}).isError());
    QSignalSpy moved(fixture.list, SIGNAL(contentYChanged()));
    QVERIFY(moved.isValid());
    for (int i = 0; i < 20; ++i)
        QVERIFY(!place.callWithInstance(surface, {QJSValue(20), QJSValue(.25)}).isError());
    QCOMPARE(moved.size(), 0);
}

void F4DocumentSurfaceTests::editorPageNavigationWrapsPoolWithoutRebuildingRows()
{
    DocumentFixture fixture(documentScene(editorFrame(0, 60, 20, 1, 10000)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto *model = fixture.surface->findChild<DocumentRowsModel *>();
    QVERIFY(model);
    const int capacity = model->rowCount();
    QSignalSpy moves(model, &QAbstractItemModel::rowsMoved);
    for (int page = 1; page <= 12; ++page) {
        fixture.surface->setProperty("poolSlotWriteCount", 0);
        fixture.shell.setScene(documentScene(editorFrame(page * 20, 60, page * 20 + 20,
                                                         page + 1, 10000)));
        QTRY_COMPARE(fixture.surface->property("appliedWindowGeneration").toInt(), page + 1);
        QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt(), 40);
        QCOMPARE(model->rowCount(), capacity);
    }
    QVERIFY(moves.size() > 0);
}

void F4DocumentSurfaceTests::nativeRowMovesPreservePersistentIndexes()
{
    DocumentRowsModel model;
    model.ensureCapacity(10);
    model.set(4, {{"loaded", true}, {"rowData", QVariantMap{{"text", "retained"}}}});
    model.commit();
    const QPersistentModelIndex item(model.index(4));
    QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);
    QVERIFY(model.moveWindow(4, 2, 1));
    QCOMPARE(item.row(), 1);
    QCOMPARE(item.data(DocumentRowsModel::RowDataRole).toMap().value("text").toString(), QString("retained"));
    QVERIFY(model.moveWindow(1, 2, 6));
    QCOMPARE(item.row(), 6);
    QCOMPARE(item.data(DocumentRowsModel::RowDataRole).toMap().value("text").toString(), QString("retained"));
    QCOMPARE(changes.size(), 0);
    QCOMPARE(model.rowCount(), 10);
    QVERIFY(!model.moveWindow(8, 3, 0));
}

void F4DocumentSurfaceTests::sparseTerminalRowsUpdateOnlyLoadedRanges()
{
    DocumentRowsModel model;
    const QVariantMap row{{"text", "terminal output"}};
    const int distant = 1000000;
    model.ensureCapacity(10, true);
    model.set(4, {{"loaded", true}, {"rowData", row}});
    model.commit();
    const QPersistentModelIndex first(model.index(4));

    model.ensureCapacity(distant + 1, true);
    QCOMPARE(first.row(), 4);
    QCOMPARE(first.data(DocumentRowsModel::RowDataRole).toMap(), row);
    QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);
    QCOMPARE(model.replaceWindow(distant, {row}, 4, 5, false, true), 2);
    model.commit();
    QCOMPARE(changes.size(), 2);
    QCOMPARE(changes.at(0).at(0).value<QModelIndex>().row(), 4);
    QCOMPARE(changes.at(0).at(1).value<QModelIndex>().row(), 4);
    QCOMPARE(changes.at(1).at(0).value<QModelIndex>().row(), distant);
    QCOMPARE(changes.at(1).at(1).value<QModelIndex>().row(), distant);
    QVERIFY(!first.data(DocumentRowsModel::LoadedRole).toBool());
    QVERIFY(first.data(DocumentRowsModel::RowDataRole).toMap().isEmpty());
    QCOMPARE(model.index(distant).data(DocumentRowsModel::RowDataRole).toMap(), row);
}

void F4DocumentSurfaceTests::unselectedEditorRowsDoNotCreateSelectionSurfaces()
{
    auto frame = editorFrame(0, 60, 0, 1);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto countClips = [&fixture]() {
        int count = 0;
        QList<QQuickItem *> pending{fixture.surface};
        while (!pending.isEmpty()) {
            auto *item = pending.takeLast();
            pending.append(item->childItems());
            if (item->objectName() == "documentEditorSelectionClip") ++count;
        }
        return count;
    };
    QCOMPARE(countClips(), 0);
    frame.insert("selection", true);
    frame.insert("selectionAnchorRow", 0);
    frame.insert("selectionAnchorColumn", 0);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY(countClips() > 0);
    frame.insert("selection", false);
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE(countClips(), 0);
}

void F4DocumentSurfaceTests::inlineEditorTextUsesNaturalPhysicalBounds()
{
    auto frame = editorFrame(0, 60, 0, 1);
    frame.insert("viewportColumns", 80);
    frame.insert("defaultBackground", "#232323");
    auto rows = frame.value("windowRows").toList();
    auto first = rows.first().toMap();
    first.remove("text");
    first.insert("runs", QVariantList{
        QVariantMap{{"text", "  <b>&\""}, {"foreground", "#39dc85"}, {"background", "#232323"}},
        QVariantMap{{"text", " tail "}, {"foreground", "#ffffff"}, {"background", "#232323"}, {"underline", true}, {"bold", true}},
        QVariantMap{{"text", QString(256, ' ')}, {"foreground", "#ffffff"}, {"background", "#232323"}},
    });
    rows[0] = first;
    frame.insert("windowRows", rows);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QTest::qWait(50);
    QQuickItem *text = nullptr;
    QList<QQuickItem *> pending{fixture.surface};
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        if (item->objectName() == "documentPlainText" && item->isVisible()
                && item->property("text").toString().contains("&lt;b&gt;")) {
            text = item;
            break;
        }
    }
    QVERIFY(text);
    const auto markup = text->property("text").toString();
    QVERIFY(markup.contains("&nbsp;&nbsp;&lt;b&gt;&amp;&quot;"));
    QVERIFY(markup.contains("<u><b>tail&nbsp;</b></u>")
            || markup.contains("<u><b>&nbsp;tail&nbsp;</b></u>"));
    QVERIFY(markup.size() < 300);
    QCOMPARE(fixture.shell.surfaceRegistry()->document().value("windowRows").toList().first(), QVariant(first));
    const qreal dpr = fixture.window->devicePixelRatio();
    QVERIFY2(text->width() <= text->implicitWidth() + 1.0 / dpr + .001,
             qPrintable(QString("inline width %1, natural width %2").arg(text->width()).arg(text->implicitWidth())));
    const auto origin = text->mapToItem(fixture.window->contentItem(), QPointF());
    const auto physical = origin * dpr;
    QVERIFY(qAbs(physical.x() - qRound64(physical.x())) < .001);
    QVERIFY(qAbs(physical.y() - qRound64(physical.y())) < .001);
    QVERIFY(qAbs(text->width() * dpr - qRound64(text->width() * dpr)) < .001);
    QCOMPARE(text->mapToItem(fixture.window->contentItem(), QPointF(1, 0)) - origin, QPointF(1, 0));
    QCOMPARE(text->mapToItem(fixture.window->contentItem(), QPointF(0, 1)) - origin, QPointF(0, 1));
    const QString output = qEnvironmentVariable("F4_INLINE_PIXEL_CAPTURE");
    if (!output.isEmpty()) {
        const auto image = fixture.window->grabWindow();
        QVERIFY(image.save(output));
        QVERIFY(image.copy(0, 0, qMin(700, image.width()), qMin(300, image.height())).save(output + ".detail.png"));
    }
}

void F4DocumentSurfaceTests::denseDocumentOpenPresentationTiming()
{
    DocumentFixture fixture(documentScene({}), 1186);
    QVERIFY(fixture.window);
    fixture.window->resize(2208, 1186);
    QTRY_VERIFY((fixture.surface = fixture.window->findChild<QQuickItem *>("documentSurface")));
    QTRY_COMPARE(fixture.surface->property("reportedViewportColumns").toInt(),
        int(fixture.surface->property("prospectiveViewportWidth").toDouble()
            / fixture.surface->property("terminalCellWidth").toDouble()));
    qInfo() << "dense geometry window/document/columns/cell"
            << fixture.window->width() << fixture.surface->width()
            << fixture.surface->property("reportedViewportColumns")
            << fixture.surface->property("terminalCellWidth");
    const int columns = fixture.surface->property("reportedViewportColumns").toInt();
    QVariantList rows;
    for (int row = 0; row < 180; ++row) {
        rows.append(QVariantMap{{"offset", row * columns}, {"endOffset", (row + 1) * columns},
            {"runs", QVariantList{QVariantMap{{"text", QString(columns, u'x')},
                                               {"foreground", "#dddddd"}}}}});
    }
    QList<qint64> times;
    for (int cycle = 0; cycle < 6; ++cycle) {
        QVariantMap frame = viewerFrame(0, 180, 0, 1);
        const QString documentKey = QString("dense-document-%1").arg(cycle);
        frame.insert("documentKey", documentKey);
        frame.insert("windowRows", rows);
        frame.insert("contentExtent", 10000000);
        bool swapped = false;
        const auto connection = QObject::connect(fixture.window, &QQuickWindow::frameSwapped,
            fixture.window, [&] {
                if (fixture.surface->property("appliedDocumentKey").toString() == documentKey)
                    swapped = true;
            });
        QElapsedTimer elapsed;
        elapsed.start();
        fixture.shell.setScene(documentScene(frame));
        while (!swapped && elapsed.elapsed() < 5000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QVERIFY(swapped);
        if (cycle == 0) {
            QList<QQuickItem *> leaves{fixture.surface};
            while (!leaves.isEmpty()) {
                auto *leaf = leaves.takeLast();
                leaves.append(leaf->childItems());
                if (leaf->isVisible() && leaf->objectName() == "documentRunText") {
                    qInfo() << "dense actual leaf font/width/advance" << leaf->property("font")
                        << leaf->implicitWidth() << leaf->implicitWidth() / columns;
                    QCOMPARE(leaf->implicitWidth() / columns,
                             fixture.surface->property("terminalCellWidth").toDouble());
                    break;
                }
            }
        }
        times.append(elapsed.nsecsElapsed());
        QObject::disconnect(connection);
        fixture.shell.surfaceRegistry()->applyDocument({}, cycle * 2 + 2);
        QCoreApplication::processEvents();
    }
    std::sort(times.begin(), times.end());
    qInfo() << "dense ready-window to actual swapped frame ms: min/median/max"
            << times.first() / 1e6 << times[times.size() / 2] / 1e6 << times.last() / 1e6;
}

void F4DocumentSurfaceTests::acknowledgedViewportMayClampToZero()
{
    auto frame = editorFrame(0, 40, 0, 1);
    frame.insert("documentKey", "clamped-viewport");
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "sendWindowRequest",
        Q_ARG(QVariant, 200), Q_ARG(QVariant, 0),
        Q_ARG(QVariant, 0), Q_ARG(QVariant, false)));
    QVERIFY(fixture.surface->property("windowRequestPending").toBool());
    frame.insert("windowGeneration", fixture.surface->property("requestedGeneration"));
    // The backend's acknowledged target is authoritative, including zero.
    // It may clamp a formerly valid destination after the extent changes.
    frame.insert("viewportStart", 0);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY(!fixture.surface->property("windowRequestPending").toBool());
    QCOMPARE(fixture.surface->property("stableTopExtent").toDouble(), 0.0);
    QCOMPARE(topExtent(fixture.surface, fixture.list), 0.0);
}

void F4DocumentSurfaceTests::scrollbarLatestIntentAndLayoutEpochCommitAtomically()
{
    QVariantMap frame = viewerFrame(0, 80, 200, 1);
    frame.insert("documentKey", "document-latest");
    frame.insert("layoutRevision", 4);
    frame.insert("geometryRevision", 1);
    frame.insert("defaultBackground", "#102030");
    frame.insert("cursorVisualColumn", 3);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    fixture.shell.clearActions();
    const auto request = [&](int offset) {
        return QMetaObject::invokeMethod(fixture.surface, "sendWindowRequest",
            Q_ARG(QVariant, offset), Q_ARG(QVariant, 0),
            Q_ARG(QVariant, 0), Q_ARG(QVariant, false));
    };
    QVERIFY(request(800));
    QVERIFY(request(200)); // Returning to the current page must cancel 800.
    QVERIFY(request(1200));
    QCOMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.last().value("layoutRevision").toInt(), 4);
    const int activeGeneration = fixture.shell.actions.first().value("generation").toInt();
    const QVariantList before = fixture.surface->property("displayedRows").toList();
    QVariantMap stale = viewerFrame(600, 80, 800, activeGeneration);
    stale.insert("documentKey", "document-latest");
    stale.insert("layoutRevision", 4);
    stale.insert("defaultBackground", frame.value("defaultBackground"));
    stale.insert("cursorVisualColumn", frame.value("cursorVisualColumn"));
    fixture.shell.setScene(documentScene(stale));
    QTest::qWait(50);
    QCOMPARE(fixture.surface->property("displayedRows").toList(), stale.value("windowRows").toList());
    QCOMPARE(fixture.shell.actions.size(), 2);
    QCOMPARE(fixture.shell.actions.last().value("offset").toInt(), 1200);
    const int latestGeneration = fixture.shell.actions.last().value("generation").toInt();
    QVERIFY(latestGeneration > activeGeneration);
    QVariantMap ready = viewerFrame(1000, 80, 1200, latestGeneration);
    ready.insert("documentKey", "document-latest");
    ready.insert("layoutRevision", 5);
    ready.insert("geometryRevision", 1);
    ready.insert("layoutPending", true);
    ready.insert("contentExtent", 50000);
    ready.insert("defaultBackground", "#304050");
    ready.insert("cursorVisualColumn", 19);
    fixture.shell.setScene(documentScene(ready));
    QTest::qWait(50);
    QCOMPARE(fixture.surface->property("displayedRows").toList(), stale.value("windowRows").toList());
    QCOMPARE(fixture.surface->property("contentExtent"), frame.value("contentExtent"));
    QCOMPARE(fixture.surface->property("presentationFrame").toMap().value("defaultBackground"),
             frame.value("defaultBackground"));
    QCOMPARE(fixture.surface->property("cursorFrame").toMap().value("cursorVisualColumn").toInt(), 3);
    ready.insert("layoutPending", false);
    fixture.shell.setScene(documentScene(ready));
    QTRY_COMPARE(fixture.surface->property("appliedLayoutRevision").toInt(), 5);
    QTRY_VERIFY(!fixture.surface->property("windowRequestPending").toBool());
    QCOMPARE(fixture.surface->property("displayedRows").toList(), ready.value("windowRows").toList());
    QCOMPARE(fixture.surface->property("appliedLayoutRevision").toInt(), 5);
    QCOMPARE(fixture.surface->property("contentExtent").toInt(), 50000);
    QCOMPARE(fixture.surface->property("presentationFrame").toMap().value("defaultBackground"),
             ready.value("defaultBackground"));
    QCOMPARE(fixture.surface->property("cursorFrame").toMap().value("cursorVisualColumn").toInt(), 19);
    QVERIFY(request(1500));
    const int failedGeneration = fixture.surface->property("requestedGeneration").toInt();
    QVERIFY(request(1600));
    QVariantMap failed = ready;
    failed.insert("layoutPending", true);
    failed.insert("windowRequestGeneration", failedGeneration);
    failed.insert("loadError", "range read failed");
    fixture.shell.setScene(documentScene(failed));
    QTest::qWait(50);
    QVERIFY(fixture.surface->property("windowRequestPending").toBool());
    QVERIFY(!fixture.surface->property("topBarRightText").toString().contains("range read failed"));
    failed.insert("windowRequestGeneration", fixture.surface->property("requestedGeneration"));
    fixture.shell.setScene(documentScene(failed));
    QTRY_VERIFY(!fixture.surface->property("windowRequestPending").toBool());
    QCOMPARE(fixture.surface->property("displayedRows").toList(), ready.value("windowRows").toList());
    QVERIFY(fixture.surface->property("topBarRightText").toString().contains("range read failed"));
    QVariantMap opening = ready;
    opening.insert("documentKey", "different-document");
    opening.insert("layoutPending", true);
    fixture.shell.setScene(documentScene(opening));
    QTRY_VERIFY(!fixture.list->isVisible());
    QCOMPARE(fixture.surface->property("displayedRows").toList(), ready.value("windowRows").toList());
}

void F4DocumentSurfaceTests::homeEndRetiresQueuedScrollIntentBeforeForwarding()
{
    auto frame = viewerFrame(0, 80, 200, 10, 10, 5000);
    frame.insert("documentKey", "home-cancels-qml-destination");
    frame.insert("layoutRevision", 4);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    fixture.shell.clearActions();
    const auto request = [&](int offset) {
        return QMetaObject::invokeMethod(fixture.surface, "sendWindowRequest",
            Q_ARG(QVariant, offset), Q_ARG(QVariant, 0),
            Q_ARG(QVariant, 0), Q_ARG(QVariant, false));
    };

    QVERIFY(request(800)); // Active generation 11.
    QVERIFY(request(1200)); // Replaceable destination, not yet sent.
    QCOMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.first().value("documentKey").toString(),
             QString("home-cancels-qml-destination"));
    QCOMPARE(fixture.shell.actions.first().value("contentKey").toString(),
             QString("home-cancels-qml-destination"));
    QCOMPARE(fixture.surface->property("requestedGeneration").toInt(), 11);
    QVERIFY(fixture.surface->property("windowRequestPending").toBool());
    QVERIFY(!fixture.surface->property("pendingWindowIntent").isNull());

    auto *grid = fixture.window->findChild<TestGrid *>();
    QVERIFY(grid);
    // Production VtuiGridItem emits this synchronously before forwarding the
    // single Home press to Go.
    emit grid->edgeNavigationAboutToForward(Qt::Key_Home);
    QCOMPARE(fixture.surface->property("canceledWindowGeneration").toInt(), 11);
    QVERIFY(!fixture.surface->property("windowRequestPending").toBool());
    QVERIFY(fixture.surface->property("pendingWindowIntent").isNull());

    auto home = viewerFrame(0, 80, 0, 12, 10, 5000);
    home.insert("documentKey", "home-cancels-qml-destination");
    home.insert("layoutRevision", 4);
    fixture.shell.setScene(documentScene(home));
    QTRY_COMPARE(fixture.surface->property("appliedWindowGeneration").toInt(),
                 12);
    QCOMPARE(topExtent(fixture.surface, fixture.list), 0.0);
    // The retired 1200 destination must not be resurrected as generation 13
    // after the Home frame commits.
    QCOMPARE(fixture.shell.actions.size(), 1);

    // Editor Home/End, including selection-bearing Shift variants, uses the
    // same fresh-generation fence as the viewer. Retire both the active row
    // request and its replaceable destination before Go handles the key.
    auto editor = editorFrame(0, 80, 0, 10, 5000);
    editor.insert("documentKey", "editor-edge-selection-generation");
    editor.insert("layoutRevision", 4);
    DocumentFixture editorFixture(documentScene(editor));
    QVERIFY(editorFixture.ready());
    QTRY_VERIFY(editorFixture.surface->property("windowInitialized").toBool());
    editorFixture.shell.clearActions();
    const auto editorRequest = [&](int row) {
        return QMetaObject::invokeMethod(
            editorFixture.surface, "sendWindowRequest",
            Q_ARG(QVariant, row), Q_ARG(QVariant, 0),
            Q_ARG(QVariant, 0), Q_ARG(QVariant, false));
    };
    QVERIFY(editorRequest(200));
    QVERIFY(editorRequest(400));
    auto *editorGrid = editorFixture.window->findChild<TestGrid *>();
    QVERIFY(editorGrid);
    emit editorGrid->edgeNavigationAboutToForward(Qt::Key_End);
    QVERIFY(!editorFixture.surface->property("windowRequestPending").toBool());
    QVERIFY(editorFixture.surface->property("pendingWindowIntent").isNull());
    QCOMPARE(editorFixture.surface->property("canceledWindowGeneration").toInt(),
             11);

    // A scroll reply already in flight must not move the viewport after the
    // caret/selection command has fenced that generation.
    auto lateScroll = editorFrame(200, 80, 200, 11, 5000);
    lateScroll.insert("documentKey", "editor-edge-selection-generation");
    lateScroll.insert("layoutRevision", 4);
    editorFixture.shell.setScene(documentScene(lateScroll));
    QCoreApplication::processEvents();
    QCOMPARE(editorFixture.surface->property("appliedWindowGeneration").toInt(),
             10);
    QCOMPARE(topExtent(editorFixture.surface, editorFixture.list), 0.0);

    // Go allocates fence+1 for the Home/End result. That authoritative frame
    // is accepted, and the discarded queued row 400 is never resurrected.
    auto end = editorFrame(4920, 80, 4920, 12, 5000);
    end.insert("documentKey", "editor-edge-selection-generation");
    end.insert("layoutRevision", 4);
    editorFixture.shell.setScene(documentScene(end));
    QTRY_COMPARE(
        editorFixture.surface->property("appliedWindowGeneration").toInt(), 12);
    QCOMPARE(topExtent(editorFixture.surface, editorFixture.list), 4920.0);
    QCOMPARE(editorFixture.shell.actions.size(), 1);
}

void F4DocumentSurfaceTests::homeEndKeepsPendingScrollWhenOverlayOwnsInput()
{
    const auto verify = [](bool editor, bool operationsOverlay) {
        const QString key = editor ? QStringLiteral("overlay-editor")
                                   : QStringLiteral("overlay-viewer");
        auto frame = editor ? editorFrame(0, 80, 0, 10, 5000)
                            : viewerFrame(0, 80, 0, 10, 10, 5000);
        frame.insert(QStringLiteral("documentKey"), key);
        frame.insert(QStringLiteral("layoutRevision"), 4);
        DocumentFixture fixture(documentScene(frame));
        QVERIFY(fixture.ready());
        QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
        fixture.shell.clearActions();

        const int firstDestination = editor ? 200 : 800;
        QVERIFY(QMetaObject::invokeMethod(
            fixture.surface, "sendWindowRequest", Qt::DirectConnection,
            Q_ARG(QVariant, firstDestination), Q_ARG(QVariant, 0),
            Q_ARG(QVariant, 0), Q_ARG(QVariant, false)));
        QCOMPARE(fixture.surface->property("requestedGeneration").toInt(), 11);
        QVERIFY(fixture.surface->property("windowRequestPending").toBool());

        if (operationsOverlay) {
            fixture.shell.surfaceRegistry()->applyOperationsQueue({
                {QStringLiteral("id"), QStringLiteral("edge-queue")},
                {QStringLiteral("kind"), QStringLiteral("operationsQueue")},
                {QStringLiteral("title"), QStringLiteral("Operations")},
                {QStringLiteral("items"), QVariantList{}},
            }, 100);
            fixture.window->setProperty("queueDropdownOpen", true);
        } else {
            fixture.shell.overlayState()->applyDialogsState({
                {QStringLiteral("dialogs"), QVariantList{QVariantMap{
                    {QStringLiteral("id"), QStringLiteral("edge-dialog")},
                    {QStringLiteral("kind"), QStringLiteral("dialog")},
                    {QStringLiteral("title"), QStringLiteral("Blocking")},
                    {QStringLiteral("x"), 4},
                    {QStringLiteral("y"), 2},
                    {QStringLiteral("w"), 30},
                    {QStringLiteral("h"), 10},
                    {QStringLiteral("controls"), QVariantList{}},
                    {QStringLiteral("buttons"), QVariantList{}},
                }}},
            }, 100);
        }
        QCoreApplication::processEvents();

        auto *grid = fixture.window->findChild<TestGrid *>();
        QVERIFY(grid);
        emit grid->edgeNavigationAboutToForward(
            editor ? Qt::Key_End : Qt::Key_Home);
        QCOMPARE(fixture.surface->property("canceledWindowGeneration").toInt(),
                 0);
        QVERIFY(fixture.surface->property("windowRequestPending").toBool());
        QCOMPARE(fixture.surface->property("requestedGeneration").toInt(), 11);

        // The overlay consumes Home/End, so the in-flight document result is
        // still authoritative and must be allowed to acknowledge generation 11.
        auto acknowledged = editor
            ? editorFrame(firstDestination, 80, firstDestination, 11, 5000)
            : viewerFrame(firstDestination, 80, firstDestination, 11, 10, 5000);
        acknowledged.insert(QStringLiteral("documentKey"), key);
        acknowledged.insert(QStringLiteral("layoutRevision"), 4);
        fixture.shell.surfaceRegistry()->applyDocument(acknowledged, 101);
        QTRY_COMPARE(fixture.surface->property("appliedWindowGeneration").toInt(),
                     11);
        QCOMPARE(topExtent(fixture.surface, fixture.list),
                 qreal(firstDestination));
        QVERIFY(!fixture.surface->property("windowRequestPending").toBool());

        if (operationsOverlay) {
            fixture.shell.surfaceRegistry()->applyOperationsQueue({}, 102);
            fixture.window->setProperty("queueDropdownOpen", false);
        } else {
            fixture.shell.overlayState()->applyDialogsState({
                {QStringLiteral("dialogs"), QVariantList{}},
            }, 102);
        }
        QCoreApplication::processEvents();

        const int secondDestination = firstDestination + (editor ? 200 : 400);
        QVERIFY(QMetaObject::invokeMethod(
            fixture.surface, "sendWindowRequest", Qt::DirectConnection,
            Q_ARG(QVariant, secondDestination), Q_ARG(QVariant, 0),
            Q_ARG(QVariant, 0), Q_ARG(QVariant, false)));
        QCOMPARE(fixture.surface->property("requestedGeneration").toInt(), 12);
        emit grid->edgeNavigationAboutToForward(
            editor ? Qt::Key_End : Qt::Key_Home);
        QCOMPARE(fixture.surface->property("canceledWindowGeneration").toInt(),
                 12);
        QVERIFY(!fixture.surface->property("windowRequestPending").toBool());
    };

    // Both kinds of surface and both input-owning layers exercise the same
    // pre-forward fence: dialogs cover the viewer, Operations covers the editor.
    verify(false, false);
    verify(true, true);
}

void F4DocumentSurfaceTests::standaloneViewportIsNegotiatedBeforeOpening()
{
    DocumentFixture fixture(documentScene({}));
    QVERIFY(fixture.window);
    QTRY_VERIFY((fixture.surface = fixture.window->findChild<QQuickItem *>("documentSurface")));
    QVariantMap geometry;
    QTRY_VERIFY([&] {
        for (const auto &action : std::as_const(fixture.shell.actions)) {
            if (action.value("action") == "document.viewport"
                && action.value("scope") == "standalone")
                geometry = action;
        }
        return geometry.value("columns").toInt() > 0
            && geometry.value("rows").toInt() > 0;
    }());
    const int revision = geometry.value("geometryRevision").toInt();
    QVERIFY(revision > 0);
    fixture.shell.clearActions();
    fixture.shell.setScene(documentScene(viewerFrame(0, 80, 0, 1)));
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    fixture.shell.surfaceRegistry()->applyDocument({}, 2);
    QTest::qWait(30);
    for (const auto &action : std::as_const(fixture.shell.actions)) {
        if (action.value("action") == "document.viewport") {
            QVERIFY(action.value("rows").toInt() > 0);
            QCOMPARE(action.value("geometryRevision").toInt(), revision);
        }
    }
    fixture.shell.clearActions();
    fixture.window->resize(800, fixture.window->height());
    QTRY_VERIFY([&] {
        for (const auto &action : std::as_const(fixture.shell.actions)) {
            if (action.value("action") == "document.viewport"
                && action.value("columns").toInt() > geometry.value("columns").toInt()
                && action.value("geometryRevision").toInt() > revision)
                return true;
        }
        return false;
    }());
}

void F4DocumentSurfaceTests::styledDocumentRunsAreVisible_data()
{
    QTest::addColumn<QString>("kind");
    QTest::newRow("viewer") << QString("viewer");
    QTest::newRow("editor") << QString("editor");
    QTest::newRow("terminal") << QString("terminal");
}

void F4DocumentSurfaceTests::styledDocumentRunsAreVisible()
{
    QFETCH(QString, kind);
    QVariantMap frame = kind == "terminal" ? terminalFrame(0, 30, 0, 1)
                       : kind == "editor" ? editorFrame(0, 30, 0, 1)
                                           : viewerFrame(0, 30, 0, 1);
    QVariantList rows = frame.value(QStringLiteral("windowRows")).toList();
    QVariantMap first = rows.first().toMap();
    first.insert(QStringLiteral("runs"), QVariantList{
        QVariantMap{{QStringLiteral("text"), QStringLiteral("styled content")},
                    {QStringLiteral("foreground"), QStringLiteral("#39dc85")},
                    {QStringLiteral("bold"), true}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral(" theme content")}},
    });
    rows[0] = first;
    frame.insert(QStringLiteral("windowRows"), rows);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    const auto findRun = [&](const QString &text) -> QQuickItem * {
        QList<QQuickItem *> pending{fixture.list};
        while (!pending.isEmpty()) {
            auto *item = pending.takeLast();
            if (item->objectName() == QStringLiteral("documentRunText")
                && item->isVisible() && item->property("text").toString() == text)
                return item;
            pending.append(item->childItems());
        }
        return nullptr;
    };
    QTRY_VERIFY_WITH_TIMEOUT(findRun(QStringLiteral("styled content")), 1000);
    auto *styled = findRun(QStringLiteral("styled content"));
    QCOMPARE(styled->property("color").value<QColor>(), QColor("#39dc85"));
    QVERIFY(styled->property("font").value<QFont>().bold());
    QVERIFY(styled->width() > 0);
    QVERIFY(styled->mapToItem(fixture.list, QPointF()).y() >= 0);
    QVERIFY(styled->mapToItem(fixture.list, QPointF()).y() < fixture.list->height());
    auto *themed = findRun(QStringLiteral(" theme content"));
    QVERIFY(themed);
    const qreal styledX = styled->mapToItem(fixture.list, QPointF()).x();
    const qreal themedX = themed->mapToItem(fixture.list, QPointF()).x();
    QVERIFY(themedX > styledX);
    QVERIFY(themedX >= styledX + styled->width() - 1.0);
    QVERIFY(fixture.window->setProperty("textColor", QColor("#e39142")));
    QTRY_COMPARE(themed->property("color").value<QColor>(), QColor("#e39142"));

    // Updating row runs dynamically (as during fast scrolling) must place
    // run segments synchronously without overlap or reset to x=0.
    first.insert(QStringLiteral("runs"), QVariantList{
        QVariantMap{{QStringLiteral("text"), QStringLiteral("000001EE90: ")}},
        QVariantMap{{QStringLiteral("text"), QStringLiteral("00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00 |................|")}},
    });
    first.insert(QStringLiteral("contentKey"), QStringLiteral("styled-row-v2"));
    rows[0] = first;
    frame.insert(QStringLiteral("windowRows"), rows);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(findRun(QStringLiteral("000001EE90: ")), 1000);
    auto *addrRun = findRun(QStringLiteral("000001EE90: "));
    auto *bytesRun = findRun(QStringLiteral("00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00 |................|"));
    QVERIFY(addrRun);
    QVERIFY(bytesRun);
    const qreal addrX = addrRun->mapToItem(fixture.list, QPointF()).x();
    const qreal bytesX = bytesRun->mapToItem(fixture.list, QPointF()).x();
    QVERIFY(bytesX > addrX);
    QVERIFY(bytesX >= addrX + addrRun->width() - 1.0);
    QVERIFY(!fixture.window->grabWindow().isNull());
}

void F4DocumentSurfaceTests::compactDocumentUpdatesKeepViewportActive()
{
    QVariantMap frame = editorFrame(0, 60, 0, 1);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QTRY_VERIFY(fixture.surface->property("reportedViewportRows").toInt() > 0);
    fixture.shell.clearActions();
    QSignalSpy activeChanges(fixture.surface, SIGNAL(interactionActiveChanged()));
    // Production commits the typed store, then publishes the compact surface
    // projection in the same event. No intermediate "closed" document exists.
    for (int revision = 2; revision <= 4; ++revision) {
        frame.insert(QStringLiteral("windowGeneration"), revision);
        fixture.shell.surfaceRegistry()->applyDocument(frame, revision);
        emit fixture.shell.compactPresentationChanged({
            {QStringLiteral("surfacePresent"), true},
            {QStringLiteral("surface"), frame},
        });
        QCoreApplication::processEvents();
    }
    QCOMPARE(activeChanges.size(), 0);
    for (const auto &action : fixture.shell.actions) {
        QVERIFY2(action.value(QStringLiteral("action")) != "document.viewport",
                 "A document update must not reset or re-register its viewport");
    }
}

void F4DocumentSurfaceTests::closingDocumentDoesNotReprojectItsRows()
{
    DocumentFixture fixture(documentScene(editorFrame(0, 120, 0, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QSignalSpy frames(fixture.surface, SIGNAL(frameChanged()));
    const int writes = fixture.surface->property("poolSlotWriteCount").toInt();
    fixture.shell.surfaceRegistry()->applyDocument({}, 2);
    QCoreApplication::processEvents();
    QVERIFY(!fixture.surface->isVisible());
    QCOMPARE(frames.size(), 0);
    QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt(), writes);
}

void F4DocumentSurfaceTests::editorSelectionSurvivesDelegateDetachment()
{
    QStringList warnings;
    QVariantMap frame = editorFrame(0, 120, 0, 1);
    frame.insert("selection", true);
    frame.insert("selectionAnchorRow", 0);
    frame.insert("selectionAnchorColumn", 0);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QTest::qWait(80);
    QQuickItem *selection = nullptr;
    QList<QQuickItem *> pending{fixture.surface};
    while (!pending.isEmpty() && !selection) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        if (item->objectName() == "documentEditorSelectionClip")
            selection = item;
    }
    QVERIFY(selection);
    auto *row = selection->parentItem();
    QVERIFY(row);
    QVERIFY(row->height() > 0);
    QCOMPARE(selection->height(), row->height());

    connect(&fixture.engine, &QQmlEngine::warnings, this,
            [&warnings](const QList<QQmlError> &errors) {
        for (const auto &error : errors)
            warnings.append(error.toString());
    });
    // Repeater removes its visual parent before disposing of a selection.
    // The row still owns its geometry during this cleanup interval.
    selection->setParentItem(nullptr);
    QCoreApplication::processEvents();
    const qreal detachedHeight = selection->height();
    selection->setParentItem(row);
    QCoreApplication::processEvents();
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    QCOMPARE(detachedHeight, row->height());
    QCOMPARE(selection->height(), row->height());
    qInfo() << "[FIX:document-row] selection height survives visual detachment";
}

void F4DocumentSurfaceTests::terminalRowUpdateKeepsViewportIdle()
{
    auto frame = terminalFrame(0, 40, 0, 1, 40, true);
    frame.insert("altScreen", true);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QObject *timer = fixture.surface->findChild<QObject *>("nativeViewportSyncTimer");
    QVERIFY(timer);
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QTest::qWait(50);
    QSignalSpy negotiated(timer, SIGNAL(triggered()));
    QVERIFY(negotiated.isValid());

    const auto writes = [&] { return fixture.surface->property("poolSlotWriteCount").toInt(); };
    const int previousWrites = writes();
    auto rows = frame.value("windowRows").toList();
    auto row = rows[4].toMap();
    row.insert("text", "new selection");
    rows[4] = row;
    frame.insert("windowRows", rows);
    frame.insert("windowContentKey", "new selection");
    fixture.shell.setScene(documentScene(frame));
    // Two publications in a single event-loop turn use the newest cursor.
    // Stable grid rows should be ready before the next animation callback.
    frame.insert("cursorX", 6);
    fixture.shell.setScene(documentScene(frame));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::MetaCall);
    QVERIFY(writes() > previousWrites);
    QTest::qWait(50);
    QCOMPARE(negotiated.count(), 0);

    fixture.window->resize(760, 660);
    QTRY_VERIFY(negotiated.count() > 0);
}

void F4DocumentSurfaceTests::nativeViewportSyncDoesNotOutliveController()
{
    QStringList warnings;
    DocumentFixture fixture(documentScene(terminalFrame(0, 60, 0, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    connect(&fixture.engine, &QQmlEngine::warnings, this,
            [&warnings](const QList<QQmlError> &errors) {
        for (const auto &error : errors) {
            if (error.url().fileName() == "DocumentViewportController.qml")
                warnings.append(error.toString());
        }
    });
    fixture.surface->setProperty("nativeViewportHeight", 200);
    fixture.surface->setProperty("nativeViewportHeight", 240);
    // Destroy the callback's owner before the deferred geometry sync runs.
    delete fixture.window;
    fixture.window = nullptr;
    const auto actionsAtDestruction = fixture.shell.actions.size();
    QTest::qWait(30);
    QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    QCOMPARE(fixture.shell.actions.size(), actionsAtDestruction);
    qInfo() << "[FIX:document-viewport] pending sync expires with its controller";
}

void F4DocumentSurfaceTests::unrelatedStreamsDoNotReprojectDocumentRows()
{
    DocumentFixture fixture(documentScene(editorFrame(0, 120, 0, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QSignalSpy frames(fixture.surface, SIGNAL(frameChanged()));
    QSignalSpy active(fixture.surface, SIGNAL(interactionActiveChanged()));
    auto *registry = fixture.shell.surfaceRegistry();
    registry->applyShell({}, 2);
    const QVariantMap shell{{QStringLiteral("kind"), QStringLiteral("panels")},
                            {QStringLiteral("title"), QStringLiteral("Panels")}};
    registry->applyShell(shell, 3);
    emit fixture.shell.compactPresentationChanged({
        {QStringLiteral("shellPresent"), true},
        {QStringLiteral("replaceShell"), true},
        {QStringLiteral("shell"), shell},
    });
    registry->applyOperationsQueue({{QStringLiteral("kind"), "operationsQueue"}}, 1);
    QCoreApplication::processEvents();
    QCOMPARE(frames.size(), 0);
    QCOMPARE(active.size(), 0);
}

void F4DocumentSurfaceTests::openingDocumentHasNoStaleOrUnpositionedFrame_data()
{
    QTest::addColumn<bool>("editor");
    QTest::addColumn<bool>("reopen");
    QTest::newRow("first-viewer") << false << false;
    QTest::newRow("first-editor") << true << false;
    QTest::newRow("reopen-viewer") << false << true;
    QTest::newRow("reopen-editor") << true << true;
}

void F4DocumentSurfaceTests::openingDocumentHasNoStaleOrUnpositionedFrame()
{
    QFETCH(bool, editor);
    QFETCH(bool, reopen);
    QVariantMap oldFrame = editor ? editorFrame(0, 60, 0, 1)
                                  : viewerFrame(0, 60, 0, 1);
    oldFrame.insert(QStringLiteral("documentKey"), QStringLiteral("old-document"));
    DocumentFixture fixture(documentScene(reopen ? oldFrame : QVariantMap{}));
    if (!reopen) {
        QVERIFY(fixture.window);
        fixture.window->setProperty("documentSurfacePrewarmed", true);
        fixture.surface = fixture.window->findChild<QQuickItem *>(
            QStringLiteral("documentSurface"));
        QVERIFY(fixture.surface);
        fixture.list = fixture.surface->findChild<QQuickItem *>(QStringLiteral("documentList"));
        fixture.scrollBar = fixture.surface->findChild<QQuickItem *>(QStringLiteral("documentScrollBar"));
    }
    QVERIFY(fixture.ready());
    if (reopen)
        QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    fixture.shell.surfaceRegistry()->applyDocument({}, 2);
    QTRY_VERIFY(!fixture.surface->isVisible());

    const qreal wantedTop = editor ? 220 : 1200;
    QVariantMap nextFrame = editor ? editorFrame(200, 100, 220, 1)
                                   : viewerFrame(1000, 100, 1200, 1, 10, 5000);
    nextFrame.insert(QStringLiteral("id"), QStringLiteral("new-document"));
    nextFrame.insert(QStringLiteral("documentKey"), QStringLiteral("new-document"));
    struct PresentedState { bool initialized; QString key; qreal top; bool firstLineReady; };
    QList<PresentedState> frames;
    // beforeSynchronizing observes exactly what the next frame will consume;
    // waiting only for the final state misses a one-frame empty/stale surface.
    const auto connection = QObject::connect(fixture.window,
        &QQuickWindow::beforeSynchronizing, fixture.window, [&] {
            if (fixture.surface->isVisible()) {
                bool firstLineReady = false;
                const QString expected = editor ? "editor row 220" : "byte row 1200";
                QList<QQuickItem *> pending{fixture.list};
                while (!pending.isEmpty()) {
                    auto *item = pending.takeLast();
                    pending.append(item->childItems());
                    if (!item->isVisible() || item->objectName() != "documentPlainText"
                        || item->property("text").toString() != expected)
                        continue;
                    const qreal y = item->mapToItem(fixture.list, QPointF()).y();
                    firstLineReady |= y >= 0 && y < fixture.surface->property("rowHeight").toReal();
                }
                frames.append({fixture.surface->property("windowInitialized").toBool(),
                    fixture.surface->property("appliedDocumentKey").toString(),
                    topExtent(fixture.surface, fixture.list), firstLineReady});
            }
        }, Qt::DirectConnection);
    fixture.shell.surfaceRegistry()->applyDocument(nextFrame, 3);
    fixture.window->update();
    QTRY_VERIFY(!frames.isEmpty());
    QTest::qWait(80);
    QObject::disconnect(connection);
    for (const auto &frame : frames) {
        QVERIFY2(frame.initialized, "A visible document frame had no viewport placement");
        QCOMPARE(frame.key, QStringLiteral("new-document"));
        QCOMPARE(frame.top, wantedTop);
        QVERIFY2(frame.firstLineReady, "Ready metadata must never expose empty/stale first-line text");
    }
    QVERIFY(!fixture.window->grabWindow().isNull());
}

void F4DocumentSurfaceTests::documentSurfaceDoesNotPaintItsOwnBackdrop()
{
    DocumentFixture fixture(documentScene(viewerFrame(0, 20, 0, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    QCOMPARE(fixture.surface->property("color").value<QColor>().alphaF(), 0.0);
    QQuickItem *row = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        QList<QQuickItem *> pending{fixture.list};
        while (!pending.isEmpty()) {
            QQuickItem *item = pending.takeFirst();
            if (item->objectName() == QStringLiteral("documentRowDelegate")) {
                row = item;
                return true;
            }
            pending.append(item->childItems());
        }
        return false;
    }(), 3000);
    QCOMPARE(row->property("color").value<QColor>().alphaF(), 0.0);

    QVariant returned;
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "runBackground", Q_RETURN_ARG(QVariant, returned),
        Q_ARG(QVariant, QStringLiteral("#242424"))));
    QCOMPARE(QColor(returned.toString()).alphaF(), 0.0);
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "runBackground", Q_RETURN_ARG(QVariant, returned),
        Q_ARG(QVariant, QStringLiteral("#884422"))));
    QCOMPARE(QColor(returned.toString()), QColor(QStringLiteral("#884422")));
}

void F4DocumentSurfaceTests::documentHeaderRetainsFileIconColors()
{
    for (auto frame : {viewerFrame(0, 20, 0, 1), editorFrame(0, 40, 0, 1)}) {
        DocumentFixture fixture(documentScene(frame));
        QVERIFY(fixture.ready());
        fixture.engine.addImageProvider("f4icons", new DocumentIconCheck::ColorProvider);
        frame["baseName"] = "sample.exe";
        frame["iconColor"] = "#888888";
        fixture.shell.setScene(documentScene(frame));
        DocumentIconCheck::verifyFileColors(fixture.window,
            fixture.window->findChild<QQuickItem *>("documentHeaderSystemIcon"),
            fixture.window->findChild<QQuickItem *>("documentHeaderLucideIcon"));
    }
}

void F4DocumentSurfaceTests::documentHeaderRetainsIconAspect()
{
    for (auto frame : {viewerFrame(0, 20, 0, 1), editorFrame(0, 40, 0, 1)}) {
        frame["baseName"] = "wide.svg";
        frame["iconColor"] = "#ff0000";
        DocumentFixture fixture(documentScene(frame));
        QVERIFY(fixture.ready());
        DocumentIconCheck::verifyWide(fixture.window,
            fixture.window->findChild<QQuickItem *>("documentHeaderLucideIcon"));
    }
}

void F4DocumentSurfaceTests::documentHeaderShowsFullPathsForViewerAndEditor()
{
    const auto verify = [&](const QVariantMap &frame,
                            const QString &expectedLeft,
                            const QString &expectedRight) {
        DocumentFixture fixture(documentScene(frame));
        QVERIFY(fixture.ready());
        auto *header = fixture.window->findChild<QQuickItem *>(
            QStringLiteral("documentHeader"));
        auto *left = fixture.window->findChild<QQuickItem *>(
            QStringLiteral("documentHeaderLeft"));
        auto *right = fixture.window->findChild<QQuickItem *>(
            QStringLiteral("documentHeaderRight"));
        auto *icon = fixture.window->findChild<QQuickItem *>(
            QStringLiteral("documentHeaderIcon"));
        auto *lucideIcon = fixture.window->findChild<QQuickItem *>(
            QStringLiteral("documentHeaderLucideIcon"));
        QVERIFY(header);
        QVERIFY(left);
        QVERIFY(right);
        QVERIFY(icon);
        QVERIFY(lucideIcon);
        QTRY_VERIFY_WITH_TIMEOUT(header->isVisible(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(icon->isVisible(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(lucideIcon->isVisible(), 3000);
        QCOMPARE(left->property("text").toString(), expectedLeft.trimmed());
        QCOMPARE(right->property("text").toString(), expectedRight.trimmed());
        QVERIFY(left->property("readOnly").toBool());
        QVERIFY(left->property("selectByMouse").toBool());
        const QString oldClipboard = QGuiApplication::clipboard()->text();
        const auto restoreClipboard = qScopeGuard([&] { QGuiApplication::clipboard()->setText(oldClipboard); });
        const auto start = left->mapToScene(QPointF(2, left->height()/2)).toPoint();
        const auto end = left->mapToScene(QPointF(100, left->height()/2)).toPoint();
        QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, start);
        QTest::mouseMove(fixture.window, end, 20);
        QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, end);
        QTRY_VERIFY(!left->property("selectedText").toString().isEmpty());
        QVERIFY(left->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(fixture.window, "restoreSurfaceFocus"));
        QVERIFY(left->hasActiveFocus());
        QTest::keyClick(fixture.window, Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(left->property("selectedText").toString(), expectedLeft.trimmed());
        QTest::keyClick(fixture.window, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), expectedLeft.trimmed());
        QTest::keyClick(fixture.window, Qt::Key_X);
        QTest::keyClick(fixture.window, Qt::Key_Backspace);
        QTest::keyClick(fixture.window, Qt::Key_V, Qt::ControlModifier);
        QCOMPARE(left->property("text").toString(), expectedLeft.trimmed());
        for (auto *leaf : {left, right, lucideIcon}) {
            const auto origin = leaf->mapToScene(QPointF());
            const auto physical = origin * fixture.window->devicePixelRatio();
            QVERIFY2(qAbs(physical.x()-qRound64(physical.x())) < .001 && qAbs(physical.y()-qRound64(physical.y())) < .001,
                qPrintable(QString("%1 at %2,%3 px").arg(leaf->objectName()).arg(physical.x()).arg(physical.y())));
            QCOMPARE(leaf->mapToScene(QPointF(1,0))-origin, QPointF(1,0));
            QCOMPARE(leaf->mapToScene(QPointF(0,1))-origin, QPointF(0,1));
        }
        QVERIFY(fixture.window->grabWindow().save(QString("artifacts/selectable-header-%1-175.png").arg(frame.value("kind").toString())));
        QTest::keyClick(fixture.window, Qt::Key_Escape);
        QVERIFY(!left->hasActiveFocus());
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, start);
        QVERIFY(left->hasActiveFocus());
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
            fixture.list->mapToScene(QPointF(40, 10)).toPoint());
        QVERIFY(!left->hasActiveFocus());
        QVERIFY(fixture.surface->property("documentFileIconAvailable").toBool());
        QCOMPARE(fixture.surface->property("documentFileIconColor").value<QColor>(),
                 QColor(QStringLiteral("#8AE234")));
        QVERIFY(fixture.surface->property("documentFileIconSource")
                    .toUrl()
                    .toString()
                    .contains(QStringLiteral("file-code.svg")));
        QVERIFY(left->x() > icon->x());
        QVERIFY(fixture.surface->property("documentHeaderHeight").toReal() > 0);
        QVERIFY(fixture.surface->property("topInset").toReal()
                > fixture.surface->property("surfaceMenuInset").toReal());

        const qreal headerBottom = header->mapToScene(
            QPointF(0, header->height())).y();
        const qreal listTop = fixture.list->mapToScene(QPointF(0, 0)).y();
        QVERIFY(qAbs(headerBottom - listTop) < 0.001);
    };

    QVariantMap viewer = viewerFrame(0, 20, 0, 1);
    viewer.insert(QStringLiteral("path"),
                  QStringLiteral("C:\\work\\viewer\\window.txt"));
    viewer.insert(QStringLiteral("baseName"), QStringLiteral("window.txt"));
    verify(viewer, QStringLiteral("C:\\work\\viewer\\window.txt"),
           QStringLiteral(" UTF-8 │ Text │ 42%     "));
    QVariantMap editor = editorFrame(0, 40, 0, 1);
    editor.insert(QStringLiteral("path"),
                  QStringLiteral("C:\\work\\editor\\window.txt"));
    editor.insert(QStringLiteral("baseName"), QStringLiteral("window.txt"));
    verify(editor, QStringLiteral("C:\\work\\editor\\window.txt"),
           QStringLiteral(" UTF-8 │ 41,2     "));

    const QString longPath = QStringLiteral("C:\\work\\")
        + QStringLiteral("long-folder-name\\").repeated(12) + QStringLiteral("window.txt");
    viewer.insert(QStringLiteral("path"), longPath);
    verify(viewer, longPath, QStringLiteral(" UTF-8 │ Text │ 42%     "));

    QVariantMap generatedEditor = editorFrame(0, 40, 0, 1);
    generatedEditor.insert(QStringLiteral("path"),
                           QStringLiteral("C:\\Temp\\f4-generated.txt"));
    generatedEditor.insert(QStringLiteral("baseName"),
                           QStringLiteral("f4-generated.txt"));
    generatedEditor.insert(QStringLiteral("topBarLeft"),
                           QStringLiteral(" Search results: needle"));
    verify(generatedEditor, QStringLiteral("Search results: needle"),
           QStringLiteral(" UTF-8 │ 41,2     "));
}

void F4DocumentSurfaceTests::nativeViewportExcludesHeaderAndKeepsBottomCursorVisible()
{
    QVariantMap frame = editorFrame(0, 80, 0, 1);
    frame.insert(QStringLiteral("viewportSpan"), 30);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);

    QVariantMap viewportAction;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
            if (action.value(QStringLiteral("action")).toString()
                == QStringLiteral("document.viewport")) {
                viewportAction = action;
            }
        }
        return !viewportAction.isEmpty()
            && viewportAction.value(QStringLiteral("rows")).toInt() > 0;
    }(), 3000);

    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    const int completeRows = static_cast<int>(std::floor(
        (fixture.list->height() + 0.001) / rowHeight));
    QCOMPARE(viewportAction.value(QStringLiteral("rows")).toInt(), completeRows);
    QCOMPARE(fixture.surface->property("reportedViewportRows").toInt(),
             completeRows);
    QVERIFY(completeRows > 0);
    QVERIFY(completeRows < 30);

    frame.insert(QStringLiteral("viewportSpan"), completeRows);
    frame.insert(QStringLiteral("cursorAbsoluteRow"), completeRows - 1);
    frame.insert(QStringLiteral("windowGeneration"), 2);
    fixture.shell.setScene(documentScene(frame));

    QQuickItem *cursor = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((cursor = findEditorCursor(fixture.surface)) != nullptr,
                             3000);
    QTRY_VERIFY_WITH_TIMEOUT(cursor->isVisible(), 3000);
    const qreal cursorTop = cursor->mapToItem(fixture.list, 0, 0).y();
    QVERIFY(cursorTop >= 0.0);
    QVERIFY(cursorTop + cursor->height() <= fixture.list->height() + 0.001);

    const int reportedRows = fixture.surface->property("reportedViewportRows").toInt();
    QCOMPARE(fixture.surface->property("reportedViewportTarget").toString(),
             QStringLiteral("app"));
    QVERIFY(reportedRows > 0);
    fixture.shell.clearActions();
    fixture.surface->setProperty("interactionActive", false);
    QTest::qWait(100);
    // Standalone geometry is negotiated for the window session, rather than
    // owned by the currently displayed file. Deactivating/closing a document
    // must not clear the app viewport and make the next document inherit a
    // zero-row layout.
    for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
        QVERIFY2(action.value(QStringLiteral("rows")).toInt() != 0,
                 "standalone document deactivation cleared app viewport");
    }
    QCOMPARE(fixture.surface->property("reportedViewportRows").toInt(),
             reportedRows);
}

void F4DocumentSurfaceTests::standaloneDocumentsEndAtSharedKeyBarSeparator()
{
    const auto sceneWithKeyBar = [](const QVariantMap &frame) {
        QVariantMap scene = documentScene(frame);
        scene.insert(QStringLiteral("keyBar"), QVariantMap{
            {QStringLiteral("visible"), true},
            {QStringLiteral("items"), QVariantList{
                 QVariantMap{{QStringLiteral("key"), QStringLiteral("F1")},
                             {QStringLiteral("text"), QStringLiteral("Help")}},
             }},
        });
        return scene;
    };
    const auto verify = [&](const QVariantMap &frame) {
        DocumentFixture fixture(sceneWithKeyBar(frame));
        QVERIFY(fixture.ready());
        auto *keyBar = fixture.window->findChild<QQuickItem *>(
            QStringLiteral("keyBar"));
        auto *separator = fixture.window->findChild<QQuickItem *>(
            QStringLiteral("keyBarTopSeparator"));
        QVERIFY(keyBar);
        QVERIFY(separator);
        QTRY_VERIFY_WITH_TIMEOUT(keyBar->isVisible(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(fixture.list->height() > 0, 3000);

        const qreal listBottom = fixture.list->mapToScene(
            QPointF(0, fixture.list->height())).y();
        const qreal keyBarTop = keyBar->mapToScene(QPointF(0, 0)).y();
        const qreal separatorTop = separator->mapToScene(QPointF(0, 0)).y();
        QVERIFY(qAbs(listBottom - keyBarTop) < 0.001);
        QVERIFY(qAbs(separatorTop - keyBarTop) < 0.001);
        QVERIFY(separator->height() > 0);
        QVERIFY(qAbs(fixture.surface->property("bottomInset").toReal()
                     - keyBar->height()) < 0.001);
    };

    verify(viewerFrame(0, 20, 0, 1));
    verify(editorFrame(0, 40, 0, 1));
}

void F4DocumentSurfaceTests::finalViewportAlignsLastRowBelowFractionalBottom()
{
    // A 599 px surface leaves a one-pixel remainder below a 30-row,
    // 20 px/row semantic window. The last row must be aligned to the bottom
    // of the ListView rather than left one pixel below its visible area.
    const QVariantMap frame = viewerFrame(700, 30, 700, 1, 10, 1000);
    DocumentFixture fixture(documentScene(frame), 599);
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.surface->property("displayedRows").toList().size(), 30,
        3000);

    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    const qreal minimumY = fixture.surface->property("loadedSlotStart").toInt()
                           * rowHeight;
    const qreal maximumY = qMax(
        minimumY,
        fixture.surface->property("loadedSlotEnd").toInt() * rowHeight
            - fixture.list->height());
    qInfo() << "end placement dpr/contentY/maximumY/height/rowHeight"
            << fixture.window->devicePixelRatio()
            << fixture.list->property("contentY") << maximumY
            << fixture.list->height() << rowHeight;
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.list->property("contentY").toReal() - maximumY) < 0.01,
        3000);
    QVERIFY(maximumY > minimumY);

    const qreal loadedBottom =
        fixture.surface->property("loadedSlotEnd").toInt() * rowHeight;
    QVERIFY(loadedBottom
            <= fixture.list->property("contentY").toReal()
                   + fixture.list->height() + 0.01);
}

void F4DocumentSurfaceTests::editorTripleClickSendsLineSelectionPress()
{
    QVariantMap frame = editorFrame(0, 40, 0, 1);
    frame.insert("viewportColumns", 80);
    frame.insert("documentKey", "triple-click-editor");
    frame.insert("layoutRevision", 9);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    const QPoint point = fixture.list->mapToScene(QPointF(38, rowHeight * 1.5)).toPoint();
    fixture.shell.clearActions();

    // An explicit delay lets Qt classify the second of the real presses as a double-click.
    for (int click = 0; click < 4; ++click)
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, point, 1);

    QList<QVariantMap> presses;
    for (const auto &action : std::as_const(fixture.shell.actions)) {
        if (action.value("action") == "editor.mouse" && action.value("phase") == "press")
            presses.append(action);
    }
    QCOMPARE(presses.size(), 4);
    QVERIFY(!presses[0].value("doubleClick").toBool() && !presses[0].value("tripleClick").toBool());
    QVERIFY(presses[1].value("doubleClick").toBool());
    QVERIFY(presses[2].value("tripleClick").toBool());
    QVERIFY(!presses[2].value("doubleClick").toBool());
    QCOMPARE(presses[2].value("rowOffset").toInt(), 537);
    QVERIFY(!presses[3].value("tripleClick").toBool());
}

void F4DocumentSurfaceTests::editorPointerEventsAreForwardedAsSemanticMouseActions_data()
{
    QTest::addColumn<bool>("compactRows");
    QTest::addColumn<int>("firstRow");
    QTest::newRow("legacy-row-maps") << false << 0;
    QTest::newRow("native-compact-rows") << true << 0;
    QTest::newRow("native-paged-rows") << true << 200;
}

void F4DocumentSurfaceTests::editorPointerEventsAreForwardedAsSemanticMouseActions()
{
    QFETCH(bool, compactRows);
    QFETCH(int, firstRow);
    QVariantMap frame = editorFrame(firstRow, 40, firstRow, 1);
    if (compactRows)
        frame.insert("viewportColumns", 80);
    frame.insert("documentKey", "source-fragment-editor");
    frame.insert("layoutRevision", 9);
    frame.insert("scrollLeft", 17);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "sendWindowRequest",
        Q_ARG(QVariant, 200), Q_ARG(QVariant, 0),
        Q_ARG(QVariant, 0), Q_ARG(QVariant, false)));
    const int pendingGeneration = fixture.surface->property("requestedGeneration").toInt();
    const QVariantList pointerRows = fixture.surface->property("displayedRows").toList();
    fixture.shell.clearActions();

    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    const QPointF scenePoint = fixture.list->mapToScene(
        QPointF(34, rowHeight * 1.5));
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::ShiftModifier,
                      scenePoint.toPoint());
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 2, 1500);
    const QVariantMap press = fixture.shell.actions.constFirst();
    QCOMPARE(press.value(QStringLiteral("action")), QStringLiteral("editor.mouse"));
    QCOMPARE(press.value(QStringLiteral("phase")), QStringLiteral("press"));
    QCOMPARE(press.value(QStringLiteral("button")), QStringLiteral("left"));
    QVERIFY(press.value(QStringLiteral("column")).toInt() >= 0);
    QCOMPARE(press.value(QStringLiteral("row")).toInt(), 1);
    QCOMPARE(press.value("documentKey").toString(), QString("source-fragment-editor"));
    QCOMPARE(press.value("layoutRevision").toInt(), 9);
    QCOMPARE(press.value("rowOffset").toInt(), (firstRow + 1) * 500 + 37);
    QCOMPARE(press.value("scrollLeft").toInt(), 17);
    QVERIFY(!fixture.surface->property("windowRequestPending").toBool());
    QCOMPARE(fixture.surface->property("requestedGeneration").toInt(), pendingGeneration);
    QVERIFY(press.value(QStringLiteral("shift")).toBool());
    QCOMPARE(fixture.shell.actions.constLast().value(QStringLiteral("phase")),
             QStringLiteral("release"));
    QVariantMap canceled = editorFrame(180, 40, 200, pendingGeneration);
    if (compactRows)
        canceled.insert("viewportColumns", 80);
    canceled.insert("documentKey", "source-fragment-editor");
    canceled.insert("layoutRevision", 9);
    canceled.insert("scrollLeft", 17);
    fixture.shell.setScene(documentScene(canceled));
    QTest::qWait(30);
    QCOMPARE(fixture.surface->property("displayedRows").toList(), pointerRows);

    // A ListView may have a partially clipped first delegate while native
    // scrolling or a window rebase settles.  The pointer row must follow the
    // delegate under it, not a viewport-local row grid anchored at y=0.
    fixture.list->setProperty(
        "contentY", fixture.list->property("contentY").toReal()
                        + rowHeight * 0.6);
    QCoreApplication::processEvents();
    fixture.shell.clearActions();
    const QPointF fractionalPoint = fixture.list->mapToScene(
        QPointF(34, rowHeight * 0.6));
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                      fractionalPoint.toPoint());
    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 2, 1500);
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("row")).toInt(), 1);

    fixture.shell.clearActions();
    QTest::mousePress(fixture.window, Qt::RightButton, Qt::NoModifier,
                      scenePoint.toPoint());
    QTest::mouseMove(fixture.window, (scenePoint + QPointF(30, 24)).toPoint());
    QTest::mouseRelease(fixture.window, Qt::RightButton, Qt::NoModifier,
                        (scenePoint + QPointF(30, 24)).toPoint());
    QTRY_VERIFY_WITH_TIMEOUT(fixture.shell.actions.size() >= 3, 1500);
    QCOMPARE(fixture.shell.actions.constFirst().value(QStringLiteral("button")),
             QStringLiteral("right"));
    bool sawMove = false;
    for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
        sawMove = sawMove || action.value(QStringLiteral("moved")).toBool();
    }
    QVERIFY(sawMove);

    fixture.shell.clearActions();
    QTest::mouseDClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                       scenePoint.toPoint());
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.shell.actions.isEmpty(), 1500);
    bool sawDoubleClick = false;
    for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
        sawDoubleClick = sawDoubleClick
            || action.value(QStringLiteral("doubleClick")).toBool();
    }
    QVERIFY(sawDoubleClick);

    fixture.shell.clearActions();
    const qreal beforeWheelY = fixture.list->property("contentY").toReal();
    sendPixelWheel(fixture.window, scenePoint.toPoint(), -120);
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.list->property("contentY").toReal() > beforeWheelY, 1000);
    QTest::qWait(260);
    for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
        QVERIFY2(action.value(QStringLiteral("action")).toString()
                     != QStringLiteral("editor.mouse"),
                 "editor wheel input must stay in the QML scroll pipeline");
    }
}

void F4DocumentSurfaceTests::editorEdgeSelectionUsesCommittedSourceFragments()
{
    QVariantMap frame = editorFrame(20, 100, 40, 1);
    frame.insert("documentKey", "edge-source-editor");
    frame.insert("layoutRevision", 2);
    frame.insert("scrollLeft", 17);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    fixture.shell.clearActions();
    const auto sendPointer = [&](qreal x, qreal y, const QString &phase) {
        const QVariantMap point{{"x", x}, {"y", y},
            {"button", int(Qt::LeftButton)},
            {"buttons", phase == "release" ? 0 : int(Qt::LeftButton)},
            {"modifiers", 0}};
        return QMetaObject::invokeMethod(fixture.surface, "sendEditorMouse",
            Q_ARG(QVariant, point), Q_ARG(QVariant, phase),
            Q_ARG(QVariant, phase == "move"), Q_ARG(QVariant, false));
    };
    const auto mouseActions = [&] {
        QList<QVariantMap> actions;
        for (const auto &action : std::as_const(fixture.shell.actions)) {
            if (action.value("action") == "editor.mouse")
                actions.append(action);
        }
        return actions;
    };
    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    QVERIFY(sendPointer(100, rowHeight, "press"));
    QVERIFY(sendPointer(100, fixture.list->height() + 300, "move"));
    QVERIFY(sendPointer(100, fixture.list->height() + 300, "move"));
    QTRY_COMPARE(mouseActions().size(), 2);
    const auto edge = mouseActions().last();
    const int firstEdgeRow = (edge.value("rowOffset").toInt() - 37) / 500;
    QVERIFY(firstEdgeRow > 40 + fixture.list->height() / rowHeight);
    QVERIFY(firstEdgeRow <= 40 + fixture.list->height() / rowHeight + 2);
    QTest::qWait(50);
    QCOMPARE(mouseActions().size(), 2); // No unchanged endpoint queue.

    frame.insert("viewportStart", 43);
    frame.insert("viewportRow", 23);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY(mouseActions().size() > 2); // Same held physical pointer.
    QCOMPARE(mouseActions().last().value("rowOffset").toInt(),
             edge.value("rowOffset").toInt() + 3 * 500);
    QCOMPARE(mouseActions().last().value("scrollLeft").toInt(), 17);
    QVERIFY(sendPointer(100, fixture.list->height() + 300, "release"));
    const int releasedCount = mouseActions().size();
    frame.insert("viewportStart", 46);
    frame.insert("viewportRow", 26);
    fixture.shell.setScene(documentScene(frame));
    QTest::qWait(50);
    QCOMPARE(mouseActions().size(), releasedCount);

    // Left-edge columns remain signed so Go can reveal hidden text.
    fixture.shell.clearActions();
    QVERIFY(sendPointer(-20, rowHeight, "press"));
    QVERIFY(mouseActions().last().value("column").toInt() < 0);
    frame.insert("scrollLeft", 14);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY(mouseActions().size() > 1);
    QCOMPARE(mouseActions().last().value("scrollLeft").toInt(), 14);
    const int beforeReflow = mouseActions().size();
    frame.insert("layoutRevision", 3);
    fixture.shell.setScene(documentScene(frame));
    QTest::qWait(50);
    QCOMPARE(mouseActions().size(), beforeReflow);

    // In-viewport placement is not an edge gesture, even past a short line.
    fixture.shell.clearActions();
    QVERIFY(sendPointer(300, rowHeight, "press"));
    frame.insert("scrollLeft", 17);
    fixture.shell.setScene(documentScene(frame));
    QTest::qWait(50);
    QCOMPARE(mouseActions().size(), 1);
    QVERIFY(sendPointer(300, rowHeight, "release"));
}

void F4DocumentSurfaceTests::middleButtonAutoScrollsStandaloneDocuments_data()
{
    QTest::addColumn<QString>("kind");
    QTest::newRow("viewer") << QStringLiteral("viewer");
    QTest::newRow("editor") << QStringLiteral("editor");
}

void F4DocumentSurfaceTests::middleButtonAutoScrollsStandaloneDocuments()
{
    QFETCH(QString, kind);
    const bool editor = kind == QStringLiteral("editor");
    QVariantMap frame = editor
        ? editorFrame(0, 140, 40, 7, 5000)
        : viewerFrame(0, 140, 400, 7, 10, 5000);
    const QString documentKey = QStringLiteral("middle-scroll-") + kind;
    frame.insert(QStringLiteral("documentKey"), documentKey);
    frame.insert(QStringLiteral("layoutRevision"), 11);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);

    auto *middleArea = fixture.surface->findChild<QQuickItem *>(
        QStringLiteral("documentMiddleButtonArea"));
    auto *autoScroll = fixture.surface->findChild<QObject *>(
        QStringLiteral("documentMouseAutoScrollController"));
    QVERIFY(middleArea);
    QVERIFY(autoScroll);
    fixture.shell.clearActions();
    fixture.gallery.clearScrollingCursorRequests();

    const QString expectedAction = editor ? QStringLiteral("editor.scroll")
                                          : QStringLiteral("viewer.scrollWindow");
    const QString extentKey = editor ? QStringLiteral("visualRow")
                                     : QStringLiteral("offset");
    const auto matchingActions = [&] {
        QList<QVariantMap> actions;
        for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
            if (action.value(QStringLiteral("action")).toString()
                == expectedAction) {
                actions.append(action);
            }
        }
        return actions;
    };

    const QPointF centerInList(fixture.list->width() / 2,
                               fixture.list->height() / 2);
    const QPoint center = fixture.list->mapToScene(centerInList).toPoint();
    const QPoint lower = fixture.list
        ->mapToScene(centerInList + QPointF(0, fixture.list->height() * .30))
        .toPoint();
    const QPoint lowest = fixture.list
        ->mapToScene(centerInList + QPointF(0, fixture.list->height() * .45))
        .toPoint();

    // The middle-only hover layer must remain transparent to ordinary editor
    // selection and wheel delivery.
    if (editor) {
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier,
                          center);
        QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 2, 1000);
        QCOMPARE(fixture.shell.actions.constFirst()
                     .value(QStringLiteral("action")).toString(),
                 QStringLiteral("editor.mouse"));
        QCOMPARE(fixture.shell.actions.constFirst()
                     .value(QStringLiteral("phase")).toString(),
                 QStringLiteral("press"));
        QCOMPARE(fixture.shell.actions.constLast()
                     .value(QStringLiteral("phase")).toString(),
                 QStringLiteral("release"));
        fixture.shell.clearActions();
    }
    const qreal beforeWheel = fixture.list->property("contentY").toReal();
    sendPixelWheel(fixture.window, center, -12);
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.list->property("contentY").toReal() > beforeWheel, 1000);
    QVERIFY(fixture.surface->property("wheelGestureActive").toBool());
    fixture.shell.clearActions();
    const qreal initialContentY =
        fixture.list->property("contentY").toReal();

    // A press starts the shared frame-driven gesture. Once the pointer has
    // crossed its dead zone, release ends the held gesture for both document
    // kinds and must not leak an editor.mouse middle-button action.
    QTest::mousePress(fixture.window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY_WITH_TIMEOUT(autoScroll->property("scrollingMode").toBool(),
                             1000);
    QVERIFY(!autoScroll->property("animationRunning").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(
        !fixture.gallery.scrollingCursorRequests.isEmpty(), 1000);
    const QVariantMap cursorArmed =
        fixture.gallery.scrollingCursorRequests.constLast();
    QCOMPARE(cursorArmed.value(QStringLiteral("scrollingMode")).toBool(), true);
    QCOMPARE(cursorArmed.value(QStringLiteral("direction")).toInt(), 0);
    QVERIFY(!fixture.surface->property("wheelGestureActive").toBool());
    QTest::mouseMove(fixture.window, lower, 20);
    QTRY_VERIFY_WITH_TIMEOUT(
        autoScroll->property("animationRunning").toBool(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.list->property("contentY").toReal() > initialContentY + 1,
        1500);
    QTRY_VERIFY_WITH_TIMEOUT(!matchingActions().isEmpty(), 1500);
    QTRY_VERIFY_WITH_TIMEOUT(
        !fixture.gallery.scrollingCursorRequests.isEmpty()
            && fixture.gallery.scrollingCursorRequests.constLast()
                   .value(QStringLiteral("direction")).toInt() == 1,
        1000);
    const QVariantMap firstRequest = matchingActions().constFirst();
    QCOMPARE(firstRequest.value(QStringLiteral("target")).toString(),
             editor ? QStringLiteral("editor-window-test")
                    : QStringLiteral("document-under-test"));
    QCOMPARE(firstRequest.value(QStringLiteral("documentKey")).toString(),
             documentKey);
    QCOMPARE(firstRequest.value(QStringLiteral("layoutRevision")).toInt(), 11);
    const int firstExtent = firstRequest.value(extentKey).toInt();
    const int firstGeneration =
        firstRequest.value(QStringLiteral("generation")).toInt();
    QVERIFY(firstGeneration > 7);

    // The native/core round trip is deliberately left unacknowledged. New
    // animation frames must replace one pending destination with the newest
    // pointer intent instead of flooding IPC or freezing at the first sample.
    QTest::mouseMove(fixture.window, lowest, 20);
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        const QVariant pending =
            fixture.surface->property("pendingWindowIntent");
        return !pending.isNull()
            && pending.toMap().value(QStringLiteral("extent")).toInt()
                   > firstExtent;
    }(), 1500);
    QCOMPARE(matchingActions().size(), 1);

    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    const qreal loadedMaximum = qMax(
        fixture.surface->property("loadedSlotStart").toInt() * rowHeight,
        fixture.surface->property("loadedSlotEnd").toInt() * rowHeight
            - fixture.list->height());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.list->property("contentY").toReal() >= loadedMaximum - 1,
        3000);
    const int latestExtentBeforeAck = static_cast<int>(std::floor(
        fixture.surface->property("pendingWindowIntent").toMap()
            .value(QStringLiteral("extent")).toDouble()));

    // Reaching the edge of the bounded row pool is not the end of the
    // gesture. The first core ACK extends/rebases that pool, dispatches the
    // one newest destination, and leaves the same physical pointer driving it.
    const int ackWindowStart = qMax(0, firstExtent - (editor ? 40 : 400));
    QVariantMap ack = editor
        ? editorFrame(ackWindowStart, 140, firstExtent,
                      firstGeneration, 5000)
        : viewerFrame(ackWindowStart, 140, firstExtent,
                      firstGeneration, 10, 5000);
    ack.insert(QStringLiteral("documentKey"), documentKey);
    ack.insert(QStringLiteral("layoutRevision"), 11);
    fixture.shell.setScene(documentScene(ack));
    QTRY_VERIFY_WITH_TIMEOUT(matchingActions().size() >= 2, 3000);
    QVERIFY(autoScroll->property("scrollingMode").toBool());
    QVERIFY(autoScroll->property("animationRunning").toBool());
    const QVariantMap afterAck = matchingActions().constLast();
    QVERIFY(afterAck.value(QStringLiteral("generation")).toInt()
            > firstGeneration);
    QVERIFY2(afterAck.value(extentKey).toInt() >= latestExtentBeforeAck,
             qPrintable(QStringLiteral("dispatched %1, pending-before-ack %2")
                            .arg(afterAck.value(extentKey).toInt())
                            .arg(latestExtentBeforeAck)));

    QTest::mouseRelease(fixture.window, Qt::MiddleButton, Qt::NoModifier,
                        lowest);
    QTRY_VERIFY_WITH_TIMEOUT(
        !autoScroll->property("scrollingMode").toBool(), 1000);
    QVERIFY(!autoScroll->property("animationRunning").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(
        !fixture.gallery.scrollingCursorRequests.isEmpty()
            && !fixture.gallery.scrollingCursorRequests.constLast()
                    .value(QStringLiteral("scrollingMode")).toBool(),
        1000);
    if (editor) {
        for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
            QVERIFY2(action.value(QStringLiteral("action")).toString()
                         != QStringLiteral("editor.mouse"),
                     "GUI middle-button scrolling must not move the editor caret");
        }
    }

    // A stationary click intentionally leaves browser-style auto-scroll
    // armed. Later buttonless hover motion scrolls, and a second stationary
    // click toggles it off.
    const QPoint upper = fixture.list
        ->mapToScene(centerInList - QPointF(0, fixture.list->height() * .30))
        .toPoint();
    const qreal beforeHoverScroll =
        fixture.list->property("contentY").toReal();
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY_WITH_TIMEOUT(autoScroll->property("scrollingMode").toBool(),
                             1000);
    QVERIFY(!autoScroll->property("animationRunning").toBool());
    QTest::mouseMove(fixture.window, upper, 20);
    QTRY_VERIFY_WITH_TIMEOUT(
        autoScroll->property("animationRunning").toBool(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.list->property("contentY").toReal() < beforeHoverScroll - 1,
        1500);
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, upper);
    QTRY_VERIFY_WITH_TIMEOUT(
        !autoScroll->property("scrollingMode").toBool(), 1000);

    // A blocking overlay owns subsequent input and must cancel an armed
    // stationary gesture.
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY_WITH_TIMEOUT(autoScroll->property("scrollingMode").toBool(),
                             1000);
    fixture.shell.overlayState()->applyDialogsState({
        {QStringLiteral("dialogs"), QVariantList{QVariantMap{
             {QStringLiteral("id"), QStringLiteral("middle-scroll-dialog")},
             {QStringLiteral("kind"), QStringLiteral("dialog")},
             {QStringLiteral("title"), QStringLiteral("Blocking")},
             {QStringLiteral("x"), 4},
             {QStringLiteral("y"), 2},
             {QStringLiteral("w"), 30},
             {QStringLiteral("h"), 10},
             {QStringLiteral("controls"), QVariantList{}},
             {QStringLiteral("buttons"), QVariantList{}},
         }}},
    }, 100);
    QTRY_VERIFY_WITH_TIMEOUT(
        !autoScroll->property("scrollingMode").toBool(), 1000);
    fixture.shell.overlayState()->applyDialogsState({
        {QStringLiteral("dialogs"), QVariantList{}},
    }, 101);
    QCoreApplication::processEvents();

    // Changing to console input cannot leave GUI motion behind. The existing
    // console middle-button path remains authoritative and does not start the
    // QML frame animation.
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY_WITH_TIMEOUT(autoScroll->property("scrollingMode").toBool(),
                             1000);
    fixture.window->setProperty("mouseWheelMode", QStringLiteral("console"));
    QTRY_VERIFY_WITH_TIMEOUT(
        !autoScroll->property("scrollingMode").toBool(), 1000);
    fixture.shell.clearActions();
    const qreal beforeConsoleMiddle =
        fixture.list->property("contentY").toReal();
    QTest::mousePress(fixture.window, Qt::MiddleButton, Qt::NoModifier, center);
    QTest::mouseMove(fixture.window, lower, 20);
    QTest::mouseRelease(fixture.window, Qt::MiddleButton, Qt::NoModifier,
                        lower);
    QTest::qWait(80);
    QCOMPARE(fixture.list->property("contentY").toReal(),
             beforeConsoleMiddle);
    QVERIFY(!autoScroll->property("animationRunning").toBool());
    if (editor) {
        QList<QVariantMap> mouseActions;
        for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
            if (action.value(QStringLiteral("action")).toString()
                == QStringLiteral("editor.mouse")) {
                mouseActions.append(action);
            }
        }
        QCOMPARE(mouseActions.size(), 3);
        QCOMPARE(mouseActions.at(0).value(QStringLiteral("phase")).toString(),
                 QStringLiteral("press"));
        QCOMPARE(mouseActions.at(0).value(QStringLiteral("button")).toString(),
                 QStringLiteral("middle"));
        QCOMPARE(mouseActions.at(1).value(QStringLiteral("phase")).toString(),
                 QStringLiteral("move"));
        QCOMPARE(mouseActions.at(1).value(QStringLiteral("button")).toString(),
                 QStringLiteral("middle"));
        QCOMPARE(mouseActions.at(2).value(QStringLiteral("phase")).toString(),
                 QStringLiteral("release"));
        QCOMPARE(mouseActions.at(2).value(QStringLiteral("button")).toString(),
                 QStringLiteral("none"));
    }
    fixture.window->setProperty("mouseWheelMode", QStringLiteral("gui"));

    // Coordinates from the old wrap/geometry epoch cannot survive reflow.
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY_WITH_TIMEOUT(autoScroll->property("scrollingMode").toBool(),
                             1000);
    frame.insert(QStringLiteral("layoutRevision"), 12);
    frame.insert(QStringLiteral("layoutPending"), true);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(
        !autoScroll->property("scrollingMode").toBool(), 1000);
    QVERIFY(!autoScroll->property("animationRunning").toBool());

    // Once the new layout is committed, deactivation cancels the gesture and
    // any grabbed middle press without leaving a frame animation alive.
    const int restoredGeneration =
        afterAck.value(QStringLiteral("generation")).toInt() + 1;
    QVariantMap restored = editor
        ? editorFrame(0, 140, 40, restoredGeneration, 5000)
        : viewerFrame(0, 140, 400, restoredGeneration, 10, 5000);
    restored.insert(QStringLiteral("documentKey"), documentKey);
    restored.insert(QStringLiteral("layoutRevision"), 12);
    fixture.shell.setScene(documentScene(restored));
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.surface->property("appliedLayoutRevision").toInt(), 12, 3000);
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY_WITH_TIMEOUT(autoScroll->property("scrollingMode").toBool(),
                             1000);
    fixture.surface->setProperty("interactionActive", false);
    QTRY_VERIFY_WITH_TIMEOUT(
        !autoScroll->property("scrollingMode").toBool(), 1000);
    QVERIFY(!autoScroll->property("animationRunning").toBool());
}

void F4DocumentSurfaceTests::initTestCase()
{
    QQuickWindow::setTextRenderType(QQuickWindow::NativeTextRendering);
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QGuiApplication::styleHints()->setCursorFlashTime(0);
    qmlRegisterType<TestGrid>("F4QtHost", 1, 0, "VtuiGridItem");
}

void F4DocumentSurfaceTests::fractionalPixelWheelCoalescesUntilAckAndPreservesAnchor()
{
    QVariantMap frame = viewerFrame(0, 80, 200, 4);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(fixture.surface->property("displayedRows").toList().size(),
                              80, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(topExtent(fixture.surface, fixture.list) - 200.0) < 0.01, 3000);

    fixture.shell.clearActions();
    const qreal initialY = fixture.list->property("contentY").toReal();
    sendPixelWheel(fixture.window, QPoint(300, 300), -13);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.list->property("contentY").toReal()
             - (initialY + 13.0)) < 0.25, 1000);
    QVERIFY(std::fmod(fixture.list->property("contentY").toReal(),
                      fixture.surface->property("rowHeight").toReal()) != 0.0);

    QTRY_COMPARE_WITH_TIMEOUT(fixture.shell.actions.size(), 1, 1500);
    QCOMPARE(fixture.shell.actions.constFirst().value(QStringLiteral("action")),
             QStringLiteral("viewer.scrollWindow"));
    QCOMPARE(fixture.shell.actions.constFirst().value(QStringLiteral("offset")).toInt(),
             206);
    QVERIFY(fixture.surface->property("windowRequestPending").toBool());

    // More pixel input remains local while the first semantic request is in
    // flight. It must neither be dropped nor create a second request.
    sendPixelWheel(fixture.window, QPoint(300, 300), -7);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(topExtent(fixture.surface, fixture.list) - 210.0) < 0.01, 1000);
    QVERIFY(fixture.surface->property("wheelGestureActive").toBool());
    QTest::qWait(60);
    QCOMPARE(fixture.shell.actions.size(), 1);
    const qreal physicalYBeforeAck =
        fixture.list->property("contentY").toReal();
    QObject *rowModel = fixture.surface->findChild<QObject *>(
        QStringLiteral("documentRowsModel"));
    QVERIFY(rowModel);
    const int poolCountBeforeAck = rowModel->property("count").toInt();

    // The acknowledgement replaces the bounded row window. Because both
    // windows contain extent 210, the visible fractional anchor stays fixed
    // even though local contentY is rebased from one model origin to another.
    frame = viewerFrame(80, 80, 200, 5);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(
        !fixture.surface->property("windowRequestPending").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(topExtent(fixture.surface, fixture.list) - 210.0) < 0.01, 3000);
    QCOMPARE(fixture.list->property("contentY").toReal(),
             physicalYBeforeAck);
    QCOMPARE(rowModel->property("count").toInt(), poolCountBeforeAck);
    QCOMPARE(fixture.surface->property("displayedRows").toList()
                 .constFirst().toMap().value(QStringLiteral("offset")).toInt(),
             0);
    // Once the pixel gesture has been idle for 180 ms, compaction may safely
    // recenter local coordinates. The same global fractional anchor remains.
    QTRY_VERIFY_WITH_TIMEOUT(
        !fixture.surface->property("wheelGestureActive").toBool(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("displayedRows").toList().constFirst().toMap()
                .value(QStringLiteral("offset")).toInt() == 80,
        1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(topExtent(fixture.surface, fixture.list) - 210.0) < 0.01, 1000);
    QTest::qWait(80);
    // The 7 px accumulated while generation 5 was pending is committed only
    // after that ACK, as a single follow-up request rather than being lost.
    QCOMPARE(fixture.shell.actions.size(), 2);
    QCOMPARE(fixture.shell.actions.constLast()
                 .value(QStringLiteral("offset")).toInt(), 210);
    QCOMPARE(fixture.shell.actions.constLast()
                 .value(QStringLiteral("generation")).toInt(), 6);
}

void F4DocumentSurfaceTests::activeFlickRebasesAtomicallyAcrossWindowAck()
{
    QVariantMap frame = viewerFrame(0, 120, 400, 4, 10, 4000);
    DocumentFixture fixture(documentScene(frame), 400);
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(topExtent(fixture.surface, fixture.list) - 400.0) < 0.01,
        3000);

    QSignalSpy flickStarted(fixture.list, SIGNAL(flickStarted()));
    QSignalSpy flickEnded(fixture.list, SIGNAL(flickEnded()));
    QSignalSpy movementEnded(fixture.list, SIGNAL(movementEnded()));
    QVERIFY(flickStarted.isValid());
    QVERIFY(flickEnded.isValid());
    QVERIFY(movementEnded.isValid());

    QVERIFY(QMetaObject::invokeMethod(fixture.list, "flick",
                                      Qt::DirectConnection,
                                      Q_ARG(qreal, 0.0),
                                      Q_ARG(qreal, -900.0)));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.list->property("flicking").toBool(),
                             1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.list->property("verticalVelocity").toReal()) > 100.0,
        1000);

    flickStarted.clear();
    flickEnded.clear();
    movementEnded.clear();
    const qreal extentBefore = topExtent(fixture.surface, fixture.list);
    const qreal contentYBefore = fixture.list->property("contentY").toReal();
    const qreal velocityBefore =
        fixture.list->property("verticalVelocity").toReal();
    QObject *rowModel = fixture.surface->findChild<QObject *>(
        QStringLiteral("documentRowsModel"));
    QVERIFY(rowModel);
    const int poolCountBefore = rowModel->property("count").toInt();
    QVERIFY(poolCountBefore >= 120);

    // Model a request that is already in flight.  The replacement window
    // overlaps the live top anchor but has a different local origin.
    fixture.surface->setProperty("windowRequestPending", true);
    fixture.surface->setProperty("requestedExtent", extentBefore);
    fixture.surface->setProperty("requestedFraction",
                                 extentBefore / 10.0
                                     - std::floor(extentBefore / 10.0));
    fixture.surface->setProperty("requestedGeneration", 5);
    fixture.surface->setProperty("resumeVelocity", velocityBefore);
    fixture.surface->setProperty("requestPreservesLiveAnchor", true);

    struct FrameSample {
        qint64 timeMs = 0;
        qreal extent = 0;
        qreal contentY = 0;
        qreal velocity = 0;
        bool flicking = false;
    };
    QVector<FrameSample> samples;
    QElapsedTimer clock;
    clock.start();
    frame = viewerFrame(200, 120, qFloor(extentBefore), 5, 10, 4000);
    fixture.shell.setScene(documentScene(frame));
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow",
                                      Qt::DirectConnection));

    // The newly loaded rows occupy already allocated slots. The logical top
    // row, physical contentY, fractional pixel anchor and native kinetic
    // timeline are all unchanged in the same event-loop turn.
    const qreal extentAfter = topExtent(fixture.surface, fixture.list);
    const qreal contentYAfter = fixture.list->property("contentY").toReal();
    const qreal velocityAfter =
        fixture.list->property("verticalVelocity").toReal();
    QVERIFY(qAbs(extentAfter - extentBefore) < 0.01);
    QCOMPARE(contentYAfter, contentYBefore);
    QVERIFY(fixture.list->property("moving").toBool());
    QVERIFY(fixture.list->property("flicking").toBool());
    QVERIFY(qAbs(velocityAfter - velocityBefore) < 0.01);
    QCOMPARE(flickStarted.size(), 0);
    QCOMPARE(flickEnded.size(), 0);
    QCOMPARE(movementEnded.size(), 0);
    QVERIFY(!fixture.surface->property("windowRequestPending").toBool());
    QCOMPARE(rowModel->property("count").toInt(), poolCountBefore);
    QVERIFY(fixture.surface->property("loadedSlotStart").toInt() >= 0);
    QVERIFY(fixture.surface->property("loadedSlotEnd").toInt()
            <= poolCountBefore);
    const int visibleRows = qCeil(fixture.list->height()
                                  / fixture.surface->property("rowHeight")
                                        .toReal());
    const int liveRowDelegates =
        fixture.surface->property("liveRowDelegateCount").toInt();
    QVERIFY(liveRowDelegates > 0);
    QVERIFY2(liveRowDelegates <= visibleRows + 10,
             qPrintable(QStringLiteral("pool materialized %1 delegates for %2 visible rows")
                            .arg(liveRowDelegates).arg(visibleRows)));

    for (int frameIndex = 0; frameIndex < 5; ++frameIndex) {
        fixture.window->update();
        QTest::qWait(16);
        samples.append(FrameSample{
            clock.elapsed(),
            topExtent(fixture.surface, fixture.list),
            fixture.list->property("contentY").toReal(),
            fixture.list->property("verticalVelocity").toReal(),
            fixture.list->property("flicking").toBool(),
        });
    }
    QCOMPARE(samples.size(), 5);

    // Sample actual presented frames.  No frame may expose the new window at
    // contentY == 0 (a roughly 200-byte backward jump here), and velocity may
    // only evolve through the original Flickable deceleration.
    qreal previousExtent = extentAfter;
    qreal previousContentY = contentYAfter;
    qreal previousSpeed = qAbs(velocityAfter);
    qint64 previousTimeMs = 0;
    for (const FrameSample &sample : std::as_const(samples)) {
        QVERIFY(sample.flicking);
        QVERIFY2(sample.extent + 0.05 >= previousExtent,
                 qPrintable(QStringLiteral("non-monotonic frame: %1 -> %2")
                                .arg(previousExtent).arg(sample.extent)));
        const qreal elapsedSeconds =
            qBound(0.001,
                   qreal(sample.timeMs - previousTimeMs) / 1000.0,
                   0.1);
        const qreal continuousAdvanceLimit =
            previousSpeed * elapsedSeconds + 25.0;
        QVERIFY2(sample.extent - previousExtent < continuousAdvanceLimit,
                 qPrintable(QStringLiteral("discontinuous frame: %1 -> %2 "
                                           "in %3 ms (limit %4)")
                                .arg(previousExtent).arg(sample.extent)
                                .arg(sample.timeMs - previousTimeMs)
                                .arg(continuousAdvanceLimit)));
        QVERIFY(sample.contentY + 0.05 >= previousContentY);
        QVERIFY(sample.velocity * velocityAfter > 0);
        QVERIFY(qAbs(sample.velocity) <= previousSpeed + 10.0);
        previousExtent = sample.extent;
        previousContentY = sample.contentY;
        previousSpeed = qAbs(sample.velocity);
        previousTimeMs = sample.timeMs;
    }
    QCOMPARE(flickStarted.size(), 0);
    QCOMPARE(flickEnded.size(), 0);
    QCOMPARE(movementEnded.size(), 0);
}

void F4DocumentSurfaceTests::activeUpwardEditorFlickKeepsStableSlotsAcrossAck()
{
    QVariantMap frame = editorFrame(40, 90, 70, 8);
    DocumentFixture fixture(documentScene(frame), 400);
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(topExtent(fixture.surface, fixture.list) - 70.0) < 0.01,
        3000);

    QVERIFY(QMetaObject::invokeMethod(fixture.list, "flick",
                                      Qt::DirectConnection,
                                      Q_ARG(qreal, 0.0),
                                      Q_ARG(qreal, 900.0)));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.list->property("flicking").toBool(),
                             1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.list->property("verticalVelocity").toReal() < -100.0,
        1000);

    QSignalSpy flickEnded(fixture.list, SIGNAL(flickEnded()));
    QSignalSpy movementEnded(fixture.list, SIGNAL(movementEnded()));
    const qreal extentBefore = topExtent(fixture.surface, fixture.list);
    const qreal contentYBefore = fixture.list->property("contentY").toReal();
    const qreal velocityBefore =
        fixture.list->property("verticalVelocity").toReal();
    fixture.surface->setProperty("windowRequestPending", true);
    fixture.surface->setProperty("requestedExtent", extentBefore);
    fixture.surface->setProperty("requestedFraction",
                                 extentBefore - std::floor(extentBefore));
    fixture.surface->setProperty("requestedGeneration", 9);
    fixture.surface->setProperty("resumeVelocity", velocityBefore);
    fixture.surface->setProperty("requestPreservesLiveAnchor", true);

    frame = editorFrame(10, 90, qFloor(extentBefore), 9);
    fixture.shell.setScene(documentScene(frame));
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow",
                                      Qt::DirectConnection));

    QVERIFY(qAbs(topExtent(fixture.surface, fixture.list) - extentBefore)
            < 0.01);
    QCOMPARE(fixture.list->property("contentY").toReal(), contentYBefore);
    QCOMPARE(fixture.list->property("verticalVelocity").toReal(),
             velocityBefore);
    QVERIFY(fixture.list->property("moving").toBool());
    QVERIFY(fixture.list->property("flicking").toBool());
    QCOMPARE(flickEnded.size(), 0);
    QCOMPARE(movementEnded.size(), 0);

    QCOMPARE(flickEnded.size(), 0);
    QCOMPARE(movementEnded.size(), 0);
}

void F4DocumentSurfaceTests::frameOnlyEditorUpdateDoesNotResetLiveFlick()
{
    QVariantMap frame{
        {QStringLiteral("id"), QStringLiteral("live-editor-test")},
        {QStringLiteral("kind"), QStringLiteral("editor")},
        {QStringLiteral("scrollUnit"), QStringLiteral("rows")},
        {QStringLiteral("rows"), editorRows(30, 30)},
        {QStringLiteral("windowRows"), editorRows(0, 100)},
        {QStringLiteral("windowStart"), 0},
        {QStringLiteral("windowEnd"), 100},
        {QStringLiteral("viewportStart"), 30},
        {QStringLiteral("viewportSpan"), 30},
        {QStringLiteral("viewportRow"), 30},
        {QStringLiteral("contentExtent"), 200},
        {QStringLiteral("contentExtentKnown"), true},
        {QStringLiteral("cursorAbsoluteRow"), 32},
        {QStringLiteral("cursorVisualColumn"), 2},
        {QStringLiteral("cursorVisible"), true},
        {QStringLiteral("windowGeneration"), 1},
    };
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);

    QSignalSpy contentYChanges(fixture.list, SIGNAL(contentYChanged()));
    QVERIFY(contentYChanges.isValid());
    const qreal manualY =
        fixture.surface->property("loadedSlotStart").toInt()
            * fixture.surface->property("rowHeight").toReal()
        + 633.25;
    fixture.list->setProperty("contentY", manualY);
    QCOMPARE(fixture.list->property("contentY").toReal(), manualY);
    QVERIFY(contentYChanges.count() > 0);

    QVERIFY(QMetaObject::invokeMethod(fixture.list, "flick",
                                      Qt::DirectConnection,
                                      Q_ARG(qreal, 0.0),
                                      Q_ARG(qreal, -600.0)));
    QTRY_VERIFY_WITH_TIMEOUT(fixture.list->property("flicking").toBool(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.list->property("verticalVelocity").toReal()) > 1.0,
        1000);

    fixture.shell.clearActions();
    const qreal contentYBefore = fixture.list->property("contentY").toReal();
    const qreal velocityBefore =
        fixture.list->property("verticalVelocity").toReal();
    const int changesBefore = contentYChanges.count();
    const QString signatureBefore =
        fixture.surface->property("appliedWindowSignature").toString();

    // Cursor-only editor scenes are frequent while a native flick is live.
    // Apply the queued frame synchronously so an animation clock tick cannot
    // disguise a model-replacement jump as ordinary inertial movement.
    frame.insert(QStringLiteral("cursorAbsoluteRow"), 33);
    frame.insert(QStringLiteral("cursorVisualColumn"), 7);
    fixture.shell.setScene(documentScene(frame));
    QCOMPARE(fixture.surface->property("frame").toMap()
                 .value(QStringLiteral("cursorAbsoluteRow")).toInt(),
             33);
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow",
                                      Qt::DirectConnection));

    QCOMPARE(fixture.surface->property("appliedWindowSignature").toString(),
             signatureBefore);
    QCOMPARE(fixture.list->property("contentY").toReal(), contentYBefore);
    QCOMPARE(contentYChanges.count(), changesBefore);
    QVERIFY(fixture.list->property("moving").toBool());
    QVERIFY(fixture.list->property("flicking").toBool());
    QCOMPARE(fixture.list->property("verticalVelocity").toReal(),
             velocityBefore);
    QVERIFY(fixture.shell.actions.isEmpty());

    // Once the event loop advances, inertia must continue from that exact
    // state rather than having been silently cancelled by the frame update.
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.list->property("contentY").toReal() - contentYBefore)
            > 0.001,
        1000);
    QVERIFY(fixture.list->property("moving").toBool());
    QVERIFY(fixture.list->property("flicking").toBool());
    QVERIFY(qAbs(fixture.list->property("verticalVelocity").toReal()) > 1.0);
    QVERIFY(fixture.shell.actions.isEmpty());
}

void F4DocumentSurfaceTests::overlappingEditorUpdateTouchesOnlyChangedSlots()
{
    QVariantMap frame = editorFrame(40, 90, 70, 1);
    DocumentFixture fixture(documentScene(frame), 400);
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(topExtent(fixture.surface, fixture.list) - 70.0) < 0.01,
        3000);

    QObject *rowModel = fixture.surface->findChild<QObject *>(
        QStringLiteral("documentRowsModel"));
    QVERIFY(rowModel);
    const int poolCount = rowModel->property("count").toInt();

    QQuickItem *untouchedText = nullptr;
    QList<QQuickItem *> pendingItems{fixture.surface};
    while (!pendingItems.isEmpty()) {
        auto *item = pendingItems.takeLast();
        pendingItems.append(item->childItems());
        if (item->isVisible() && item->objectName() == "documentPlainText"
            && item->property("text").toString() == "editor row 75") {
            untouchedText = item;
            break;
        }
    }
    QVERIFY(untouchedText);
    const auto textProperty = untouchedText->metaObject()->property(
        untouchedText->metaObject()->indexOfProperty("text"));
    QSignalSpy untouchedTextChanges(untouchedText, textProperty.notifySignal());
    QVERIFY(untouchedTextChanges.isValid());

    // A Shift/drag selection repaint keeps the same absolute window and
    // changes only the content key of the endpoint row.
    QVariantList rows = frame.value(QStringLiteral("windowRows")).toList();
    QVariantMap changed = rows.at(44).toMap();
    changed.insert(QStringLiteral("contentKey"),
                   QStringLiteral("editor-row-84-selected"));
    changed.insert(QStringLiteral("text"),
                   QStringLiteral("editor row 84 selected"));
    rows[44] = changed;
    frame.insert(QStringLiteral("windowRows"), rows);
    fixture.surface->setProperty("poolSlotWriteCount", 0);
    fixture.shell.setScene(documentScene(frame));
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow",
                                      Qt::DirectConnection));
    QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt(), 1);
    QCOMPARE(untouchedTextChanges.size(), 0);
    QCOMPARE(rowModel->property("count").toInt(), poolCount);
    QVERIFY(qAbs(topExtent(fixture.surface, fixture.list) - 70.0) < 0.01);

    // A one-row edge scroll keeps all 89 overlapping slots in place. One
    // entering row is filled and the single leaving slot is cleared.
    frame = editorFrame(41, 90, 71, 2);
    rows = frame.value(QStringLiteral("windowRows")).toList();
    changed = rows.at(43).toMap();
    changed.insert(QStringLiteral("contentKey"),
                   QStringLiteral("editor-row-84-selected"));
    changed.insert(QStringLiteral("text"),
                   QStringLiteral("editor row 84 selected"));
    rows[43] = changed;
    frame.insert(QStringLiteral("windowRows"), rows);
    fixture.surface->setProperty("poolSlotWriteCount", 0);
    fixture.shell.setScene(documentScene(frame));
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow",
                                      Qt::DirectConnection));
    QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt(), 2);
    QCOMPARE(rowModel->property("count").toInt(), poolCount);
    QVERIFY(qAbs(topExtent(fixture.surface, fixture.list) - 71.0) < 0.01);
}

void F4DocumentSurfaceTests::scrollBarReflectsGlobalExtentAndKnownState()
{
    QVariantMap frame = viewerFrame(1000, 80, 1250, 1, 25, 10000);
    frame.insert(QStringLiteral("viewportSpan"), 750);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.scrollBar->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.scrollBar->property("position").toReal() - 0.125) < 0.002,
        3000);

    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    const qreal visibleRows = fixture.list->height() / rowHeight;
    const qreal expectedVisibleSpan = visibleRows * 25.0;
    QVERIFY(visibleRows > 0.0);
    QVERIFY(visibleRows < 30.0);
    QVERIFY(expectedVisibleSpan > 0.0);
    QVERIFY(expectedVisibleSpan < 750.0);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.scrollBar->property("size").toReal()
             - expectedVisibleSpan / 10000.0) < 0.000001,
        3000);

    // An editor whose background index has not established a total yet must
    // not expose a falsely authoritative thumb.
    frame.insert(QStringLiteral("contentExtentKnown"), false);
    frame.insert(QStringLiteral("windowGeneration"), 2);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.scrollBar->isVisible(), 3000);
}

void F4DocumentSurfaceTests::editorScrollBarEndpointMapsLastViewportToRowNinety()
{
    const QVariantMap frame{
        {QStringLiteral("id"), QStringLiteral("editor-endpoint-test")},
        {QStringLiteral("kind"), QStringLiteral("editor")},
        {QStringLiteral("scrollUnit"), QStringLiteral("rows")},
        {QStringLiteral("rows"), editorRows(90, 10)},
        {QStringLiteral("windowRows"), editorRows(0, 100)},
        {QStringLiteral("windowStart"), 0},
        {QStringLiteral("windowEnd"), 100},
        {QStringLiteral("viewportStart"), 90},
        {QStringLiteral("viewportSpan"), 10},
        {QStringLiteral("viewportRow"), 90},
        {QStringLiteral("contentExtent"), 100},
        {QStringLiteral("contentExtentKnown"), true},
        {QStringLiteral("cursorAbsoluteRow"), 90},
        {QStringLiteral("cursorVisualColumn"), 0},
        {QStringLiteral("cursorVisible"), true},
        {QStringLiteral("windowGeneration"), 1},
    };
    DocumentFixture fixture(documentScene(frame), 200);
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    const qreal visibleRows = fixture.list->height()
                              / fixture.surface->property("rowHeight").toReal();
    qInfo() << "editor end dpr/contentY/topExtent/expected/height"
            << fixture.window->devicePixelRatio() << fixture.list->property("contentY")
            << topExtent(fixture.surface, fixture.list) << (100.0 - visibleRows)
            << fixture.list->height();
    QVERIFY(visibleRows > 0.0);
    QVERIFY(visibleRows < 10.0);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.scrollBar->isVisible(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(topExtent(fixture.surface, fixture.list)
             - (100.0 - visibleRows)) < 0.000001,
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.scrollBar->property("position").toReal()
             - (1.0 - visibleRows / 100.0))
            < 0.000001,
        3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.scrollBar->property("size").toReal()
             - visibleRows / 100.0)
            < 0.000001,
        3000);
    QCOMPARE(fixture.scrollBar->property("position").toReal()
                 + fixture.scrollBar->property("size").toReal(),
             1.0);
}

void F4DocumentSurfaceTests::editorCursorTracksAbsoluteWindowRowAndVisibility()
{
    QVariantMap frame{
        {QStringLiteral("id"), QStringLiteral("editor-under-test")},
        {QStringLiteral("kind"), QStringLiteral("editor")},
        {QStringLiteral("scrollUnit"), QStringLiteral("rows")},
        {QStringLiteral("rows"), editorRows(50, 30)},
        {QStringLiteral("windowRows"), editorRows(40, 80)},
        {QStringLiteral("windowStart"), 40},
        {QStringLiteral("windowEnd"), 120},
        {QStringLiteral("viewportStart"), 50},
        {QStringLiteral("viewportSpan"), 30},
        {QStringLiteral("viewportRow"), 10},
        {QStringLiteral("contentExtent"), 500},
        {QStringLiteral("contentExtentKnown"), true},
        {QStringLiteral("cursorAbsoluteRow"), 52},
        {QStringLiteral("cursorVisualColumn"), 4},
        {QStringLiteral("cursorShape"), QStringLiteral("block")},
        {QStringLiteral("cursorVisible"), true},
        {QStringLiteral("windowGeneration"), 1},
    };
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);

    QQuickItem *cursor = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((cursor = findEditorCursor(fixture.surface)) != nullptr,
                             3000);
    QTRY_VERIFY_WITH_TIMEOUT(cursor->isVisible(), 3000);
    QCOMPARE(cursor->property("windowRow").toInt(), 12);
    QVERIFY(cursor->width() > 2.0);
    QVERIFY(cursor->height() > cursor->width());
    const qreal cursorInViewport = cursor->mapToItem(fixture.list, 0, 0).y();
    QVERIFY(cursorInViewport >= 0);
    QVERIFY(cursorInViewport < fixture.list->height());

    frame.insert(QStringLiteral("cursorVisible"), false);
    frame.insert(QStringLiteral("windowGeneration"), 2);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(!cursor->isVisible(), 3000);

    frame.insert(QStringLiteral("cursorVisible"), true);
    frame.insert(QStringLiteral("cursorShape"), QStringLiteral("underline"));
    frame.insert(QStringLiteral("windowGeneration"), 3);
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE_WITH_TIMEOUT(cursor->width(), 2.0, 3000);
    QVERIFY(cursor->height() > cursor->width());
    QCOMPARE(cursor->property("color").value<QColor>(),
             fixture.window->property("textColor").value<QColor>());
    cursor->setProperty("blinkOn", false);
    auto *grid = fixture.window->findChild<TestGrid *>();
    QVERIFY(grid);
    emit grid->keyboardActivity();
    QTRY_VERIFY_WITH_TIMEOUT(cursor->property("blinkOn").toBool(), 1000);

    frame.insert(QStringLiteral("cursorAbsoluteRow"), 150);
    frame.insert(QStringLiteral("windowGeneration"), 4);
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE_WITH_TIMEOUT(cursor->property("windowRow").toInt(), -1, 3000);
    QVERIFY(!cursor->isVisible());
}

void F4DocumentSurfaceTests::documentCursorBlinkSettles_data()
{
    QTest::addColumn<QVariantMap>("frame");
    QTest::newRow("editor") << editorFrame(0, 60, 0, 1);
    QTest::newRow("terminal") << terminalFrame(0, 60, 0, 1);
}

void F4DocumentSurfaceTests::documentCursorBlinkSettles()
{
    QFETCH(QVariantMap, frame);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(fixture.window->isActive(), 3000);
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);

    QQuickItem *cursor = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((cursor = findEditorCursor(fixture.surface)),
                             3000);
    QTRY_VERIFY_WITH_TIMEOUT(cursor->isVisible(), 3000);
    QVERIFY(cursor->setProperty("blinkInterval", 20));
    QVERIFY(QMetaObject::invokeMethod(cursor, "restartBlink"));
    QTRY_VERIFY_WITH_TIMEOUT(
        cursor->property("blinkTimerRunning").toBool(), 500);
    QTRY_VERIFY_WITH_TIMEOUT(
        !cursor->property("blinkTimerRunning").toBool(), 500);
    QVERIFY(cursor->property("blinkOn").toBool());

    // The render thread can still have a finite tail of already-queued frames
    // after the GUI-thread timer stops. Drain that tail until there has been a
    // real quiet period, then observe longer than either caret interval so a
    // surviving blink loop cannot hide between two short waits.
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
             "document surface never reached frame quiescence");
    settledFrames.clear();
    QTest::qWait(700);
    QCOMPARE(settledFrames.size(), 0);

    auto *grid = fixture.window->findChild<TestGrid *>();
    QVERIFY(grid);
    emit grid->keyboardActivity();
    QTRY_VERIFY_WITH_TIMEOUT(
        cursor->property("blinkTimerRunning").toBool(), 500);

    // A retained document may stay instantiated under another surface. It
    // must settle immediately instead of finishing a hidden blink cycle.
    QVERIFY(fixture.surface->setProperty("interactionActive", false));
    QTRY_VERIFY_WITH_TIMEOUT(
        !cursor->property("blinkTimerRunning").toBool(), 500);
    QVERIFY(cursor->property("blinkOn").toBool());
}

void F4DocumentSurfaceTests::terminalShortOutputHasNoScrollRange()
{
    auto frame = terminalFrame(0, 40, 20, 1, 40, true);
    frame.insert("contentStart", 30);
    auto rows = frame.value("windowRows").toList();
    for (int i = 0; i < 30; ++i) {
        auto row = rows[i].toMap();
        row.insert("text", "");
        rows[i] = row;
    }
    frame.insert("windowRows", rows);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QTest::qWait(100);
    QVERIFY2(!fixture.scrollBar->isVisible(), "short terminal output must not expose blank-grid scrollback");
    const qreal before = fixture.list->property("contentY").toReal();
    fixture.shell.clearActions();
    const QPoint center = fixture.list->mapToScene(QPointF(100, 150)).toPoint();
    sendPixelWheel(fixture.window, center, 100);
    QTest::qWait(250);
    QCOMPARE(fixture.list->property("contentY").toReal(), before);
    QVERIFY(fixture.surface->property("terminalFollowTailIntent").toBool());
    for (const auto &action : fixture.shell.actions)
        QVERIFY(action.value("action").toString() != "terminal.scroll");
    QList<QQuickItem *> pending{fixture.surface};
    int checked = 0;
    while (!pending.isEmpty()) {
        auto *leaf = pending.takeLast();
        pending.append(leaf->childItems());
        if (!leaf->isVisible() || leaf->objectName() != "documentPlainText"
                || leaf->property("text").toString().isEmpty())
            continue;
        const auto origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
        const qreal dpr = fixture.window->devicePixelRatio();
        QVERIFY(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < 0.001);
        QVERIFY(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < 0.001);
        const auto dx = leaf->mapToItem(fixture.window->contentItem(), QPointF(1, 0)) - origin;
        const auto dy = leaf->mapToItem(fixture.window->contentItem(), QPointF(0, 1)) - origin;
        QVERIFY(QLineF(dx, QPointF(1, 0)).length() < 0.001);
        QVERIFY(QLineF(dy, QPointF(0, 1)).length() < 0.001);
        ++checked;
    }
    QCOMPARE(checked, 10);
    QVERIFY(fixture.window->grabWindow().save(".diagnostics/terminal-short-175.png"));
    // A smaller viewport genuinely overflows: the same output must be scrollable.
    fixture.window->resize(720, 200);
    QTRY_VERIFY(fixture.scrollBar->isVisible());
}

void F4DocumentSurfaceTests::terminalPanelBoxStrokesJoinAcrossCells_data()
{
    QTest::addColumn<QStringList>("panel");
    QTest::newRow("light") << QStringList{"  ┌─────┐", "  │ name│", "  ├─────┤", "  │ size│", "  └─────┘"};
    QTest::newRow("heavy") << QStringList{"  ┏━━━━━┓", "  ┃ name┃", "  ┣━━━━━┫", "  ┃ size┃", "  ┗━━━━━┛"};
}

void F4DocumentSurfaceTests::terminalPanelBoxStrokesJoinAcrossCells()
{
    QFETCH(QStringList, panel);
    auto frame = terminalFrame(0, panel.size(), 0, 1, panel.size(), true);
    auto rows = frame.value("windowRows").toList();
    for (int i = 0; i < panel.size(); ++i) {
        auto row = rows[i].toMap();
        row.remove("text");
        row.insert("runs", QVariantList{QVariantMap{{"text", panel[i]},
                        {"foreground", "#00ff00"}, {"background", "#102030"}}});
        rows[i] = row;
    }
    frame.insert("windowRows", rows);
    frame.insert("cursorVisible", false);
    frame.insert("altScreen", true);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QTest::qWait(100);
    auto *content = fixture.window->contentItem();
    const qreal scale = fixture.window->devicePixelRatio();
    const auto whole = [](qreal coordinate) { return qAbs(coordinate - qRound(coordinate)) < .001; };
    QList<QQuickItem *> pending{fixture.surface};
    QList<QQuickItem *> captions;
    QQuickItem *firstRow = nullptr;
    int strokes = 0;
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        if (item->objectName() == "documentRowDelegate"
                && item->property("loaded").toBool()
                && item->property("rowData").toMap().value("visualRow").toInt() == 0)
            firstRow = item;
        if (!item->isVisible())
            continue;
        if (item->objectName() == "terminalBoxStroke") {
            ++strokes;
            QVERIFY(whole(item->width() * scale) && whole(item->height() * scale));
        } else if (item->objectName() == "documentRunText") {
            if (!item->property("text").toString().trimmed().isEmpty())
                captions.append(item);
        } else {
            continue;
        }
        const auto origin = item->mapToItem(content, QPointF());
        QVERIFY2(whole(origin.x() * scale) && whole(origin.y() * scale),
                 qPrintable(QString("%1 physical origin %2,%3")
                     .arg(item->objectName()).arg(origin.x() * scale).arg(origin.y() * scale)));
        QVERIFY(QLineF(item->mapToItem(content, QPointF(1, 0)) - origin, QPointF(1, 0)).length() < .001);
        QVERIFY(QLineF(item->mapToItem(content, QPointF(0, 1)) - origin, QPointF(0, 1)).length() < .001);
    }
    QVERIFY(firstRow);
    QCOMPARE(captions.size(), 2);
    QVERIFY(strokes > 0);
    const QPointF origin = firstRow->mapToItem(content, QPointF()) * scale;
    const qreal cw = fixture.surface->property("terminalCellWidth").toReal() * scale;
    const qreal rh = firstRow->height() * scale;
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    const auto inkAt = [&](int x, int y) {
        const auto color = capture.pixelColor(x, y);
        return color.green() > 160 && color.red() < 70 && color.blue() < 70;
    };
    for (auto *caption : captions) {
        const auto topLeft = caption->mapToItem(content, QPointF()) * scale;
        const auto bottomRight = topLeft + QPointF(caption->width(), caption->height()) * scale;
        int ink = 0;
        for (int y = qRound(topLeft.y()); y < qRound(bottomRight.y()); ++y)
            for (int x = qRound(topLeft.x()); x < qRound(bottomRight.x()); ++x)
                ink += inkAt(x, y);
        QVERIFY2(ink > 10, qPrintable(caption->property("text").toString()));
    }
    // At every scanline between the centers of the corners the side must
    // carry ink. Native glyph bearings and row leading used to leave gaps.
    for (int y = qRound(origin.y() + rh * .75); y < origin.y() + rh * 4.25; ++y) {
        bool ink = false;
        for (int x = qRound(origin.x() + cw * 2); x < qRound(origin.x() + cw * 3); ++x)
            ink |= inkAt(x, y);
        QVERIFY2(ink, qPrintable(QString("Missing vertical border at physical y=%1, x=%2..%3")
                        .arg(y).arg(origin.x() + cw * 2).arg(origin.x() + cw * 3)));
    }
    for (int row : {0, 2, 4}) {
        for (int x = qRound(origin.x() + cw * 2.75); x < origin.x() + cw * 8.25; ++x) {
            bool ink = false;
            for (int y = qRound(origin.y() + rh * row); y < qRound(origin.y() + rh * (row + 1)); ++y)
                ink |= inkAt(x, y);
            QVERIFY2(ink, qPrintable(QString("Missing horizontal border at physical x=%1 in row %2")
                                .arg(x).arg(row)));
        }
    }
}

void F4DocumentSurfaceTests::terminalZoomChangesFontAndPtyViewport()
{
    auto frame = terminalFrame(0, 40, 0, 1, 40);
    frame.insert("altScreen", true);
    frame.insert("mouseTrackingMode", 1000);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("inputPresentationActive").toBool());
    QTRY_VERIFY(fixture.surface->property("reportedViewportColumns").toInt() > 0);
    auto *probe = fixture.surface->findChild<QQuickItem *>("documentCellProbe");
    QVERIFY(probe);
    const auto fontSize = [&] { return probe->property("font").value<QFont>().pixelSize(); };
    const int base = fontSize();
    const int columns = fixture.surface->property("reportedViewportColumns").toInt();
    const int rows = fixture.surface->property("reportedViewportRows").toInt();
#ifdef Q_OS_MACOS
    const auto ctrl = Qt::MetaModifier;
#else
    const auto ctrl = Qt::ControlModifier;
#endif
    const auto chord = ctrl | Qt::ShiftModifier;
    QTest::keyClick(fixture.window, Qt::Key_Plus, chord);
    QCOMPARE(fontSize(), base + 1);
    QTest::keyClick(fixture.window, Qt::Key_Equal, chord);
    QCOMPARE(fontSize(), base + 2);
    QTest::keyClick(fixture.window, Qt::Key_Minus, chord | Qt::KeypadModifier);
    QCOMPARE(fontSize(), base + 1);
    QTest::keyClick(fixture.window, Qt::Key_Underscore, chord);
    QCOMPARE(fontSize(), base);
    QTest::keyClick(fixture.window, Qt::Key_Plus, ctrl | Qt::KeypadModifier);
    QTest::keyClick(fixture.window, Qt::Key_Minus, ctrl | Qt::AltModifier);
    QCOMPARE(fontSize(), base);
    auto *fonts = fixture.window->property("typography").value<QObject *>();
    QVERIFY(fonts);
    const auto originalMonoSize = fonts->property("monoSize");
    const int configured = base + 4;
    QVERIFY(fonts->setProperty("monoSize", configured));
    QTest::keyClick(fixture.window, Qt::Key_Plus, chord);
    QTest::keyClick(fixture.window, Qt::Key_Plus, chord);
    QCOMPARE(fontSize(), configured + 2);
    QTest::keyClick(fixture.window, Qt::Key_0, ctrl);
    QCOMPARE(fontSize(), configured + 2);
    QTest::keyClick(fixture.window, Qt::Key_0, chord);
    QCOMPARE(fontSize(), configured);
    QCOMPARE(fonts->property("monoSize").toInt(), configured);
    QVERIFY(fonts->setProperty("monoSize", originalMonoSize));
    QCOMPARE(fontSize(), base);
    const QPoint point = fixture.list->mapToScene({40, 40}).toPoint();
    const auto wheel = [&](int angle, int pixels, Qt::KeyboardModifiers mods) {
        QWheelEvent event(point, fixture.window->mapToGlobal(point), {0, pixels}, {0, angle},
                          Qt::NoButton, mods, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(fixture.window, &event);
    };
    fixture.shell.clearActions();
    wheel(60, 0, ctrl);
    QCOMPARE(fontSize(), base);
    QTest::keyClick(fixture.window, Qt::Key_0, chord);
    wheel(60, 0, ctrl);
    QCOMPARE(fontSize(), base);
    wheel(60, 0, ctrl);
    wheel(240, 0, ctrl);
    QCOMPARE(fontSize(), base + 3);
    QTRY_VERIFY(fixture.surface->property("reportedViewportColumns").toInt() < columns);
    QTRY_VERIFY(fixture.surface->property("reportedViewportRows").toInt() < rows);
    QCOMPARE(fixture.window->property("guiMonospaceFontPixelSize").toInt(), base);
    for (const auto &action : fixture.shell.actions)
        QVERIFY(action.value("action") != "terminal.pointer");
    wheel(-120, 0, Qt::NoModifier);
    QCOMPARE(fontSize(), base + 3);
    QCOMPARE(fixture.shell.actions.last().value("action").toString(), "terminal.pointer");
    QCOMPARE(fixture.shell.actions.last().value("direction").toInt(), -1);

    frame.insert("mouseTrackingMode", 0);
    frame.insert("altScreen", false);
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE(fixture.surface->property("terminalMouseMode").toInt(), 0);
    wheel(0, -qCeil(fixture.surface->property("rowHeight").toReal()), ctrl);
    QCOMPARE(fontSize(), base + 2);
    QVERIFY(QTest::qWaitForWindowExposed(fixture.window));
    QVERIFY(!fixture.window->grabWindow().isNull());
    int leaves = 0;
    QList<QQuickItem *> pending{fixture.surface};
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        if (!item->isVisible() || (item->objectName() != "documentRunText"
                && item->objectName() != "documentPlainText") || item->property("text").toString().isEmpty())
            continue;
        const auto origin = item->mapToScene({});
        const auto physical = origin * fixture.window->devicePixelRatio();
        QVERIFY(qAbs(physical.x() - qRound(physical.x())) < .001);
        QVERIFY(qAbs(physical.y() - qRound(physical.y())) < .001);
        QCOMPARE(item->mapToScene({1, 0}) - origin, QPointF(1, 0));
        QCOMPARE(item->mapToScene({0, 1}) - origin, QPointF(0, 1));
        QCOMPARE(item->property("font").value<QFont>().pixelSize(), base + 2);
        ++leaves;
    }
    QVERIFY(leaves > 0);
}

void F4DocumentSurfaceTests::nativeTerminalZoomShortcutTracksActiveWindow()
{
    TestTerminalZoomShortcut shortcut;
    auto scene = documentScene(terminalFrame(0, 40, 0, 1, 40));
    DocumentFixture fixture(scene, 600, &shortcut);
    QVERIFY(fixture.ready());
    QTRY_COMPARE(shortcut.targetWindow, static_cast<QWindow *>(fixture.window));
    auto *probe = fixture.surface->findChild<QQuickItem *>("documentCellProbe");
    auto *fonts = fixture.window->property("typography").value<QObject *>();
    QVERIFY(probe && fonts);
    const auto fontSize = [&] { return probe->property("font").value<QFont>().pixelSize(); };
    const int base = fontSize();
    QVERIFY(fonts->setProperty("terminalZoomOffset", 3));
    QCOMPARE(fontSize(), base + 3);
    emit shortcut.activated();
    QCOMPARE(fontSize(), base);

    QWindow other;
    other.show();
    other.requestActivate();
    QTRY_VERIFY(other.isActive());
    QTRY_VERIFY(!shortcut.targetWindow);
    fixture.window->requestActivate();
    QTRY_COMPARE(shortcut.targetWindow, static_cast<QWindow *>(fixture.window));

    auto shell = scene.value("shell").toMap();
    shell.insert("terminalActive", false);
    shell.insert("showLeftPanel", true);
    shell.insert("showRightPanel", true);
    scene.insert("shell", shell);
    fixture.shell.setScene(scene);
    QTRY_VERIFY(!shortcut.targetWindow);
}

void F4DocumentSurfaceTests::windowsNativeCtrlShiftZeroResetsTerminalZoom()
{
#ifdef Q_OS_WIN
    if (QGuiApplication::platformName() != "windows")
        QSKIP("Requires the Windows desktop QPA plugin");
    WindowsTerminalZoomShortcut shortcut;
    DocumentFixture fixture(documentScene(terminalFrame(0, 40, 0, 1, 40)), 600, &shortcut);
    QVERIFY(fixture.ready());
    const auto hwnd = reinterpret_cast<HWND>(fixture.window->winId());
    fixture.window->raise();
    fixture.window->requestActivate();
    QTRY_VERIFY(GetForegroundWindow() == hwnd && shortcut.targetWindow() == fixture.window);
    QSignalSpy activations(&shortcut, &WindowsTerminalZoomShortcut::activated);
    auto *fonts = fixture.window->property("typography").value<QObject *>();
    QVERIFY(fonts);
    const int base = fonts->property("terminalFontPixelSize").toInt();
    QVERIFY(fonts->setProperty("terminalZoomOffset", 2));
    QCOMPARE(fonts->property("terminalFontPixelSize").toInt(), base + 2);

    // Wait for the ordinary Ctrl+0 to actually reach Qt before checking that
    // it left the zoom alone. The reserved chord takes the WM_HOTKEY path.
    struct ZeroRelease final : QObject {
        bool seen = false;
        bool eventFilter(QObject *, QEvent *event) override {
            if (event->type() == QEvent::KeyRelease && static_cast<QKeyEvent *>(event)->nativeVirtualKey() == '0')
                seen = true;
            return false;
        }
    } zero;
    fixture.window->installEventFilter(&zero);
    const auto key = [](WORD vk, DWORD flags = 0) {
        INPUT event{};
        event.type = INPUT_KEYBOARD;
        event.ki.wVk = vk;
        event.ki.dwFlags = flags;
        return event;
    };
    const auto send = [&](auto &events) {
        for (const int modifier : {VK_CONTROL, VK_SHIFT, VK_MENU, VK_LWIN, VK_RWIN})
            QTRY_VERIFY_WITH_TIMEOUT(!(GetAsyncKeyState(modifier) & 0x8000), 1000);
        QVERIFY2(GetForegroundWindow() == hwnd, "Test window lost foreground before SendInput");
        const auto count = UINT(std::size(events));
        QCOMPARE(SendInput(count, events, sizeof(INPUT)), count);
    };
    INPUT ordinary[] = {key(VK_LCONTROL), key('0'), key('0', KEYEVENTF_KEYUP), key(VK_LCONTROL, KEYEVENTF_KEYUP)};
    send(ordinary);
    QTRY_VERIFY(zero.seen);
    QCOMPARE(activations.count(), 0);
    QCOMPARE(fonts->property("terminalFontPixelSize").toInt(), base + 2);
    INPUT reset[] = {key(VK_LCONTROL), key(VK_LSHIFT), key('0'), key('0', KEYEVENTF_KEYUP),
                     key(VK_LSHIFT, KEYEVENTF_KEYUP), key(VK_LCONTROL, KEYEVENTF_KEYUP)};
    send(reset);
    QTRY_COMPARE(activations.count(), 1);
    QCOMPARE(fonts->property("terminalFontPixelSize").toInt(), base);
#else
    QSKIP("Requires Windows native hotkeys");
#endif
}

void F4DocumentSurfaceTests::primaryTerminalZoomWithCommandEditorFocus_data()
{
    QTest::addColumn<bool>("styledPrompt");
    QTest::newRow("plain prompt") << false;
    QTest::newRow("styled prompt") << true;
}

void F4DocumentSurfaceTests::primaryTerminalZoomWithCommandEditorFocus()
{
    QFETCH(bool, styledPrompt);
    auto scene = documentScene(terminalFrame(0, 40, 0, 1, 40));
    auto shell = scene.value("shell").toMap();
    const QString text = "echo " + QString(105, 'M');
    QVariantMap command{{"visible", true}, {"ownsNavigation", true}, {"focused", true},
        {"multiline", true}, {"text", text}, {"cursorPosition", text.size()}, {"prompt", "remote $ "}};
    if (styledPrompt)
        command.insert("promptRuns", QVariantList{QVariantMap{{"text", "remote "}, {"foreground", "#00ff88"}},
                                                   QVariantMap{{"text", "$ "}, {"foreground", "#ff9933"}}});
    shell.insert("commandLine", command);
    scene.insert("shell", shell);
    DocumentFixture fixture(scene);
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("inputPresentationActive").toBool());
    auto *input = fixture.window->findChild<QQuickItem *>("commandLineInput");
    auto *probe = fixture.surface->findChild<QQuickItem *>("documentCellProbe");
    auto *bar = fixture.window->findChild<QQuickItem *>("commandLineView");
    auto *prompt = fixture.window->findChild<QQuickItem *>("commandLinePrompt");
    QVERIFY(input && probe && bar && prompt);
    QTRY_VERIFY(input->isVisible());
    input->forceActiveFocus();
    QTRY_COMPARE(fixture.window->activeFocusItem(), input);
    const auto fontSize = [&] { return probe->property("font").value<QFont>().pixelSize(); };
    const int base = fontSize();
    const auto baseRow = bar->property("rowHeight").toReal();
#ifdef Q_OS_MACOS
    const auto ctrl = Qt::MetaModifier;
#else
    const auto ctrl = Qt::ControlModifier;
#endif
    const auto chord = ctrl | Qt::ShiftModifier;
    QTest::keyClick(fixture.window, Qt::Key_Plus, chord);
    QCOMPARE(fontSize(), base + 1);
    QCOMPARE(input->property("font").value<QFont>().pixelSize(), base + 1);
    QTest::keyClick(fixture.window, Qt::Key_Minus, chord);
    QCOMPARE(fontSize(), base);
    QCOMPARE(fixture.window->activeFocusItem(), input);
    QCOMPARE(input->property("text").toString(), text);

    auto *fonts = fixture.window->property("typography").value<QObject *>();
    QVERIFY(fonts);
    const auto originalMonoSize = fonts->property("monoSize");
    const int configured = base + 4;
    QVERIFY(fonts->setProperty("monoSize", configured));
    QTest::keyClick(fixture.window, Qt::Key_Minus, chord);
    QTest::keyClick(fixture.window, Qt::Key_Minus, chord);
    QCOMPARE(input->property("font").value<QFont>().pixelSize(), configured - 2);
    QTest::keyClick(fixture.window, Qt::Key_0, styledPrompt ? chord | Qt::KeypadModifier : chord);
    QCOMPARE(fontSize(), configured);
    QCOMPARE(input->property("font").value<QFont>().pixelSize(), configured);
    QCOMPARE(input->property("text").toString(), text);
    QCOMPARE(fixture.window->activeFocusItem(), input);
    QCOMPARE(fonts->property("monoSize").toInt(), configured);
    QVERIFY(fonts->setProperty("monoSize", originalMonoSize));
    QCOMPARE(fontSize(), base);

    const auto wheel = [&](QQuickItem *item, int delta, Qt::KeyboardModifiers mods) {
        const auto point = item->mapToScene({3, 5}).toPoint();
        QWheelEvent event(point, fixture.window->mapToGlobal(point), {}, {0, delta},
                          Qt::NoButton, mods, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(fixture.window, &event);
    };
    wheel(prompt, 120, ctrl);
    QCOMPARE(fontSize(), base + 1);
    wheel(input, 240, ctrl);
    QCOMPARE(fontSize(), base + 3);
    QTRY_VERIFY(bar->property("rowHeight").toReal() > baseRow);
    QTRY_VERIFY(input->property("lineCount").toInt() > 1);
    QTest::qWait(35);
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    const qreal dpr = fixture.window->devicePixelRatio();
    QSet<QString> checked;
    QList<QQuickItem *> pending{bar};
    while (!pending.isEmpty()) {
        auto *leaf = pending.takeLast();
        pending.append(leaf->childItems());
        const auto name = leaf->objectName();
        if (!leaf->isVisible() || !(leaf == input || name.startsWith("commandLinePromptRun")
                || name == "commandLinePromptFallback" || name.startsWith("commandLineWrapMarker")))
            continue;
        const auto origin = leaf->mapToScene({});
        const auto physical = origin * dpr;
        QVERIFY2(qAbs(physical.x() - qRound(physical.x())) < .001 && qAbs(physical.y() - qRound(physical.y())) < .001,
                 qPrintable(QString("%1 physical origin %2,%3").arg(name).arg(physical.x()).arg(physical.y())));
        QCOMPARE(leaf->mapToScene({1, 0}) - origin, QPointF(1, 0));
        QCOMPARE(leaf->mapToScene({0, 1}) - origin, QPointF(0, 1));
        QCOMPARE(leaf->property("font").value<QFont>().pixelSize(), base + 3);
        const auto bounds = QRectF(physical, QSizeF(leaf->width(), leaf->height()) * dpr)
                                .toAlignedRect().intersected(capture.rect());
        const auto ink = leaf->property("color").value<QColor>();
        bool hasInk = false;
        for (int y = bounds.top(); y <= bounds.bottom() && !hasInk; ++y) {
            for (int x = bounds.left(); x <= bounds.right() && !hasInk; ++x) {
                const auto color = capture.pixelColor(x, y);
                hasInk = std::max({qAbs(color.red() - ink.red()), qAbs(color.green() - ink.green()),
                                   qAbs(color.blue() - ink.blue())}) < 60;
            }
        }
        QVERIFY2(hasInk, qPrintable("Missing rendered text in " + name));
        checked.insert(name);
    }
    QVERIFY(checked.contains("commandLineInput"));
    QVERIFY(checked.contains("commandLineWrapMarker0"));
    QVERIFY(checked.contains(styledPrompt ? "commandLinePromptRun0" : "commandLinePromptFallback"));
    if (styledPrompt)
        QVERIFY(checked.contains("commandLinePromptRun1"));
    shell.insert("terminalActive", false);
    shell.insert("showLeftPanel", true);
    shell.insert("showRightPanel", true);
    scene.insert("shell", shell);
    fixture.shell.setScene(scene);
    QTRY_COMPARE(input->property("font").value<QFont>().pixelSize(), base);
    QCOMPARE(bar->property("rowHeight").toReal(), baseRow);
    wheel(input, 120, ctrl);
    QCOMPARE(fontSize(), base + 3);
}

void F4DocumentSurfaceTests::terminalForwardsTrackedPointerCells()
{
    auto frame = terminalFrame(0, 20, 0, 1, 20);
    frame.insert("altScreen", true);
    frame.insert("selectionEnabled", false);
    frame.insert("mouseTrackingMode", 1000);
    frame.insert("columns", 100);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QTRY_VERIFY(fixture.surface->property("inputPresentationActive").toBool());
    QQuickItem *row = nullptr;
    QList<QQuickItem *> pending{fixture.surface};
    while (!pending.isEmpty() && !row) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        if (item->objectName() == "documentRowDelegate" && item->property("loaded").toBool()
                && item->property("rowData").toMap().value("visualRow").toInt() == 5)
            row = item;
    }
    QVERIFY(row);
    const qreal cellWidth = fixture.surface->property("terminalCellWidth").toReal();
    const auto atColumn = [&](qreal column) {
        return row->mapToScene(QPointF(column * cellWidth, row->height() / 2)).toPoint();
    };
    // The independently negotiated PTY can be wider than the vtui screen.
    // These clicks must go to its local columns beyond the host's 90 cells.
    const int firstColumn = fixture.shell.initialCols() + 2;
    const int nextColumn = firstColumn + 3;
    fixture.window->resize(qMax(720, qCeil((nextColumn + 3) * cellWidth)), 600);
    QTRY_VERIFY(fixture.list->width() > (nextColumn + 1) * cellWidth);
    const QPoint first = atColumn(firstColumn + .5);
    const QPoint next = atColumn(nextColumn + .5);
    const auto pointerEvents = [&] {
        QList<QVariantMap> events;
        for (const auto &event : fixture.shell.actions)
            if (event.value("action") == "terminal.pointer")
                events.append(event);
        return events;
    };
    const auto expected = [&](const QString &phase, int column, int button, int direction = 0) {
        QVariantMap intent{{"action", "terminal.pointer"}, {"target", frame.value("id")},
                           {"phase", phase}, {"column", column}, {"row", 5},
                           {"button", button}, {"mods", 0}};
        if (phase == "wheel")
            intent.insert("direction", direction);
        return intent;
    };
    fixture.shell.clearActions();
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, first);
    QTest::mouseMove(fixture.window, next);
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, next);
    QCOMPARE(pointerEvents(), (QList<QVariantMap>{expected("press", firstColumn, Qt::LeftButton),
                                                 expected("release", nextColumn, Qt::LeftButton)}));
    for (int delta : {60, 60, -120}) {
        QWheelEvent event(first, fixture.window->mapToGlobal(first), {}, QPoint(0, delta),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(fixture.window, &event);
    }
    QCOMPARE(pointerEvents().mid(2), (QList<QVariantMap>{expected("wheel", firstColumn, 0, 1),
                                                        expected("wheel", firstColumn, 0, -1)}));
    frame.insert("mouseTrackingMode", 1002);
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE(fixture.surface->property("terminalMouseMode").toInt(), 1002);
    fixture.shell.clearActions();
    QTest::mousePress(fixture.window, Qt::RightButton, Qt::NoModifier, first);
    QTest::mouseMove(fixture.window, next, 10);
    QTest::mouseMove(fixture.window, atColumn(nextColumn + .6), 10);
    QTest::mouseRelease(fixture.window, Qt::RightButton, Qt::NoModifier, next);
    QCOMPARE(pointerEvents(), (QList<QVariantMap>{expected("press", firstColumn, Qt::RightButton),
        expected("move", nextColumn, Qt::RightButton), expected("release", nextColumn, Qt::RightButton)}));
    frame.insert("mouseTrackingMode", 1003);
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE(fixture.surface->property("terminalMouseMode").toInt(), 1003);
    fixture.shell.clearActions();
    QTest::mouseMove(fixture.window, first, 10);
    QTRY_VERIFY(!pointerEvents().isEmpty());
    QCOMPARE(pointerEvents().last(), expected("move", firstColumn, Qt::NoButton));
    frame.insert("mouseTrackingMode", 0);
    fixture.shell.setScene(documentScene(frame));
    QTRY_COMPARE(fixture.surface->property("terminalMouseMode").toInt(), 0);
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, first);
    QVERIFY(pointerEvents().isEmpty());
}

void F4DocumentSurfaceTests::terminalSelectionRepaintRetainsRunItems()
{
    auto shellFor = [](int selection) {
        auto frame = terminalFrame(0, 68, 0, 1, 68);
        frame.insert("altScreen", true);
        frame.insert("columns", 274);
        frame.insert("windowContentKey", QString::number(selection));
        auto rows = frame.value("windowRows").toList();
        const auto run = [](QString text, QString fg, QString bg) {
            return QVariantMap{{"text", text}, {"foreground", fg}, {"background", bg}};
        };
        for (int i = 0; i < rows.size(); ++i) {
            const QString name = QString("entry-%1").arg(i);
            const auto normal = run(name, "#f0f0f0", "#102080");
            auto row = rows[i].toMap();
            row.remove("text");
            row.insert("contentKey", QString("%1/%2").arg(i).arg(i == selection));
            QVariantList spans{run("│", "#a0a0a0", "#102080")};
            if (i == selection)
                spans << run(name + "   12K", "#000000", "#00aaaa");
            else
                spans << normal << run("   12K", "#ffcc00", "#102080");
            spans << run("│ directory │", "#a0a0a0", "#102080");
            row.insert("runs", spans);
            rows[i] = row;
        }
        frame.insert("windowRows", rows);
        return documentScene(frame).value("shell").toMap();
    };
    const QVariantMap frames[] = {shellFor(5), shellFor(6)};
    auto scene = documentScene(frames[0].value("terminal").toMap());
    DocumentFixture fixture(scene);
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QQuickItem *selectedRow = nullptr;
    QList<QQuickItem *> pending{fixture.surface};
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        if (item->objectName() == "documentRowDelegate"
                && item->property("rowData").toMap().value("visualRow").toInt() == 5)
            selectedRow = item;
    }
    QVERIFY(selectedRow);
    const auto publish = [&](int iteration) {
        fixture.shell.surfaceRegistry()->applyShell(frames[iteration % 2], iteration + 2);
        QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    };
    publish(1);
    publish(2);
    const auto paintedItems = [&](const QString &name) {
        QList<QPointer<QQuickItem>> result;
        QList<QQuickItem *> pending{selectedRow};
        while (!pending.isEmpty()) {
            auto *item = pending.takeLast();
            pending.append(item->childItems());
            if (item->objectName() == name && item->isVisible())
                result.append(item);
        }
        return result;
    };
    const auto labels = paintedItems("documentRunText");
    QVERIFY(!labels.isEmpty());
    const auto strokes = paintedItems("terminalBoxStroke");
    QVERIFY(!strokes.isEmpty());
    const int writes = fixture.surface->property("poolSlotWriteCount").toInt();
    QList<qint64> times;
    for (int i = 3; i <= 42; ++i) {
        QElapsedTimer clock;
        clock.start();
        publish(i);
        times.append(clock.nsecsElapsed());
    }
    std::sort(times.begin(), times.end());
    qInfo() << "two-row terminal repaint (us) p50" << times[20] / 1000 << "p95" << times[38] / 1000;
    QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt() - writes, 80);
    QCOMPARE(paintedItems("documentRunText"), labels);
    QCOMPARE(paintedItems("terminalBoxStroke"), strokes);
    const auto background = [&] {
        QTest::qWait(30);
        const qreal cell = fixture.surface->property("terminalCellWidth").toReal();
        const auto point = selectedRow->mapToItem(fixture.window->contentItem(), QPointF(3 * cell, 1));
        return fixture.window->grabWindow().pixelColor((point * fixture.window->devicePixelRatio()).toPoint());
    };
    QCOMPARE(background(), QColor("#00aaaa"));
    publish(43);
    QCOMPARE(background(), QColor("#102080"));
}

void F4DocumentSurfaceTests::terminalLiveStyledRowsUpdateInPlace()
{
    auto frame = terminalFrame(970, 60, 1000, 1, 1030, true);
    auto publishRows = [&](const QString &text, const QString &color) {
        auto rows = frame.value("windowRows").toList();
        for (int i = 0; i < rows.size(); ++i) {
            auto row = rows[i].toMap();
            row.remove("text");
            row.insert("runs", QVariantList{
                QVariantMap{{"text", text}, {"foreground", color}, {"bold", true}},
                QVariantMap{{"text", " worker 01"}, {"foreground", "#00ffff"}}});
            rows[i] = row;
        }
        frame.insert("windowRows", rows);
    };
    publishRows("Moving 10%", "#ff0000");
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto matchingLeaves = [&](const QString &text, const QColor &color, const QColor &background = {}) {
        int matches = 0;
        QList<QQuickItem *> pending{fixture.surface};
        while (!pending.isEmpty()) {
            auto *leaf = pending.takeLast();
            pending.append(leaf->childItems());
            if (leaf->objectName() == "documentRunText" && leaf->isVisible()
                    && leaf->property("text").toString() == text
                    && leaf->property("color").value<QColor>() == color
                    && (!background.isValid() || leaf->parentItem()->property("color").value<QColor>() == background))
                ++matches;
        }
        return matches;
    };
    QTRY_VERIFY_WITH_TIMEOUT(matchingLeaves("Moving 10%", QColor("#ff0000")) > 0, 1500);
    const int initialWrites = fixture.surface->property("poolSlotWriteCount").toInt();
    publishRows("Moving 75%", "#00ff00");
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(matchingLeaves("Moving 75%", QColor("#00ff00")) > 0, 1500);
    QCOMPARE(matchingLeaves("Moving 10%", QColor("#ff0000")), 0);
    publishRows("Moving 75%", "#ffff00");
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(matchingLeaves("Moving 75%", QColor("#ffff00")) > 0, 1500);
    // Repainting a bounded window must not grow the row pool with history.
    QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt() - initialWrites, 120);
    fixture.shell.setScene(documentScene(frame));
    QTest::qWait(30);
    QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt() - initialWrites, 120);
    QTRY_VERIFY(matchingLeaves(" worker 01", QColor("#00ffff")) > 0);
    // Palette-only changes recolor existing delegates without loading history.
    auto indexedRows = frame.value("windowRows").toList();
    for (auto &value : indexedRows) {
        auto row = value.toMap();
        auto runs = row.value("runs").toList();
        auto run = runs[0].toMap();
        run.insert("foregroundPaletteIndex", 9); // SGR 91, bright red
        run.insert("backgroundPaletteIndex", 4); // SGR 44, blue
        runs[0] = run; row.insert("runs", runs); value = row;
    }
    frame.insert("windowRows", indexedRows);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY(matchingLeaves("Moving 75%", QColor("#ff8c00"), QColor("#212421")) > 0);
    auto *palette = fixture.window->property("terminalPalette").value<QObject *>();
    QVERIFY(palette);
    const int beforePalette = fixture.surface->property("poolSlotWriteCount").toInt();
    palette->setProperty("colors", palette->property("classic"));
    QTRY_VERIFY(matchingLeaves("Moving 75%", QColor("#ff5555"), QColor("#0000aa")) > 0);
    const QStringList ansiColors{
        "#000000", "#aa0000", "#00aa00", "#aa5500", "#0000aa", "#aa00aa", "#00aaaa", "#aaaaaa",
        "#555555", "#ff5555", "#55ff55", "#ffff55", "#5555ff", "#ff55ff", "#55ffff", "#ffffff"};
    for (int index = 0; index < ansiColors.size(); ++index) {
        const QVariant run = QVariantMap{{"foregroundPaletteIndex", index}, {"backgroundPaletteIndex", 15 - index}};
        for (const bool foreground : {false, true}) {
            QVariant resolved;
            QVERIFY(QMetaObject::invokeMethod(palette, "resolve", Q_RETURN_ARG(QVariant, resolved),
                    Q_ARG(QVariant, run), Q_ARG(QVariant, foreground), Q_ARG(QVariant, "#123456")));
            QCOMPARE(resolved.toString(), ansiColors[foreground ? index : 15 - index]);
        }
    }
    palette->setProperty("enabled", false);
    QTRY_VERIFY(matchingLeaves("Moving 75%", QColor("#ffff00")) > 0);
    palette->setProperty("enabled", true);
    QTRY_VERIFY(matchingLeaves("Moving 75%", QColor("#ff5555")) > 0);
    QCOMPARE(fixture.surface->property("poolSlotWriteCount").toInt(), beforePalette);
    QTRY_VERIFY(matchingLeaves(" worker 01", QColor("#00ffff")) > 0);
    auto *probe = fixture.surface->findChild<QQuickItem *>("documentCellProbe");
    QVERIFY(probe);
    const qreal paintedAdvance = probe->property("implicitWidth").toReal() / 64;
    const qreal runAdvance = fixture.surface->property("terminalCellWidth").toReal();
    QVERIFY2(qAbs(paintedAdvance - runAdvance) < 0.05,
             qPrintable(QString("Terminal run advance %1 differs from painted glyph %2")
                        .arg(runAdvance).arg(paintedAdvance)));
    const qreal dpr = fixture.window->devicePixelRatio();
    QList<QQuickItem *> pending{fixture.surface};
    int checked = 0;
    while (!pending.isEmpty()) {
        auto *leaf = pending.takeLast();
        pending.append(leaf->childItems());
        if (leaf->objectName() != "documentRunText" || !leaf->isVisible())
            continue;
        const auto origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
        QVERIFY2(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < 0.001,
                 qPrintable(QString("text physical X=%1").arg(origin.x() * dpr)));
        QVERIFY2(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < 0.001,
                 qPrintable(QString("text physical Y=%1").arg(origin.y() * dpr)));
        const auto dx = leaf->mapToItem(fixture.window->contentItem(), QPointF(1, 0)) - origin;
        const auto dy = leaf->mapToItem(fixture.window->contentItem(), QPointF(0, 1)) - origin;
        QVERIFY(QLineF(dx, QPointF(1, 0)).length() < 0.001);
        QVERIFY(QLineF(dy, QPointF(0, 1)).length() < 0.001);
        ++checked;
    }
    QVERIFY(checked > 2);
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    QVERIFY(capture.save(".diagnostics/terminal-live-styled-175.png"));
}

void F4DocumentSurfaceTests::terminalAlternateScreenUsesVisibleGrid()
{
    auto screen = [](int rows, int firstVisible) {
        auto frame = terminalFrame(0, rows, firstVisible, 1, rows, true);
        frame.insert("altScreen", true);
        frame.insert("cursorVisible", false);
        auto cells = frame.value("windowRows").toList();
        for (int i = 0; i < rows; ++i) {
            auto row = cells[i].toMap();
            row.remove("text");
            row.insert("runs", QVariantList{QVariantMap{
                {"text", i == 0 ? QStringLiteral("Left File Command Options Right")
                                : QStringLiteral("terminal row %1").arg(i)},
                {"foreground", i == 0 ? "#00ff00" : "#ff00ff"}}});
            cells[i] = row;
        }
        frame.insert("windowRows", cells);
        return documentScene(frame);
    };
    // The first host frame can still carry the previous, taller PTY.
    DocumentFixture fixture(screen(45, 3));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QTRY_VERIFY2(qAbs(topExtent(fixture.surface, fixture.list)) < 0.001,
                 qPrintable(QString("top alternate-screen row %1")
                                .arg(topExtent(fixture.surface, fixture.list))));
    const qreal stride = fixture.surface->property("rowHeight").toReal();
    const qreal advance = fixture.surface->property("terminalCellWidth").toReal();
    const int rows = qFloor((fixture.list->height() + 0.001) / stride);
    const int columns = qFloor(fixture.list->width() / advance);
    QVERIFY(fixture.window->screen());
    const int refreshHz = qRound(fixture.window->screen()->refreshRate());
    QTRY_VERIFY(std::any_of(fixture.shell.actions.cbegin(), fixture.shell.actions.cend(),
        [&](const QVariantMap &action) {
            return action.value("action") == "terminal.viewport"
                && action.value("rows").toInt() == rows
                && action.value("columns").toInt() == columns
                && (refreshHz >= 24 && refreshHz <= 1000
                    ? action.value("refreshHz").toInt() == refreshHz
                    : !action.contains("refreshHz"));
        }));
    fixture.shell.setScene(screen(rows, 0));
    QTRY_COMPARE(fixture.surface->property("displayedRows").toList().size(), rows);
    const qreal dpr = fixture.window->devicePixelRatio();
    const auto viewport = fixture.list->mapToScene(QPointF());
    const auto capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    const int first = qRound(viewport.y() * dpr);
    const int last = qRound((viewport.y() + (rows - 1) * stride) * dpr);
    const auto hasInk = [&](int top, bool menu) {
        for (int y = top; y < top + qFloor(stride * dpr); ++y) {
            for (int x = qRound(viewport.x() * dpr); x < qRound((viewport.x() + 100) * dpr); ++x) {
                const auto color = capture.pixelColor(x, y);
                if (menu ? (color.green() > 150 && color.red() < 80)
                         : (color.red() > 150 && color.blue() > 150 && color.green() < 80))
                    return true;
            }
        }
        return false;
    };
    QVERIFY2(hasInk(first, true), "missing menu at top of terminal capture");
    QVERIFY2(hasInk(last, false), "missing final terminal row in capture");
    QList<QQuickItem *> pending{fixture.list};
    int textLeaves = 0;
    while (!pending.isEmpty()) {
        auto *leaf = pending.takeLast();
        pending.append(leaf->childItems());
        if (leaf->objectName() != "documentRunText" || !leaf->isVisible())
            continue;
        ++textLeaves;
        const auto origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
        const auto physical = origin * dpr;
        QVERIFY2(QLineF(physical, physical.toPoint()).length() < 0.001,
                 qPrintable(QString("terminal text at %1,%2 px").arg(physical.x()).arg(physical.y())));
        QVERIFY(QLineF(leaf->mapToScene(QPointF(1, 0)) - origin, QPointF(1, 0)).length() < 0.001);
        QVERIFY(QLineF(leaf->mapToScene(QPointF(0, 1)) - origin, QPointF(0, 1)).length() < 0.001);
    }
    QVERIFY(textLeaves >= rows);
}

void F4DocumentSurfaceTests::terminalScrollbackUsesBoundedWindowAndNativeViewport()
{
    DocumentFixture fixture(documentScene(
        terminalFrame(970, 90, 1000, 7)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    QTRY_COMPARE_WITH_TIMEOUT(
        fixture.surface->property("displayedRows").toList().size(), 90, 3000);
    QVERIFY(fixture.surface->property("terminalSurface").toBool());
    QVERIFY(fixture.surface->property("hasWindowProtocol").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(fixture.scrollBar->isVisible(), 3000);

    QVariantMap viewportAction;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
            if (action.value(QStringLiteral("action")).toString()
                == QStringLiteral("terminal.viewport")) {
                viewportAction = action;
            }
        }
        return viewportAction.value(QStringLiteral("rows")).toInt() > 0;
    }(), 3000);
    QCOMPARE(viewportAction.value(QStringLiteral("target")).toString(),
             QStringLiteral("terminal-window-test"));
    QVERIFY(!viewportAction.contains(QStringLiteral("refreshHz")));

    fixture.shell.clearActions();
    const QPoint wheelPoint = fixture.list->mapToScene(
        QPointF(180, fixture.list->height() / 2)).toPoint();
    sendPixelWheel(fixture.window, wheelPoint, 120);
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
            if (action.value(QStringLiteral("action")).toString()
                == QStringLiteral("terminal.scroll")) {
                return action.value(QStringLiteral("visualRow")).toInt()
                       < 1000
                    && !action.value(QStringLiteral("followTail")).toBool()
                    && action.value(QStringLiteral("generation")).toInt() == 8;
            }
        }
        return false;
    }(), 3000);
}

void F4DocumentSurfaceTests::terminalFractionalRestDoesNotRequestCurrentRow()
{
    QVariantMap frame = terminalFrame(0, 40, 2, 7, 40, true);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);

    // A fractional contentY is a local presentation coordinate. The Go
    // terminal protocol accepts only an integer visualRow, so row 2.25 and
    // row 2 are the same remote destination and must not form an ACK loop.
    fixture.surface->setProperty("windowRequestPending", false);
    fixture.surface->setProperty("terminalFollowTailIntent", true);
    fixture.surface->setProperty("terminalFollowTailInitialized", true);
    // The real shell terminal reports viewport capacity after its first frame.
    // Let that independent negotiation settle before observing scroll requests.
    QTest::qWait(100);
    fixture.shell.clearActions();

    QVariant accepted;
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "sendWindowRequest", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, accepted),
        Q_ARG(QVariant, QVariant(2.25)),
        Q_ARG(QVariant, QVariant(0.25)),
        Q_ARG(QVariant, QVariant(0.0)),
        Q_ARG(QVariant, QVariant(true))));
    QVERIFY(!accepted.toBool());
    QTest::qWait(80);
    QVERIFY(fixture.shell.actions.isEmpty());

    // Crossing the visual-row boundary remains a real request and retains
    // the local sub-row placement for the eventual ACK.
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "sendWindowRequest", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, accepted),
        Q_ARG(QVariant, QVariant(3.25)),
        Q_ARG(QVariant, QVariant(0.25)),
        Q_ARG(QVariant, QVariant(0.0)),
        Q_ARG(QVariant, QVariant(true))));
    QVERIFY(accepted.toBool());
    QCOMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("terminal.scroll"));
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("visualRow")).toInt(), 3);

    // While that request is in flight, another fractional presentation of
    // the same wire destination is not a second intent either.
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "sendWindowRequest", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, accepted),
        Q_ARG(QVariant, QVariant(3.75)),
        Q_ARG(QVariant, QVariant(0.75)),
        Q_ARG(QVariant, QVariant(0.0)),
        Q_ARG(QVariant, QVariant(true))));
    QVERIFY(!accepted.toBool());
    QCOMPARE(fixture.surface->property("pendingWindowIntent").toMap(),
             QVariantMap{});
    QCOMPARE(fixture.shell.actions.size(), 1);
}

void F4DocumentSurfaceTests::terminalCompleteWindowDoesNotPrefetchBeforeContentStart()
{
    DocumentFixture fixture(documentScene(
        terminalFrame(0, 40, 3, 7, 40, true)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);

    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    const int loadedStart = fixture.surface
                                ->property("loadedSlotStart").toInt();
    fixture.surface->setProperty("rebasingWindow", true);
    fixture.list->setProperty("contentY",
                              (loadedStart + 2.25) * rowHeight);
    fixture.surface->setProperty("rebasingWindow", false);
    fixture.surface->setProperty("windowRequestPending", false);
    fixture.shell.clearActions();

    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "maybeRequestWindow",
                                      Qt::DirectConnection));
    QTest::qWait(80);
    for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
        QVERIFY2(action.value(QStringLiteral("action")).toString()
                     != QStringLiteral("terminal.scroll"),
                 "complete terminal window redundantly requested its own tail");
    }
}

void F4DocumentSurfaceTests::viewerFractionalRestDoesNotRequestCurrentOffset()
{
    DocumentFixture fixture(documentScene(
        viewerFrame(0, 40, 20, 7, 10, 1000)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    fixture.surface->setProperty("windowRequestPending", false);
    fixture.shell.clearActions();

    QVariant accepted;
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "sendWindowRequest", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, accepted),
        Q_ARG(QVariant, QVariant(20.75)),
        Q_ARG(QVariant, QVariant(0.75)),
        Q_ARG(QVariant, QVariant(0.0)),
        Q_ARG(QVariant, QVariant(true))));
    QVERIFY(!accepted.toBool());
    QVERIFY(fixture.shell.actions.isEmpty());

    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "sendWindowRequest", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, accepted),
        Q_ARG(QVariant, QVariant(21.25)),
        Q_ARG(QVariant, QVariant(0.25)),
        Q_ARG(QVariant, QVariant(0.0)),
        Q_ARG(QVariant, QVariant(true))));
    QVERIFY(accepted.toBool());
    QCOMPARE(fixture.shell.actions.size(), 1);
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("action")).toString(),
             QStringLiteral("viewer.scrollWindow"));
    QCOMPARE(fixture.shell.actions.constFirst()
                 .value(QStringLiteral("offset")).toInt(), 21);
}

void F4DocumentSurfaceTests::terminalFollowTailTracksVisibleEndAndUserScroll()
{
    QVariantMap frame = terminalFrame(950, 70, 1000, 7, 1020, true);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    QVERIFY(fixture.surface->property("terminalFollowTailIntent").toBool());

    const auto requestWindow = [&](qreal extent, bool preserveAnchor) {
        QVariant accepted;
        const qreal fraction = extent - std::floor(extent);
        const bool invoked = QMetaObject::invokeMethod(
            fixture.surface, "sendWindowRequest", Qt::DirectConnection,
            Q_RETURN_ARG(QVariant, accepted),
            Q_ARG(QVariant, QVariant(extent)),
            Q_ARG(QVariant, QVariant(fraction)),
            Q_ARG(QVariant, QVariant(0.0)),
            Q_ARG(QVariant, QVariant(preserveAnchor)));
        return invoked && accepted.toBool();
    };
    const auto lastAction = [&](const QString &name) {
        QVariantMap found;
        for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
            if (action.value(QStringLiteral("action")).toString() == name)
                found = action;
        }
        return found;
    };

    // A background overscan request can observe old local geometry while a
    // newer output frame is already authoritative. It must preserve follow
    // intent; only an actual wheel/drag/scrollbar gesture may suspend it.
    fixture.surface->setProperty("rebasingWindow", true);
    fixture.list->setProperty(
        "contentY",
        (fixture.surface->property("loadedSlotStart").toInt() + 2)
            * fixture.surface->property("rowHeight").toReal());
    fixture.surface->setProperty("rebasingWindow", false);
    fixture.shell.clearActions();
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "maybeRequestWindow",
                                      Qt::DirectConnection));
    QTRY_VERIFY_WITH_TIMEOUT(
        !lastAction(QStringLiteral("terminal.scroll")).isEmpty(), 1000);
    QVariantMap action = lastAction(QStringLiteral("terminal.scroll"));
    QVERIFY(action.value(QStringLiteral("followTail")).toBool());
    QCOMPARE(action.value(QStringLiteral("generation")).toInt(), 8);
    frame = terminalFrame(950, 70, 1000, 8, 1020, true);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(
        !fixture.surface->property("windowRequestPending").toBool(), 3000);

    // The native viewport exposes more rows than the stale integer viewport
    // in this fixture. Its top is therefore before Go's maxTop even though the
    // final row is visible. The request must carry intent, not infer it from
    // equality with that stale coordinate.
    const qreal visibleTailTop = topExtent(fixture.surface, fixture.list);
    QVERIFY(visibleTailTop < 1000.0);
    fixture.shell.clearActions();
    QVERIFY(requestWindow(visibleTailTop, false));
    QTRY_VERIFY_WITH_TIMEOUT(
        !lastAction(QStringLiteral("terminal.scroll")).isEmpty(), 1000);
    action = lastAction(QStringLiteral("terminal.scroll"));
    QVERIFY(action.value(QStringLiteral("followTail")).toBool());
    QVERIFY(action.value(QStringLiteral("visualRow")).toInt() < 1000);
    QCOMPARE(action.value(QStringLiteral("generation")).toInt(), 9);

    frame = terminalFrame(950, 70, 1000, 9, 1020, true);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(
        !fixture.surface->property("windowRequestPending").toBool(), 3000);
    const qreal beforeLiveOutput = topExtent(fixture.surface, fixture.list);
    frame = terminalFrame(955, 70, 1005, 9, 1025, true);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(
        topExtent(fixture.surface, fixture.list) > beforeLiveOutput + 4.0,
        3000);

    // The first upward wheel sample suspends follow-tail immediately, before
    // the 180 ms window-request coalescer runs.
    fixture.shell.clearActions();
    const QPoint wheelPoint = fixture.list->mapToScene(
        QPointF(180, fixture.list->height() / 2)).toPoint();
    sendPixelWheel(fixture.window, wheelPoint, 120);
    QTRY_VERIFY_WITH_TIMEOUT(
        !lastAction(QStringLiteral("terminal.followTail")).isEmpty(), 1000);
    QVERIFY(!lastAction(QStringLiteral("terminal.followTail"))
                 .value(QStringLiteral("followTail")).toBool());
    QVERIFY(!fixture.surface->property("terminalFollowTailIntent").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(
        !lastAction(QStringLiteral("terminal.scroll")).isEmpty(), 1500);
    action = lastAction(QStringLiteral("terminal.scroll"));
    QVERIFY(!action.value(QStringLiteral("followTail")).toBool());

    const int pinnedViewport = action.value(QStringLiteral("visualRow")).toInt();
    const int pinnedGeneration = action.value(QStringLiteral("generation")).toInt();
    frame = terminalFrame(qMax(0, pinnedViewport - 30), 70,
                          pinnedViewport, pinnedGeneration, 1025, false);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(
        !fixture.surface->property("windowRequestPending").toBool(), 3000);
    const qreal pinnedTop = topExtent(fixture.surface, fixture.list);
    frame = terminalFrame(qMax(0, pinnedViewport - 30), 70,
                          pinnedViewport, pinnedGeneration, 1030, false);
    fixture.shell.setScene(documentScene(frame));
    QTest::qWait(100);
    QVERIFY(qAbs(topExtent(fixture.surface, fixture.list) - pinnedTop) < 0.01);

    // A request that reaches the final row explicitly resumes follow-tail;
    // the next output frame then advances the native viewport again.
    fixture.shell.clearActions();
    QVERIFY(requestWindow(1030.0, false));
    action = lastAction(QStringLiteral("terminal.scroll"));
    QVERIFY(!action.isEmpty());
    QVERIFY(action.value(QStringLiteral("followTail")).toBool());
    QVERIFY(fixture.surface->property("terminalFollowTailIntent").toBool());
    const int resumeGeneration = action.value(QStringLiteral("generation")).toInt();
    // Unlike the intentionally stale geometry above, this final core ACK
    // honors terminal.viewport. Otherwise the native 30-row tail requests
    // another ACK for row 1000 while this fake core remains at row 1010.
    const int nativeRows = fixture.surface->property("reportedViewportRows").toInt();
    const int resumeViewport = 1030 - nativeRows;
    frame = terminalFrame(980, 50, resumeViewport, resumeGeneration, 1030, true);
    frame.insert("viewportSpan", nativeRows);
    frame.insert("viewportRows", nativeRows);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY2_WITH_TIMEOUT(
        !fixture.surface->property("windowRequestPending").toBool(),
        qPrintable(QString("tail ack %1, pending %2, requested %3, top %4, extent %5")
            .arg(resumeGeneration)
            .arg(fixture.surface->property("requestedGeneration").toInt())
            .arg(fixture.surface->property("requestedExtent").toReal())
            .arg(topExtent(fixture.surface, fixture.list))
            .arg(fixture.surface->property("contentExtent").toReal())), 3000);
    const qreal resumedTop = topExtent(fixture.surface, fixture.list);
    frame = terminalFrame(985, 50, resumeViewport + 5, resumeGeneration, 1035, true);
    frame.insert("viewportSpan", nativeRows);
    frame.insert("viewportRows", nativeRows);
    fixture.shell.setScene(documentScene(frame));
    QTRY_VERIFY_WITH_TIMEOUT(
        topExtent(fixture.surface, fixture.list) > resumedTop + 4.0, 3000);
}

void F4DocumentSurfaceTests::terminalDragSelectionSendsAbsoluteClipboardRange()
{
    auto frame = terminalFrame(970, 90, 1000, 1);
    auto rows = frame.value("windowRows").toList();
    for (int i = 0; i < rows.size(); ++i) {
        auto row = rows[i].toMap();
        row.remove("text");
        row.insert("runs", QVariantList{QVariantMap{{"text", QString(90, ' ')},
            {"foreground", "#eeeeee"}, {"background", "#123456"}}});
        rows[i] = row;
    }
    frame.insert("windowRows", rows);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    fixture.shell.clearActions();

    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    const QPoint start = fixture.list->mapToScene(
        QPointF(24, rowHeight * 1.5)).toPoint();
    const QPoint end = fixture.list->mapToScene(
        QPointF(64, rowHeight * 3.5)).toPoint();
    const auto sample = fixture.list->mapToScene(QPointF(40, rowHeight * 2.5));
    const auto pixel = (sample * fixture.window->devicePixelRatio()).toPoint();
    QTest::qWait(30);
    const auto before = fixture.window->grabWindow().pixelColor(pixel);
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, start);
    QTest::mouseMove(fixture.window, end, 20);
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, end);

    QVariantMap copyAction;
    QTRY_VERIFY_WITH_TIMEOUT([&] {
        for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
            if (action.value(QStringLiteral("action")).toString()
                == QStringLiteral("terminal.copySelection")) {
                copyAction = action;
                return true;
            }
        }
        return false;
    }(), 3000);
    QCOMPARE(copyAction.value(QStringLiteral("target")).toString(),
             QStringLiteral("terminal-window-test"));
    QCOMPARE(copyAction.value(QStringLiteral("startRow")).toInt(), 1001);
    QCOMPARE(copyAction.value(QStringLiteral("endRow")).toInt(), 1003);
    QVERIFY(copyAction.value(QStringLiteral("endColumn")).toInt()
            > copyAction.value(QStringLiteral("startColumn")).toInt());
    QVERIFY(copyAction.value(QStringLiteral("endExclusive")).toBool());
    QVERIFY(fixture.surface->property("terminalSelectionVisible").toBool());
    QVERIFY(!fixture.surface->property("terminalSelectionDragging").toBool());
    QTest::qWait(30);
    const auto capture = fixture.window->grabWindow();
    QVERIFY2(capture.pixelColor(pixel) != before, "opaque output background hid the selection");
    const auto path = qEnvironmentVariable("F4_TERMINAL_SELECTION_CAPTURE");
    if (!path.isEmpty()) QVERIFY(capture.save(path));
}

void F4DocumentSurfaceTests::terminalSelectionUsesNearestInsertionBoundary()
{
    DocumentFixture fixture(documentScene(
        terminalFrame(970, 90, 1000, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);

    const qreal cellWidth = fixture.surface
                                ->property("terminalCellWidth")
                                .toReal();
    const qreal inset = fixture.surface
                            ->property("textHorizontalInset")
                            .toReal();
    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    QVariant leftHalf;
    QVariant rightHalf;
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "terminalSelectionPointAt", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, leftHalf),
        Q_ARG(QVariant, QVariant(inset + 4.25 * cellWidth)),
        Q_ARG(QVariant, QVariant(1.5 * rowHeight))));
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "terminalSelectionPointAt", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, rightHalf),
        Q_ARG(QVariant, QVariant(inset + 4.75 * cellWidth)),
        Q_ARG(QVariant, QVariant(1.5 * rowHeight))));
    QCOMPARE(leftHalf.toMap().value(QStringLiteral("cellColumn")).toInt(), 4);
    QCOMPARE(rightHalf.toMap().value(QStringLiteral("cellColumn")).toInt(), 4);
    QCOMPARE(leftHalf.toMap().value(QStringLiteral("column")).toInt(), 4);
    QCOMPARE(rightHalf.toMap().value(QStringLiteral("column")).toInt(), 5);

    QVariant range;
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "beginTerminalSelectionAt", Qt::DirectConnection,
        Q_ARG(QVariant, QVariant(1001)), Q_ARG(QVariant, QVariant(4))));
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "extendTerminalSelectionTo", Qt::DirectConnection,
        Q_ARG(QVariant, QVariant(1001)), Q_ARG(QVariant, QVariant(1))));
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "terminalSelectionRangeForRow", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, range), Q_ARG(QVariant, QVariant(1001)),
        Q_ARG(QVariant, QVariant(fixture.list->width()))));
    QCOMPARE(range.toMap().value(QStringLiteral("start")).toInt(), 1);
    QCOMPARE(range.toMap().value(QStringLiteral("end")).toInt(), 4);

    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "beginTerminalSelectionAt", Qt::DirectConnection,
        Q_ARG(QVariant, QVariant(1001)), Q_ARG(QVariant, QVariant(5))));
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "extendTerminalSelectionTo", Qt::DirectConnection,
        Q_ARG(QVariant, QVariant(1001)), Q_ARG(QVariant, QVariant(8))));
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "terminalSelectionRangeForRow", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, range), Q_ARG(QVariant, QVariant(1001)),
        Q_ARG(QVariant, QVariant(fixture.list->width()))));
    QCOMPARE(range.toMap().value(QStringLiteral("start")).toInt(), 5);
    QCOMPARE(range.toMap().value(QStringLiteral("end")).toInt(), 8);

    fixture.shell.clearActions();
    QVERIFY(QMetaObject::invokeMethod(fixture.surface,
                                      "commitTerminalSelection",
                                      Qt::DirectConnection));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.shell.actions.isEmpty(), 1000);
    const QVariantMap action = fixture.shell.actions.constLast();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("terminal.copySelection"));
    QVERIFY(action.value(QStringLiteral("endExclusive")).toBool());
}

void F4DocumentSurfaceTests::terminalAltSelectionKeepsTheSameColumnsAcrossRows()
{
    DocumentFixture fixture(documentScene(terminalFrame(970, 90, 1000, 1)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);

    QVariant clickCount;
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "handleTerminalSelectionPressAtWithBlock",
        Qt::DirectConnection, Q_RETURN_ARG(QVariant, clickCount),
        Q_ARG(QVariant, QVariant(1001)), Q_ARG(QVariant, QVariant(3)),
        Q_ARG(QVariant, QVariant(3)), Q_ARG(QVariant, QVariant(1000.0)),
        Q_ARG(QVariant, QVariant(true))));
    QCOMPARE(clickCount.toInt(), 1);
    QVERIFY(fixture.surface->property("terminalSelectionBlockSelection").toBool());
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "extendTerminalSelectionTo", Qt::DirectConnection,
        Q_ARG(QVariant, QVariant(1004)), Q_ARG(QVariant, QVariant(7))));

    for (const int row : {1001, 1002, 1003, 1004}) {
        QVariant range;
        QVERIFY(QMetaObject::invokeMethod(
            fixture.surface, "terminalSelectionRangeForRow",
            Qt::DirectConnection, Q_RETURN_ARG(QVariant, range),
            Q_ARG(QVariant, QVariant(row)),
            Q_ARG(QVariant, QVariant(fixture.list->width()))));
        QCOMPARE(range.toMap().value(QStringLiteral("start")).toInt(), 3);
        QCOMPARE(range.toMap().value(QStringLiteral("end")).toInt(), 7);
    }

    fixture.shell.clearActions();
    QVERIFY(QMetaObject::invokeMethod(fixture.surface,
                                      "commitTerminalSelection",
                                      Qt::DirectConnection));
    QTRY_VERIFY_WITH_TIMEOUT(!fixture.shell.actions.isEmpty(), 1000);
    const QVariantMap action = fixture.shell.actions.constLast();
    QCOMPARE(action.value(QStringLiteral("action")).toString(),
             QStringLiteral("terminal.copySelection"));
    QVERIFY(action.value(QStringLiteral("block")).toBool());
}

void F4DocumentSurfaceTests::viewerAltSelectionKeepsTheSameColumnsAcrossRows()
{
    QVariantMap frame = viewerFrame(0, 80, 0, 1);
    frame.insert(QStringLiteral("mode"), QStringLiteral("text"));
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    auto *controller = fixture.surface->findChild<QQuickItem *>(
        QStringLiteral("viewerSelectionController"));
    QVERIFY(controller);

    const QVariantMap anchor{{QStringLiteral("offset"), 0},
                             {QStringLiteral("column"), 2}};
    const QVariantMap focus{{QStringLiteral("offset"), 20},
                            {QStringLiteral("column"), 6}};
    QVERIFY(QMetaObject::invokeMethod(
        controller, "beginAt", Qt::DirectConnection,
        Q_ARG(QVariant, QVariant(anchor)), Q_ARG(QVariant, QVariant(true))));
    QVERIFY(QMetaObject::invokeMethod(
        controller, "extendTo", Qt::DirectConnection,
        Q_ARG(QVariant, QVariant(focus))));

    QVariant range;
    QVERIFY(QMetaObject::invokeMethod(
        controller, "rangeForRow", Qt::DirectConnection,
        Q_RETURN_ARG(QVariant, range),
        Q_ARG(QVariant, QVariant(QVariantMap{{QStringLiteral("offset"), 10}}))));
    QCOMPARE(range.toMap().value(QStringLiteral("start")).toInt(), 2);
    QCOMPARE(range.toMap().value(QStringLiteral("end")).toInt(), 6);
    QVERIFY(controller->property("blockSelection").toBool());
}

void F4DocumentSurfaceTests::viewerDoubleAndTripleClickSelectWordAndLine()
{
    auto frame = viewerFrame(0, 80, 0, 1);
    frame.insert("mode", "text");
    frame.insert("documentKey", "multiclick-viewer");
    frame.insert("layoutRevision", 9);
    frame.insert("viewportColumns", 80);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    const qreal height = fixture.surface->property("rowHeight").toReal();
    const qreal cell = fixture.surface->property("terminalCellWidth").toReal();
    const qreal inset = fixture.surface->property("textHorizontalInset").toReal();
    const auto at = [&](qreal col, int row) {
        return fixture.list->mapToScene(QPointF(inset + col * cell, (row + 0.5) * height)).toPoint();
    };
    const QPoint point = at(2.7, 1);
    fixture.shell.clearActions();
    for (int click = 0; click < 3; ++click)
        QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, point, 1);

    QList<QVariantMap> events;
    for (const auto &action : std::as_const(fixture.shell.actions)) {
        if (action.value("action") == "viewer.selectUnit")
            events.append(action);
    }
    QCOMPARE(events.size(), 4);
    for (int i = 0; i < events.size(); ++i) {
        const auto &action = events[i];
        QCOMPARE(action.value("phase").toString(), i % 2 ? "release" : "press");
        QCOMPARE(action.value("unit").toString(), i < 2 ? "word" : "line");
        QCOMPARE(action.value("documentKey").toString(), "multiclick-viewer");
        QCOMPARE(action.value("layoutRevision").toInt(), 9);
        QCOMPARE(action.value("rowOffset").toInt(), 10);
        QCOMPARE(action.value("column").toInt(), 2);
    }

    // The core can select beyond the clicked fragment without changing the
    // text rows. Check that the ordinary viewer overlay follows that range.
    frame.insert("selection", true);
    frame.insert("selectionAnchorRow", 0);
    frame.insert("selectionAnchorColumn", 0);
    frame.insert("cursorAbsoluteRow", 20);
    frame.insert("cursorAbsoluteColumn", 7);
    frame.insert("windowGeneration", 2);
    fixture.shell.setScene(documentScene(frame));
    const auto highlights = [&]() {
        QList<QQuickItem *> result;
        QList<QQuickItem *> pending{fixture.list};
        while (!pending.isEmpty()) {
            auto *item = pending.takeLast();
            pending.append(item->childItems());
            if (item->isVisible() && item->objectName() == "documentViewerSelection")
                result.append(item);
        }
        return result;
    };
    QTRY_COMPARE(highlights().size(), 3);
    const qreal dpr = fixture.window->devicePixelRatio();
    for (auto *item : highlights()) {
        const auto origin = item->mapToItem(fixture.window->contentItem(), QPointF()) * dpr;
        QVERIFY(qAbs(origin.x() - qRound(origin.x())) < 0.001);
        QVERIFY(qAbs(origin.y() - qRound(origin.y())) < 0.001);
        QVERIFY(qAbs(item->width() * dpr - qRound(item->width() * dpr)) < 0.001);
    }

    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::LeftButton, Qt::NoModifier, at(3, 5));
    QVERIFY(!fixture.shell.actions.isEmpty());
    QCOMPARE(fixture.shell.actions.last().value("phase").toString(), "clear");
    QTRY_VERIFY(highlights().isEmpty());
}

void F4DocumentSurfaceTests::terminalDoubleAndTripleClickSelectWordAndParagraph()
{
    QVariantMap frame = terminalFrame(970, 90, 1000, 1);
    QVariantList rows = frame.value(QStringLiteral("windowRows")).toList();
    for (int absoluteRow = 1001; absoluteRow < 1004; ++absoluteRow) {
        const int index = absoluteRow - 970;
        QVariantMap row = rows.at(index).toMap();
        row.insert(QStringLiteral("logicalRowStart"), 1001);
        row.insert(QStringLiteral("logicalRowEnd"), 1004);
        if (absoluteRow == 1002)
            row.insert(QStringLiteral("text"), QStringLiteral("alpha beta gamma"));
        rows[index] = row;
    }
    frame.insert(QStringLiteral("windowRows"), rows);

    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);

    QVariant clickCount;
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "handleTerminalSelectionPressAt",
        Qt::DirectConnection, Q_RETURN_ARG(QVariant, clickCount),
        Q_ARG(QVariant, QVariant(1002)), Q_ARG(QVariant, QVariant(7)),
        Q_ARG(QVariant, QVariant(7)), Q_ARG(QVariant, QVariant(1000.0))));
    QCOMPARE(clickCount.toInt(), 1);
    QVERIFY(QMetaObject::invokeMethod(fixture.surface,
                                      "commitTerminalSelection",
                                      Qt::DirectConnection));

    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "handleTerminalSelectionPressAt",
        Qt::DirectConnection, Q_RETURN_ARG(QVariant, clickCount),
        Q_ARG(QVariant, QVariant(1002)), Q_ARG(QVariant, QVariant(7)),
        Q_ARG(QVariant, QVariant(7)), Q_ARG(QVariant, QVariant(1200.0))));
    QCOMPARE(clickCount.toInt(), 2);
    QVERIFY(QMetaObject::invokeMethod(fixture.surface,
                                      "commitTerminalSelection",
                                      Qt::DirectConnection));
    QVERIFY(fixture.surface->property("terminalSelectionVisible").toBool());
    QVERIFY(!fixture.surface->property("terminalSelectionDragging").toBool());
    QCOMPARE(fixture.surface->property("terminalSelectionAnchorRow").toInt(),
             1002);
    QCOMPARE(fixture.surface->property("terminalSelectionFocusRow").toInt(),
             1002);
    QCOMPARE(fixture.surface
                 ->property("terminalSelectionAnchorColumn").toInt(), 6);
    QCOMPARE(fixture.surface
                 ->property("terminalSelectionFocusColumn").toInt(), 10);

    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "handleTerminalSelectionPressAt",
        Qt::DirectConnection, Q_RETURN_ARG(QVariant, clickCount),
        Q_ARG(QVariant, QVariant(1002)), Q_ARG(QVariant, QVariant(7)),
        Q_ARG(QVariant, QVariant(7)), Q_ARG(QVariant, QVariant(1350.0))));
    QCOMPARE(clickCount.toInt(), 3);
    QCOMPARE(fixture.surface->property("terminalSelectionAnchorRow").toInt(),
             1001);
    QCOMPARE(fixture.surface->property("terminalSelectionFocusRow").toInt(),
             1003);
    QCOMPARE(fixture.surface
                 ->property("terminalSelectionAnchorColumn").toInt(), 0);
    QCOMPARE(fixture.surface
                 ->property("terminalSelectionFocusColumn").toInt(), 90);
}

void F4DocumentSurfaceTests::terminalDragSelectionAutoScrollsBeyondViewportByDistance()
{
    // At the live tail the published rows must end at the declared content
    // extent. Rows beyond it would all map to the final selectable line.
    DocumentFixture fixture(documentScene(
        terminalFrame(930, 100, 1000, 1, 1030, true)));
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    fixture.shell.clearActions();

    const qreal rowHeight = fixture.surface->property("rowHeight").toReal();
    const qreal initialTop = topExtent(fixture.surface, fixture.list);
    const QPoint start = fixture.list->mapToScene(
        QPointF(48, fixture.list->height() / 2)).toPoint();
    QTest::mousePress(fixture.window, Qt::LeftButton, Qt::NoModifier, start);
    QVERIFY(fixture.surface->property("terminalSelectionDragging").toBool());
    const int anchor = fixture.surface
                           ->property("terminalSelectionAnchorRow")
                           .toInt();

    QVariant nearVelocity;
    QVariant farVelocity;
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "terminalSelectionAutoScrollVelocity",
        Qt::DirectConnection, Q_RETURN_ARG(QVariant, nearVelocity),
        Q_ARG(QVariant, QVariant(-rowHeight / 2))));
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "terminalSelectionAutoScrollVelocity",
        Qt::DirectConnection, Q_RETURN_ARG(QVariant, farVelocity),
        Q_ARG(QVariant, QVariant(-rowHeight * 4))));
    QVERIFY(nearVelocity.toReal() < 0);
    QVERIFY(farVelocity.toReal() < nearVelocity.toReal());
    QVERIFY(qAbs(farVelocity.toReal()) > qAbs(nearVelocity.toReal()) * 3);

    // Model a grabbed pointer above the viewport. MouseArea continues to own
    // the real pointer grab outside its bounds; invoking the same QML handler
    // directly keeps this offscreen test independent of window-system clipping.
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "updateTerminalSelectionPointer",
        Qt::DirectConnection,
        Q_ARG(QVariant, QVariant(48.0)),
        Q_ARG(QVariant, QVariant(-rowHeight * 4))));
    QVERIFY(fixture.surface
                ->property("terminalSelectionAutoScrollDistance")
                .toReal() < 0);
    QObject *timer = fixture.surface->findChild<QObject *>(
        QStringLiteral("terminalSelectionAutoScrollTimer"));
    QVERIFY(timer);
    QTRY_VERIFY_WITH_TIMEOUT(timer->property("running").toBool(), 1000);
    QTRY_VERIFY_WITH_TIMEOUT(
        topExtent(fixture.surface, fixture.list) < initialTop - 2.0, 1500);
    QVERIFY(fixture.surface->property("terminalSelectionFocusRow").toInt()
            < anchor);

    QVariantMap followAction;
    for (const QVariantMap &action : std::as_const(fixture.shell.actions)) {
        if (action.value(QStringLiteral("action")).toString()
            == QStringLiteral("terminal.followTail")) {
            followAction = action;
        }
    }
    QVERIFY(!followAction.isEmpty());
    QVERIFY(!followAction.value(QStringLiteral("followTail")).toBool());

    // A dialog can cover the retained terminal without changing the terminal
    // frame itself. It must synchronously retire the pointer-owned repeating
    // timer instead of continuing to request invisible frames underneath.
    fixture.shell.overlayState()->applyDialogsState({
        {QStringLiteral("dialogs"), QVariantList{QVariantMap{
             {QStringLiteral("id"), QStringLiteral("terminal-selection-dialog")},
             {QStringLiteral("kind"), QStringLiteral("dialog")},
             {QStringLiteral("title"), QStringLiteral("Blocking")},
             {QStringLiteral("x"), 4},
             {QStringLiteral("y"), 2},
             {QStringLiteral("w"), 30},
             {QStringLiteral("h"), 10},
             {QStringLiteral("controls"), QVariantList{}},
             {QStringLiteral("buttons"), QVariantList{}},
         }}},
    }, 200);
    QTRY_VERIFY_WITH_TIMEOUT(!timer->property("running").toBool(), 1000);
    QVERIFY(!fixture.surface
                 ->property("terminalSelectionDragging").toBool());
    fixture.shell.overlayState()->applyDialogsState({
        {QStringLiteral("dialogs"), QVariantList{}},
    }, 201);
    QCoreApplication::processEvents();

    QVERIFY(QMetaObject::invokeMethod(fixture.surface,
                                      "commitTerminalSelection",
                                      Qt::DirectConnection));
    QVERIFY(!timer->property("running").toBool());
    QCOMPARE(fixture.surface
                 ->property("terminalSelectionAutoScrollDistance")
                 .toReal(),
             0.0);

    const qreal upwardTop = topExtent(fixture.surface, fixture.list);
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "beginTerminalSelectionAt", Qt::DirectConnection,
        Q_ARG(QVariant, QVariant(std::floor(upwardTop))),
        Q_ARG(QVariant, QVariant(4))));
    QVERIFY(QMetaObject::invokeMethod(
        fixture.surface, "updateTerminalSelectionPointer",
        Qt::DirectConnection,
        Q_ARG(QVariant, QVariant(48.0)),
        Q_ARG(QVariant, QVariant(fixture.list->height() + rowHeight * 3))));
    QTRY_VERIFY_WITH_TIMEOUT(
        topExtent(fixture.surface, fixture.list) > upwardTop + 2.0, 1500);
    QVERIFY(QMetaObject::invokeMethod(fixture.surface,
                                      "commitTerminalSelection",
                                      Qt::DirectConnection));
    QVERIFY(!timer->property("running").toBool());
    QTest::mouseRelease(fixture.window, Qt::LeftButton, Qt::NoModifier, start);
}

void F4DocumentSurfaceTests::legacyRowsRemainScrollableWithoutWindowProtocol()
{
    QVariantList rows;
    for (int index = 0; index < 50; ++index) {
        rows.append(QVariantMap{
            {QStringLiteral("text"), QStringLiteral("legacy %1").arg(index)},
        });
    }
    const QVariantMap legacyFrame{
        {QStringLiteral("id"), QStringLiteral("legacy-viewer")},
        {QStringLiteral("kind"), QStringLiteral("viewer")},
        {QStringLiteral("rows"), rows},
    };
    const QVariantMap legacyScene{
        {QStringLiteral("schema"), QStringLiteral("app")},
        {QStringLiteral("version"), 4},
        {QStringLiteral("presentation"), QStringLiteral("qml")},
        {QStringLiteral("workspaceTabs"), QVariantMap{
             {QStringLiteral("newTab"), QVariantMap{}},
             {QStringLiteral("counter"), QVariantMap{}},
         }},
        // A bounded descriptor may still carry its initial rows without the
        // optional document-window paging extension. v4 no longer discovers
        // document surfaces through the former top-level frames stack.
        {QStringLiteral("surface"), legacyFrame},
    };

    DocumentFixture fixture(legacyScene);
    QVERIFY(fixture.ready());
    QTRY_VERIFY_WITH_TIMEOUT(
        fixture.surface->property("windowInitialized").toBool(), 3000);
    QVERIFY(!fixture.surface->property("hasWindowProtocol").toBool());
    QCOMPARE(fixture.surface->property("displayedRows").toList().size(), 50);
    QVERIFY(!fixture.scrollBar->isVisible());
    QVariant topState;
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "topState", Qt::DirectConnection,
                                      Q_RETURN_ARG(QVariant, topState)));
    QCOMPARE(topState.toMap().value("index").toInt(), 0);

    QTRY_VERIFY(fixture.surface->property("reportedViewportRows").toInt() > 0);
    fixture.shell.clearActions();
    const qreal initialY = fixture.list->property("contentY").toReal();
    const QPoint center = fixture.list->mapToScene(
        QPointF(fixture.list->width() / 2, fixture.list->height() / 2)).toPoint();
    sendPixelWheel(fixture.window, center, -13);
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(fixture.list->property("contentY").toReal()
             - (initialY + 13.0)) < 0.25, 1000);
    QTRY_VERIFY(!fixture.surface->property("wheelGestureActive").toBool());
    QVERIFY(qAbs(fixture.list->property("contentY").toReal() - (initialY + 13.0)) < 0.25);
    QVERIFY(fixture.shell.actions.isEmpty());
}

QTEST_MAIN(F4DocumentSurfaceTests)

#include "F4DocumentSurfaceTests.moc"

void F4DocumentSurfaceTests::middleButtonAutoScrollsEmbeddedTerminal()
{
    auto frame = terminalFrame(0, 140, 40, 7, 140, true);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    fixture.surface->setProperty("embedded", true);
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto *scroll = fixture.surface->findChild<QObject *>("documentMouseAutoScrollController");
    QVERIFY(scroll);
    const QPoint center = fixture.list->mapToItem(fixture.window->contentItem(),
        QPointF(fixture.list->width()/2,fixture.list->height()/2)).toPoint();
    const QPoint upper = center - QPoint(0, 90);
    fixture.shell.clearActions();
    fixture.gallery.clearScrollingCursorRequests();
    const qreal before = fixture.list->property("contentY").toReal();
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY_WITH_TIMEOUT(scroll->property("scrollingMode").toBool(), 1000);
    QVERIFY(!fixture.gallery.scrollingCursorRequests.isEmpty());
    QVERIFY(fixture.gallery.scrollingCursorRequests.last().value("scrollingMode").toBool());
    QTest::mouseMove(fixture.window, upper, 20);
    QTRY_VERIFY_WITH_TIMEOUT(fixture.list->property("contentY").toReal() < before - 1, 1500);
    const auto scrollRequests = [&] {
        return std::count_if(fixture.shell.actions.cbegin(), fixture.shell.actions.cend(),
            [](const auto &action) { return action.value("action").toString() == "terminal.scroll"; });
    };
    QTest::qWait(100);
    QCOMPARE(scrollRequests(), 0);
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, upper);
    QTRY_VERIFY(!scroll->property("scrollingMode").toBool());
    QTRY_COMPARE(scrollRequests(), 1);
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, center);
    QTRY_VERIFY(scroll->property("scrollingMode").toBool());
    fixture.surface->setProperty("interactionActive", false);
    QTRY_VERIFY(!scroll->property("scrollingMode").toBool());
    QVERIFY(!fixture.gallery.scrollingCursorRequests.last().value("scrollingMode").toBool());
}

void F4DocumentSurfaceTests::middleButtonTerminalScrollPreservesLivePosition()
{
    DocumentFixture fixture(documentScene(terminalFrame(320, 80, 380, 1, 400, true)));
    QVERIFY(fixture.ready());
    fixture.surface->setProperty("embedded", true);
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto *middle = fixture.surface->findChild<QQuickItem *>("documentMiddleButtonArea");
    QVERIFY(middle);
    const auto point = [&](qreal fraction) {
        return middle->mapToScene(QPointF(middle->width() / 2, middle->height() * fraction)).toPoint();
    };
    const auto extent = [&] { return topExtent(fixture.surface, fixture.list); };
    const auto scrollRequests = [&] {
        QList<QVariantMap> result;
        for (const auto &action : std::as_const(fixture.shell.actions)) {
            if (action.value("action").toString() == "terminal.scroll")
                result.append(action);
        }
        return result;
    };
    const qreal tail = extent();
    fixture.shell.clearActions();
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, point(.5));
    QTest::mouseMove(fixture.window, point(.09));
    QTRY_VERIFY_WITH_TIMEOUT(!scrollRequests().isEmpty(), 3500);
    const auto request = scrollRequests().constFirst();
    const qreal afterRequest = extent();
    QTRY_VERIFY_WITH_TIMEOUT(extent() < afterRequest - 2, 2500);
    QCOMPARE(scrollRequests().size(), 1);
    const qreal beforeReply = extent();
    fixture.shell.setScene(documentScene(terminalFrame(275, 105, 350,
        request.value("generation").toInt(), 400, true)));
    QTRY_COMPARE(fixture.surface->property("appliedWindowGeneration").toInt(),
                 request.value("generation").toInt());
    QVERIFY(extent() <= beforeReply + .1);
    QTRY_VERIFY(extent() < beforeReply - 2);

    QTest::mouseMove(fixture.window, point(.91));
    QTRY_VERIFY_WITH_TIMEOUT(extent() >= tail - .1, 3500);
    QTest::qWait(60);
    QSignalSpy yChanges(fixture.list, SIGNAL(contentYChanged()));
    QVERIFY(yChanges.isValid());
    QTest::qWait(150);
    QCOMPARE(yChanges.size(), 0);
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, point(.91));
    QVERIFY(!fixture.surface->property("middleAutoScrollActive").toBool());
}

void F4DocumentSurfaceTests::middleButtonTerminalScrollPrefetchesBeforeBoundary()
{
    DocumentFixture fixture(documentScene(terminalFrame(320, 80, 380, 1, 400, true)));
    QVERIFY(fixture.ready());
    fixture.surface->setProperty("embedded", true);
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto *middle = fixture.surface->findChild<QQuickItem *>("documentMiddleButtonArea");
    QVERIFY(middle);
    const auto point = [&](qreal fraction) {
        return middle->mapToScene(QPointF(middle->width() / 2, middle->height() * fraction)).toPoint();
    };
    const auto extent = [&] { return topExtent(fixture.surface, fixture.list); };
    QVariantMap request;
    qreal atRequest = 0;
    QElapsedTimer requestAge;
    connect(&fixture.shell, &TestShell::uiActionSent, &fixture.shell,
            [&](const QVariantMap &action) {
        if (request.isEmpty() && action.value("action").toString() == "terminal.scroll") {
            atRequest = extent();
            request = action;
            requestAge.start();
        }
    });
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, point(.5));
    QTest::mouseMove(fixture.window, point(.04));
    QTRY_VERIFY_WITH_TIMEOUT(!request.isEmpty(), 3500);
    const int target = request.value("visualRow").toInt();
    QVERIFY2(atRequest - target >= 8,
             qPrintable(QString("at request %1, requested %2").arg(atRequest).arg(target)));
    QTest::qWait(qMax<qint64>(0, 180 - requestAge.elapsed()));
    const qreal beforeReply = extent();
    QVERIFY2(beforeReply > 320.5 && beforeReply < atRequest - 1,
             qPrintable(QString("at request %1, before reply %2").arg(atRequest).arg(beforeReply)));
    fixture.shell.setScene(documentScene(terminalFrame(target - 25, 75, target,
        request.value("generation").toInt(), 400)));
    QTRY_COMPARE(fixture.surface->property("appliedWindowGeneration").toInt(),
                 request.value("generation").toInt());
    QVERIFY(extent() <= beforeReply + .1);
    QTRY_VERIFY_WITH_TIMEOUT(extent() < 319.5, 2500);
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, point(.04));
}

void F4DocumentSurfaceTests::middleButtonTerminalScrollKeepsAbsoluteSlots()
{
    constexpr int total = 1000;
    const auto makeFrame = [=](int first, int count, int top, int generation, bool followTail = false) {
        auto frame = terminalFrame(first, count, top, generation, total, followTail);
        auto rows = frame.value("windowRows").toList();
        for (int i = 0; i < rows.size(); ++i) {
            auto row = rows.at(i).toMap();
            if ((first + i) % 2 == 0) {
                row["runs"] = QVariantList{QVariantMap{{"text", row.take("text")},
                                                       {"foreground", "#45cc88"}}};
            }
            if ((first + i) % 10 == 0)
                row["commandSeparator"] = "top";
            rows[i] = row;
        }
        frame["windowRows"] = rows;
        return documentScene(frame);
    };
    DocumentFixture fixture(makeFrame(920, 80, 970, 1, true));
    QVERIFY(fixture.ready());
    fixture.surface->setProperty("embedded", true);
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    auto *middle = fixture.surface->findChild<QQuickItem *>("documentMiddleButtonArea");
    QVERIFY(middle);
    const auto point = [&](qreal fraction) {
        return middle->mapToScene(QPointF(middle->width() / 2, middle->height() * fraction)).toPoint();
    };
    const auto extent = [&] { return topExtent(fixture.surface, fixture.list); };
    const auto slot = [&] { return fixture.surface->property("loadedSlotStart").toInt(); };
    QList<QVariantMap> requests;
    connect(&fixture.shell, &TestShell::uiActionSent, &fixture.shell, [&](const QVariantMap &action) {
        if (action.value("action").toString() == "terminal.scroll")
            requests.append(action);
    });

    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, point(.5));
    QTest::mouseMove(fixture.window, point(.25));
    qreal worstJump = 0;
    qint64 longestCommit = 0;
    qint64 longestApply = 0;
    QElapsedTimer frameClock;
    frameClock.start();
    qint64 lastFrame = 0;
    QList<qint64> frameTimes;
    auto *contentItem = fixture.list->property("contentItem").value<QQuickItem *>();
    QVERIFY(contentItem);
    auto *model = qobject_cast<QAbstractItemModel *>(fixture.list->property("model").value<QObject *>());
    QVERIFY(model);
    int changedSlots = 0;
    int largestWindowChange = 0;
    QSignalSpy slotMoves(model, &QAbstractItemModel::rowsMoved);
    const auto modelConnection = connect(model, &QAbstractItemModel::dataChanged, &fixture.shell,
        [&](const QModelIndex &first, const QModelIndex &last) {
            changedSlots += last.row() - first.row() + 1;
        });
    qreal minimumPhase = std::numeric_limits<qreal>::max();
    qreal maximumPhase = std::numeric_limits<qreal>::lowest();
    const auto frameConnection = connect(fixture.window, &QQuickWindow::afterAnimating,
        &fixture.shell, [&] {
            const auto now = frameClock.nsecsElapsed();
            if (lastFrame > 0)
                frameTimes.append(now - lastFrame);
            lastFrame = now;
            const qreal phase = contentItem->mapToItem(fixture.list, QPointF()).y()
                + fixture.list->property("contentY").toReal();
            minimumPhase = qMin(minimumPhase, phase);
            maximumPhase = qMax(maximumPhase, phase);
        });
    for (int i = 0; i < 10; ++i) {
        QTRY_VERIFY_WITH_TIMEOUT(!requests.isEmpty(), 3500);
        const auto request = requests.takeFirst();
        QTest::qWait(35);
        const int generation = request.value("generation").toInt();
        const int target = request.value("visualRow").toInt();
        const int first = qMax(0, target - 30);
        const int last = qMin(total, target + 60);
        const qreal previousExtent = extent();
        changedSlots = 0;
        QElapsedTimer commitClock;
        commitClock.start();
        fixture.shell.setScene(makeFrame(first, last - first, target, generation));
        const auto sceneTime = commitClock.nsecsElapsed();
        QVERIFY(QMetaObject::invokeMethod(fixture.surface, "applyFrameWindow", Qt::DirectConnection));
        const auto commitTime = commitClock.nsecsElapsed();
        QCOMPARE(fixture.surface->property("appliedWindowGeneration").toInt(), generation);
        const qreal jump = qAbs(extent() - previousExtent);
        worstJump = qMax(worstJump, jump);
        QCOMPARE(slot(), first);
        largestWindowChange = qMax(largestWindowChange, changedSlots);
        longestCommit = qMax(longestCommit, commitTime);
        longestApply = qMax(longestApply, commitTime - sceneTime);
    }
    disconnect(frameConnection);
    disconnect(modelConnection);
    QVERIFY(slotMoves.isEmpty());
    QVERIFY2(largestWindowChange <= 60,
             qPrintable(QString("window update rewrote %1 slots").arg(largestWindowChange)));
    qInfo() << "Largest instantaneous row displacement at a window commit:" << worstJump;
    std::sort(frameTimes.begin(), frameTimes.end());
    QVERIFY(!frameTimes.isEmpty());
    qInfo() << "Frame p95/max (ms):" << frameTimes.at(frameTimes.size() * 95 / 100) / 1e6
            << frameTimes.last() / 1e6 << "Longest window update (ms):"
            << longestCommit / 1e6;
    qInfo() << "Longest QML window apply (ms):"
            << longestApply / 1e6;
    QVERIFY(worstJump < .02);
    const qreal phaseRange = (maximumPhase - minimumPhase) * fixture.window->devicePixelRatio();
    QVERIFY2(phaseRange < .01, qPrintable(QString("content root moved by %1 physical px "
                                                   "relative to contentY").arg(phaseRange)));
    QTest::mouseClick(fixture.window, Qt::MiddleButton, Qt::NoModifier, point(.25));
    QTRY_VERIFY(!fixture.surface->property("kineticActive").toBool());
    QTest::qWait(60);
    const qreal dpr = fixture.window->devicePixelRatio();
    QSet<QString> visibleLeaves;
    QList<QQuickItem *> pending{fixture.list};
    while (!pending.isEmpty()) {
        auto *item = pending.takeLast();
        pending.append(item->childItems());
        const auto name = item->objectName();
        if (!item->isVisible()
                || (name != "documentPlainText" && name != "documentRunText"
                    && name != "terminalCommandSeparator"))
            continue;
        const qreal localY = item->mapToItem(fixture.list, QPointF()).y();
        if (localY < 0 || localY + item->height() > fixture.list->height())
            continue;
        if (name != "terminalCommandSeparator" && item->property("text").toString().isEmpty())
            continue;
        visibleLeaves.insert(name);
        const QPointF origin = item->mapToItem(fixture.window->contentItem(), QPointF());
        const QPointF px = origin * dpr;
        // Qt maps through float matrices. Canceling large absolute row and
        // scroll coordinates at this depth can lose a few thousandths of a pixel.
        constexpr qreal sceneMappingTolerance = .005;
        QVERIFY2(qAbs(px.x() - qRound64(px.x())) < sceneMappingTolerance
                     && qAbs(px.y() - qRound64(px.y())) < sceneMappingTolerance,
                 qPrintable(QString("%1 at (%2, %3) physical px with contentY %4")
                     .arg(name).arg(px.x(), 0, 'f', 6).arg(px.y(), 0, 'f', 6)
                     .arg(fixture.list->property("contentY").toReal(), 0, 'f', 6)));
        QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(1, 0)) - origin, QPointF(1, 0));
        QCOMPARE(item->mapToItem(fixture.window->contentItem(), QPointF(0, 1)) - origin, QPointF(0, 1));
    }
    QVERIFY(visibleLeaves.contains("documentPlainText"));
    QVERIFY(visibleLeaves.contains("documentRunText"));
    const QImage capture = fixture.window->grabWindow();
    QVERIFY(!capture.isNull());
    const QString capturePath = qEnvironmentVariable("F4_DOCUMENT_PIXEL_CAPTURE");
    if (!capturePath.isEmpty())
        QVERIFY(capture.save(capturePath));
}

void F4DocumentSurfaceTests::shortEditorSelectionDoesNotScroll()
{
    auto frame = editorFrame(0, 12, 0, 1, 12);
    frame.insert("viewportRows", 45);
    frame.insert("viewportSpan", 12);
    auto rows = frame.value("windowRows").toList();
    for (int i = 0; i < rows.size(); ++i) {
        auto row = rows[i].toMap();
        row.insert("visualWidth", 20);
        rows[i] = row;
    }
    frame.insert("windowRows", rows);
    DocumentFixture fixture(documentScene(QVariantMap{}), 600);
    QVERIFY(fixture.ready());
    QVERIFY(fixture.window->setProperty("ch", 23.0));
    QTest::qWait(100);
    fixture.window->resize(1200, 1186);
    QTest::qWait(100);
    frame.insert("layoutRevision", 2);
    frame.insert("geometryRevision", 100);
    fixture.shell.setScene(documentScene(frame));
    QTest::qWait(100);
    const auto firstRowY = [&fixture]() {
        QList<QQuickItem *> pending{fixture.list};
        while (!pending.isEmpty()) {
            auto *item = pending.takeLast();
            pending.append(item->childItems());
            if (item->objectName() == "documentRowDelegate"
                    && item->property("loaded").toBool()
                    && item->property("index").toInt()
                        == fixture.surface->property("loadedSlotStart").toInt())
                return item->mapToItem(fixture.list, QPointF()).y();
        }
        return -99999.0;
    };
    const qreal initialRowY = firstRowY();
    // At 175%, the old contentY/rowHeight calculation reported row 1.54375
    // here and moved the actual first row from 0 to -35.2857 logical px.
    // A real delegate coordinate catches this even if the reported top clamps.

    QVERIFY(qAbs(initialRowY) < 0.001);
    for (int step = 0; step < 30; ++step) {
        const int row = step < 15 ? qMin(step, 11) : qMax(0, 26 - step);
        frame.insert("selection", true);
        frame.insert("selectionAnchorRow", 0);
        frame.insert("selectionAnchorColumn", 0);
        frame.insert("cursorAbsoluteRow", row);
        frame.insert("cursorAbsoluteColumn", 5);
        // Occurrence highlighting changes base row styles while selecting.
        auto styledRows = frame.value("windowRows").toList();
        for (int i = 0; i < styledRows.size(); ++i) {
            auto styledRow = styledRows[i].toMap();
            styledRow.remove("text");
            styledRow.insert("contentKey", QString("selection-%1-%2").arg(step).arg(i));
            styledRow.insert("runs", QVariantList{QVariantMap{
                {"text", "repeated selection text"},
                {"foreground", "#ffffff"},
                {"background", step % 2 ? "#663366" : "#222222"}}});
            styledRows[i] = styledRow;
        }
        frame.insert("windowRows", styledRows);
        frame.insert("windowContentKey", QString("selection-%1").arg(step));
        // Exercise both full publication and the keyboard's compact update.
        if (step % 2 == 0)
            fixture.shell.setScene(documentScene(frame));
        else {
            fixture.shell.surfaceRegistry()->applyDocumentState(frame, step + 2);
            emit fixture.shell.compactPresentationChanged({{"surfaceState", frame}});
        }
        QTest::qWait(30);
        QVERIFY2(qAbs(firstRowY() - initialRowY) < 0.001,
                 qPrintable(QString("First row jumped from %1 to %2").arg(initialRowY).arg(firstRowY())));
        QCOMPARE(topExtent(fixture.surface, fixture.list), 0.0);
        int visibleClips = 0;
        QList<QQuickItem *> pending{fixture.surface};
        while (!pending.isEmpty()) {
            auto *leaf = pending.takeLast();
            pending.append(leaf->childItems());
            if (leaf->isVisible() && (leaf->objectName() == "documentRunText"
                    || leaf->objectName() == "documentPlainText"
                    || leaf->objectName() == "documentEditorSelectedText")) {
                const auto origin = leaf->mapToItem(fixture.window->contentItem(), QPointF());
                const qreal dpr = fixture.window->devicePixelRatio();
                QVERIFY(qAbs(origin.x() * dpr - qRound(origin.x() * dpr)) < 0.001);
                QVERIFY(qAbs(origin.y() * dpr - qRound(origin.y() * dpr)) < 0.001);
                const auto dx = leaf->mapToItem(fixture.window->contentItem(), QPointF(1, 0)) - origin;
                const auto dy = leaf->mapToItem(fixture.window->contentItem(), QPointF(0, 1)) - origin;
                QVERIFY(QLineF(dx, QPointF(1, 0)).length() < 0.001);
                QVERIFY(QLineF(dy, QPointF(0, 1)).length() < 0.001);
            }
            if (leaf->objectName() == "documentEditorSelectionClip"
                    && leaf->isVisible() && leaf->width() > 0)
                ++visibleClips;
        }
        QVERIFY(visibleClips > 0);
    }
    QVERIFY(fixture.window->grabWindow().save(".diagnostics/short-editor-selection-175.png"));
}

void F4DocumentSurfaceTests::terminalSelectionFollowsOutputGravity()
{
    QVariantMap frame = terminalFrame(0, 24, 0, 1);
    frame.insert(QStringLiteral("selectionActiveStart"), 0);
    frame.insert(QStringLiteral("selectionActiveOffset"), 20);
    DocumentFixture fixture(documentScene(frame));
    QVERIFY(fixture.ready());
    QTRY_VERIFY(fixture.surface->property("windowInitialized").toBool());
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "beginTerminalSelectionAt",
        Q_ARG(QVariant, QVariant(20)), Q_ARG(QVariant, QVariant(1))));
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "extendTerminalSelectionTo",
        Q_ARG(QVariant, QVariant(20)), Q_ARG(QVariant, QVariant(5))));
    for (const int offset : {19, 10, 0}) {
        frame.insert(QStringLiteral("selectionActiveOffset"), offset);
        fixture.shell.setScene(documentScene(frame));
        QCoreApplication::processEvents();
        QVariant range;
        QVERIFY(QMetaObject::invokeMethod(fixture.surface, "terminalSelectionRangeForRow",
            Q_RETURN_ARG(QVariant, range), Q_ARG(QVariant, QVariant(offset)),
            Q_ARG(QVariant, QVariant(fixture.list->width()))));
        QVERIFY2(range.toMap().value(QStringLiteral("valid")).toBool(), "selection left its text during gravity scroll");
        QCOMPARE(range.toMap().value(QStringLiteral("start")).toInt(), 1);
        QCOMPARE(range.toMap().value(QStringLiteral("end")).toInt(), 5);
    }
    frame.insert(QStringLiteral("selectionActiveStart"), 30);
    fixture.shell.setScene(documentScene(frame));
    QCoreApplication::processEvents();
    fixture.shell.clearActions();
    QVERIFY(QMetaObject::invokeMethod(fixture.surface, "commitTerminalSelection"));
    QTRY_VERIFY(!fixture.shell.actions.isEmpty());
    const auto action = fixture.shell.actions.constLast();
    QCOMPARE(action.value(QStringLiteral("startRow")).toInt(), 0);
    QVERIFY(action.value(QStringLiteral("unshiftedRows")).toBool());
}
