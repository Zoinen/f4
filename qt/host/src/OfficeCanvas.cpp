#include "OfficeCanvas.h"

#include <QBuffer>
#include <QCache>
#include <QSGRectangleNode>
#include <QClipboard>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QPainter>
#include <QQuickWindow>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>
#if defined(QT_PDF_LIB)
#include <QPdfDocument>
#endif
#include <algorithm>
#include <array>
#include <cmath>

namespace {
constexpr int maxBytes = 64 * 1024 * 1024;
constexpr int columns = 16384;
qint64 key(QPoint cell) { return qint64(cell.y()) * columns + cell.x(); }
QPoint point(qint64 k) { return QPoint(int(k % columns), int(k / columns)); }

QString columnName(int index)
{
    QString name;
    do {
        name.prepend(QChar(u'A' + index % 26));
        index = index / 26 - 1;
    } while (index >= 0);
    return name;
}

// The page stays in its existing texture while only the selection changes.
// Reuse the scene graph rectangles, including on the software backend.
class SelectionLayer final : public QQuickItem {
public:
    explicit SelectionLayer(QQuickItem *parent) : QQuickItem(parent) {
        setFlag(ItemHasContents);
        setObjectName(QStringLiteral("officeHighlights"));
    }
    QList<QRectF> rects;
    QSGNode *updatePaintNode(QSGNode *root, UpdatePaintNodeData *) override {
        // The software backend needs a transform node here to propagate
        // the canvas origin to the rectangle nodes below the toolbar.
        if (!root) root = new QSGTransformNode;
        auto *node = root->firstChild();
        for (const auto &rect : std::as_const(rects)) {
            if (!node) {
                auto *line = window()->createRectangleNode();
                line->setColor(QColor(48, 132, 250, 85));
                root->appendChildNode(line);
                node = line;
            }
            static_cast<QSGRectangleNode *>(node)->setRect(rect);
            node = node->nextSibling();
        }
        while (node) {
            auto *next = node->nextSibling();
            root->removeChildNode(node);
            delete node;
            node = next;
        }
        return root;
    }
};

#if defined(QT_PDF_LIB)
// Qt PDF may return one rectangle per line, word or individual glyph.
// Resolve the row before the horizontal position, otherwise dragging past
// the end of a short line jumps to a longer line in another paragraph.
struct TextLine {
    QRectF bounds;
    QList<QRectF> runs;

    QPointF nearest(qreal x) const {
        const auto distance = [x](const QRectF &r) {
            return qAbs(x - qBound(r.left(), x, r.right()));
        };
        const auto &run = *std::min_element(runs.cbegin(), runs.cend(),
            [&](const QRectF &a, const QRectF &b) { return distance(a) < distance(b); });
        return {qBound(run.left(), x, run.right()), run.center().y()};
    }
};

QList<TextLine> textLines(const QList<QPolygonF> &regions)
{
    QList<QRectF> runs;
    runs.reserve(regions.size());
    for (const auto &region : regions) {
        const auto rect = region.boundingRect();
        if (!rect.isEmpty()) runs.append(rect);
    }
    std::sort(runs.begin(), runs.end(), [](const QRectF &a, const QRectF &b) {
        return a.top() < b.top();
    });
    QList<TextLine> lines;
    for (const auto &run : std::as_const(runs)) {
        if (lines.isEmpty() || lines.last().bounds.bottom() - run.top()
                < 0.5 * qMin(run.height(), lines.last().bounds.height())) {
            lines.append(TextLine{run, {run}});
        } else {
            auto &line = lines.last();
            line.bounds |= run;
            line.runs.append(run);
        }
    }
    return lines;
}
#endif

struct PageLayout {
    QSize viewport;
    qreal dpr;
    bool fit;
    int zoom;

    QSize target(QSizeF points) {
        if (points.isEmpty() || viewport.isEmpty()) return {};
        const double actualSize = dpr * 96. / 72.;
        const double margin = qRound(24 * dpr);
        const double fitted = std::min((viewport.width() - margin) / points.width(),
                                       (viewport.height() - margin) / points.height());
        const double scale = std::min({fit ? fitted : actualSize * zoom / 100.,
            8192. / qMax(points.width(), points.height()),
            std::sqrt(16000000. / (points.width() * points.height()))});
        if (fit) zoom = qMax(1, qRound(100. * scale / actualSize));
        return (points * qMax(0., scale)).toSize().expandedTo(QSize(1, 1));
    }
};

struct DecodedPage {
    QSizeF points;
    QImage image, raster;
    QString text;
#if defined(QT_PDF_LIB)
    QList<TextLine> lines;
#endif
};

// Keep PDFium objects and their devices on the thread that creates them.
// Only implicitly shared image, text and geometry data cross the boundary.
DecodedPage decodePage(const QByteArray &bytes, const QString &format, PageLayout layout)
{
    DecodedPage page;
#if defined(QT_PDF_LIB)
    if (format == "page") {
        QBuffer buffer;
        buffer.setData(bytes);
        buffer.open(QIODevice::ReadOnly);
        QPdfDocument pdf;
        pdf.load(&buffer);
        if (pdf.pageCount() != 1) return {};
        page.points = pdf.pagePointSize(0);
        const auto text = pdf.getAllText(0);
        page.text = text.text();
        page.lines = textLines(text.bounds());
        page.image = pdf.render(0, layout.target(page.points));
    }
#endif
    if (format == "image") {
        page.raster = QImage::fromData(bytes, "PNG");
        page.points = QSizeF(page.raster.size()) / 2.; // 144 dpi fallback
        page.image = page.raster.scaled(layout.target(page.points), Qt::IgnoreAspectRatio,
                                        Qt::SmoothTransformation);
    }
    return page;
}

struct Cell {
    QString text, formula;
    int style = 0;
};
struct Style {
    QColor text, fill;
    bool bold = false, italic = false;
    QString alignment;
};

// Excel may specify just a font (often black) or just a cell fill. Keep the
// workbook ink when legible, then try the theme ink on the actual background.
QColor cellInk(QColor background, QColor theme, QColor workbook = {})
{
    static const auto linear = [] {
        std::array<double, 256> values;
        for (int i = 0; i < 256; ++i) {
            const double c = i / 255.;
            values[i] = c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4);
        }
        return values;
    }();
    const auto luminance = [](QColor c) {
        return .2126 * linear[c.red()] + .7152 * linear[c.green()] + .0722 * linear[c.blue()];
    };
    const double bg = luminance(background) + .05;
    const auto readable = [&](QColor ink) {
        const double fg = luminance(ink) + .05;
        return qMax(bg, fg) >= 4.5 * qMin(bg, fg);
    };
    if (workbook.isValid() && readable(workbook))
        return workbook;
    if (readable(theme))
        return theme;
    return bg / .05 > 1.05 / bg ? Qt::black : Qt::white;
}

struct Sheet {
    QStringList names;
    QString separator;
    bool more = false;
    int rows = 1, cols = 1, frozenRows = 0, frozenCols = 0;
    QMap<qint64, Cell> cells;
    QHash<int, Style> styles;
    QHash<int, qreal> widths;
    QHash<qint64, QRect> merges;
    QRect range(QPoint pos) const { return merges.value(key(pos), QRect(pos, pos)); }
};

std::shared_ptr<Sheet> decodeSheet(const QByteArray &bytes)
{
    const auto json = QJsonDocument::fromJson(bytes).object();
    const auto names = json.value("Sheets").toArray();
    const auto cells = json.value("Cells").toArray();
    if (names.isEmpty() || cells.size() > 500000)
        return {};
    auto sheet = std::make_shared<Sheet>();
    sheet->separator = json.value("Separator").toString();
    sheet->more = json.value("More").toBool();
    for (const auto name : names)
        sheet->names.append(name.toString());
    sheet->rows = qBound(1, json.value("Rows").toInt(), 1048576);
    sheet->cols = qBound(1, json.value("Cols").toInt(), columns);
    sheet->frozenRows = qBound(0, json.value("FreezeRows").toInt(), sheet->rows - 1);
    sheet->frozenCols = qBound(0, json.value("FreezeCols").toInt(), sheet->cols - 1);
    const auto widths = json.value("Widths").toObject();
    for (auto it = widths.begin(); it != widths.end(); ++it)
        sheet->widths.insert(it.key().toInt(), qBound(4., it.value().toDouble(), 100.));
    const auto styles = json.value("Styles").toObject();
    for (auto it = styles.begin(); it != styles.end(); ++it) {
        const auto s = it.value().toObject();
        auto color = [&s](const QString &field) {
            const QString hex = s.value(field).toString();
            return hex.size() >= 6 ? QColor("#" + hex.right(6)) : QColor();
        };
        sheet->styles.insert(it.key().toInt(), {color("Color"), color("Fill"),
            s.value("Bold").toBool(), s.value("Italic").toBool(), s.value("Align").toString()});
    }
    for (const auto entry : cells) {
        const auto c = entry.toObject();
        const QPoint pos(c.value("C").toInt(), c.value("R").toInt());
        if (pos.x() < 0 || pos.x() >= sheet->cols || pos.y() < 0 || pos.y() >= sheet->rows)
            return {};
        sheet->cells.insert(key(pos), {c.value("V").toString(), c.value("F").toString(), c.value("S").toInt()});
    }
    int budget = 500000;
    for (const auto entry : json.value("Merges").toArray()) {
        const auto m = entry.toArray();
        if (m.size() != 4)
            return {};
        const QRect rect(QPoint(m[1].toInt(), m[0].toInt()), QPoint(m[3].toInt(), m[2].toInt()));
        if (!rect.isValid() || rect.left() < 0 || rect.top() < 0
            || rect.right() >= sheet->cols || rect.bottom() >= sheet->rows)
            return {};
        if (qint64(rect.width()) * rect.height() > budget)
            continue;
        budget -= rect.width() * rect.height();
        for (int r = rect.top(); r <= rect.bottom(); ++r)
            for (int c = rect.left(); c <= rect.right(); ++c)
                sheet->merges.insert(key({c, r}), rect);
    }
    return sheet;
}
} // namespace

// Geometry uses integer device pixels, including scroll offsets and the
// widths of frozen columns. The item itself is aligned by OfficeSurface.
struct OfficeCanvas::State {
    int generation = 0, zoom = 100;
    bool fit = true, pendingSelection = false;
    QPoint selectionEnd;
    SelectionLayer *overlay = nullptr;
    QCache<int, QByteArray> pages{12 << 20};
    QByteArray bytes;
    std::shared_ptr<Sheet> sheet;
    void releaseSheet() {
        // Destroying hundreds of thousands of cells on a hover can take
        // longer than drawing the next grid. No scene objects live in Sheet.
        if (sheet && sheet->cells.size() > 16384) {
            QThreadPool::globalInstance()->start([old = std::move(sheet)]() mutable { old.reset(); });
        } else {
            sheet.reset();
        }
    }
    QImage image, raster;
#if defined(QT_PDF_LIB)
    QBuffer buffer;
    QPdfDocument pdf;
    QList<TextLine> lines;
    QPointF selectionAnchor;

    // Hover never needs a live copy. Open it only for interaction on this page.
    QPdfDocument &interactivePdf() {
        if (!buffer.isOpen() && !buffer.data().isEmpty()) {
            buffer.open(QIODevice::ReadOnly);
            pdf.load(&buffer);
        }
        return pdf;
    }

    QPointF textPoint(QPoint pos) const {
        const QPointF pt = QPointF(pos - origin()) / scale();
        if (lines.isEmpty()) return pt;
        if (pt.y() < lines.first().bounds.top())
            return lines.first().nearest(lines.first().bounds.left());
        if (pt.y() > lines.last().bounds.bottom())
            return lines.last().nearest(lines.last().bounds.right());
        const auto distance = [y = pt.y()](const TextLine &line) {
            return qAbs(y - qBound(line.bounds.top(), y, line.bounds.bottom()));
        };
        const auto line = std::min_element(lines.cbegin(), lines.cend(),
            [&](const TextLine &a, const TextLine &b) { return distance(a) < distance(b); });
        return line->nearest(pt.x());
    }
#endif
    QString pageText, selectedText, lastSearch;
    QList<QPolygonF> highlights;
    int match = -1;
    QSizeF points;
    qreal dpr = 1;
    QSize viewport, content;
    QPoint offset, anchor, current, press;
    QList<int> edges;
    int header = 0, line = 1, frozenRows = 0, frozenCols = 0;
    int resizing = -1, initialWidth = 0;
    int px(qreal value) const { return qRound(value * dpr); }
    int scaled(qreal value) const { return px(value * zoom / 100.); }
    int left(int c) const { return header + edges[c] - (c < frozenCols ? 0 : offset.x()); }
    int top(int r) const { return (r + 1) * line - (r < frozenRows ? 0 : offset.y()); }
    int colAt(int x) const {
        x -= header;
        if (x >= edges[frozenCols])
            x += offset.x();
        return qBound(0, int(std::upper_bound(edges.begin(), edges.end(), x) - edges.begin()) - 1, sheet->cols - 1);
    }
    int rowAt(int y) const {
        y -= line;
        if (y >= line * frozenRows)
            y += offset.y();
        return qBound(0, y / line, sheet->rows - 1);
    }
    QPoint origin() const {
        return QPoint(std::max(0, (viewport.width() - image.width()) / 2),
                      std::max(0, (viewport.height() - image.height()) / 2)) - offset;
    }
    qreal scale() const { return image.width() / qMax(1., points.width()); }
};

OfficeCanvas::OfficeCanvas(QQuickItem *parent) : QQuickPaintedItem(parent), d(new State)
{
    connect(this, &OfficeCanvas::sheetColorsChanged, this, [this] {
        if (d->sheet)
            update();
    });
    setAcceptedMouseButtons(Qt::LeftButton);
    d->overlay = new SelectionLayer(this);
    setClip(true);
}
OfficeCanvas::~OfficeCanvas() { d->releaseSheet(); }

QString OfficeCanvas::pageFormat() const
{
#if defined(QT_PDF_LIB)
    return QStringLiteral("page");
#else
    return QStringLiteral("image");
#endif
}
QStringList OfficeCanvas::sheets() const { return d->sheet ? d->sheet->names : QStringList(); }
QString OfficeCanvas::separator() const { return d->sheet ? d->sheet->separator : QString(); }
int OfficeCanvas::moreRows() const { return d->sheet && d->sheet->more ? d->sheet->rows : 0; }
bool OfficeCanvas::searchable() const { return d->sheet || !d->pageText.isEmpty(); }
QString OfficeCanvas::cellInfo() const
{
    if (!d->sheet)
        return {};
    const auto cell = d->sheet->cells.value(key(d->current));
    return columnName(d->current.x()) + QString::number(d->current.y() + 1)
        + QStringLiteral("    ") + (cell.formula.isEmpty() ? cell.text : "=" + cell.formula);
}
int OfficeCanvas::zoom() const { return d->zoom; }
void OfficeCanvas::setZoom(int value)
{
    value = qBound(d->sheet ? 50 : 10, value, d->sheet ? 300 : 500);
    if (value == d->zoom && !d->fit)
        return;
    const auto before = QPointF(xPosition(), yPosition());
    d->fit = false;
    d->zoom = value;
    layout();
    scrollTo(before.x(), before.y());
    emit zoomChanged();
}
qreal OfficeCanvas::xPosition() const { return double(d->offset.x()) / qMax(1, d->content.width()); }
qreal OfficeCanvas::yPosition() const { return double(d->offset.y()) / qMax(1, d->content.height()); }
qreal OfficeCanvas::xSpan() const { return qMin(1., double(d->viewport.width()) / qMax(1, d->content.width())); }
qreal OfficeCanvas::ySpan() const { return qMin(1., double(d->viewport.height()) / qMax(1, d->content.height())); }

void OfficeCanvas::resetZoom()
{
    if (d->sheet) {
        setZoom(100);
        return;
    }
    d->fit = true;
    layout();
}

void OfficeCanvas::discardPending()
{
    ++d->generation;
    d->bytes.clear();
}

void OfficeCanvas::clear()
{
    discardPending();
    d->pages.clear();
    resetContent();
    d->fit = true;
    d->zoom = 100;
    layout();
    emit zoomChanged();
    emit contentChanged();
    emit selectionChanged();
}

void OfficeCanvas::resetContent()
{
    d->pendingSelection = false;
    d->releaseSheet();
    d->image = d->raster = {};
#if defined(QT_PDF_LIB)
    d->lines.clear();
    d->pdf.close();
    d->buffer.close();
    d->buffer.setData({});
#endif
    d->offset = d->anchor = d->current = {};
    d->points = {};
    d->pageText.clear();
    d->selectedText.clear();
    d->highlights.clear();
    d->lastSearch.clear();
    d->match = d->resizing = -1;
}

int OfficeCanvas::appendChunk(const QByteArray &chunk, int total)
{
    if (chunk.isEmpty() || total <= 0 || total > maxBytes || d->bytes.size() + chunk.size() > total)
        return -1;
    d->bytes.append(chunk);
    return int(d->bytes.size());
}

bool OfficeCanvas::displayCachedPage(int index)
{
    const auto *page = d->pages.object(index);
    if (!page) return false;
    d->bytes = *page;
    display(pageFormat());
    return true;
}

void OfficeCanvas::display(const QString &format, int index)
{
    QByteArray bytes = std::move(d->bytes);
    const bool append = format == "more";
    if (format == "sheet" || append) {
        auto *watcher = new QFutureWatcher<std::shared_ptr<Sheet>>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, append, generation = d->generation] {
            watcher->deleteLater();
            if (generation != d->generation)
                return;
            auto next = watcher->result();
            if (append) {
                if (!next || !d->sheet || !d->sheet->more || next->names != d->sheet->names
                    || next->rows < d->sheet->rows || (next->more && next->rows == d->sheet->rows)
                    || (!next->cells.isEmpty() && point(next->cells.firstKey()).y() < d->sheet->rows)
                    || next->cells.size() + d->sheet->cells.size() > 500000) {
                    emit loaded(false);
                    return;
                }
                // QMap::insert(QMap &&) moves the receiver's nodes into the
                // argument. The ranges above are disjoint, so merge just the
                // incoming block instead of revisiting every row on each reply.
                next->cells.insert(std::move(d->sheet->cells));
                d->sheet->cells = std::move(next->cells);
                d->sheet->rows = next->rows;
                d->sheet->cols = qMax(next->cols, d->sheet->cols);
                d->sheet->more = next->more;
            } else {
                const bool switchMode = !d->sheet;
                resetContent();
                d->sheet = std::move(next);
                if (switchMode) {
                    d->zoom = 100;
                    emit zoomChanged();
                }
            }
            layout();
            emit contentChanged();
            emit selectionChanged();
            emit loaded(bool(d->sheet));
        });
        watcher->setFuture(QtConcurrent::run(decodeSheet, std::move(bytes)));
        return;
    }
    if (d->sheet) d->fit = true;
    const PageLayout layoutSpec{d->viewport, d->dpr, d->fit, d->zoom};
    auto publish = [this, index, bytes, generation = d->generation](DecodedPage page) {
        if (generation != d->generation) return;
        resetContent();
        d->points = page.points;
        d->image = std::move(page.image);
        d->raster = std::move(page.raster);
        d->pageText = std::move(page.text);
#if defined(QT_PDF_LIB)
        if (d->raster.isNull()) d->buffer.setData(bytes);
        d->lines = std::move(page.lines);
#endif
        layout();
        if (index >= 0 && !d->image.isNull() && bytes.size() <= d->pages.maxCost())
            d->pages.insert(index, new QByteArray(bytes), int(bytes.size()));
        emit contentChanged();
        emit selectionChanged();
        emit loaded(!d->image.isNull());
    };
    if (!m_asynchronousPages) {
        publish(decodePage(bytes, format, layoutSpec));
        return;
    }
    auto *watcher = new QFutureWatcher<DecodedPage>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [watcher, publish] {
        watcher->deleteLater();
        publish(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(decodePage, std::move(bytes), format, layoutSpec));
}

void OfficeCanvas::geometryChange(const QRectF &geometry, const QRectF &old)
{
    QQuickPaintedItem::geometryChange(geometry, old);
    if (geometry.size() != old.size())
        layout();
}
void OfficeCanvas::itemChange(ItemChange change, const ItemChangeData &data)
{
    QQuickPaintedItem::itemChange(change, data);
    if (d && (change == ItemDevicePixelRatioHasChanged || (change == ItemSceneChange && data.window)))
        layout();
}

void OfficeCanvas::layout()
{
    d->dpr = window() ? window()->effectiveDevicePixelRatio() : 1;
    d->viewport = QSize(d->px(width()), d->px(height()));
    d->content = QSize(0, 0);
    if (d->sheet) {
        const Sheet &s = *d->sheet;
        d->line = qMax(1, d->scaled(27));
        d->header = d->scaled(76);
        d->edges = {0};
        for (int c = 0; c < s.cols; ++c)
            d->edges.append(d->edges.last() + qMax(1, d->scaled(12 + s.widths.value(c, 14) * 8)));
        d->frozenCols = d->edges[s.frozenCols] + d->header < d->viewport.width() / 2 ? s.frozenCols : 0;
        d->frozenRows = d->line * (s.frozenRows + 1) < d->viewport.height() / 2 ? s.frozenRows : 0;
        d->content = QSize(d->header + d->edges.last(), (s.rows + 1) * d->line);
    } else if (!d->points.isEmpty() && !d->viewport.isEmpty()) {
        PageLayout spec{d->viewport, d->dpr, d->fit, d->zoom};
        const QSize target = spec.target(d->points);
        if (spec.zoom != d->zoom) {
            d->zoom = spec.zoom;
            emit zoomChanged();
        }
        if (d->image.size() != target) {
            if (!d->raster.isNull())
                d->image = d->raster.scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
#if defined(QT_PDF_LIB)
            else
                d->image = d->interactivePdf().render(0, target);
#endif
        }
        d->content = d->image.size();
    }
    moveViewport(d->offset);
}

void OfficeCanvas::moveViewport(QPoint pos)
{
    d->offset = QPoint(qBound(0, pos.x(), qMax(0, d->content.width() - d->viewport.width())),
                       qBound(0, pos.y(), qMax(0, d->content.height() - d->viewport.height())));
    refreshHighlights();
    emit viewportChanged();
    update();
}

void OfficeCanvas::scrollTo(qreal x, qreal y)
{
    moveViewport({qRound(x * d->content.width()), qRound(y * d->content.height())});
}
bool OfficeCanvas::scrollBy(qreal dx, qreal dy)
{
    const QPoint before = d->offset;
    moveViewport(before + QPoint(d->px(dx), d->px(dy)));
    return before != d->offset;
}

void OfficeCanvas::selectCell(QPoint pos, bool extend)
{
    if (!d->sheet)
        return;
    pos.setX(qBound(0, pos.x(), d->sheet->cols - 1));
    pos.setY(qBound(0, pos.y(), d->sheet->rows - 1));
    d->current = d->sheet->range(pos).topLeft();
    if (!extend)
        d->anchor = d->current;
    const int c = d->current.x(), r = d->current.y();
    QPoint offset = d->offset;
    if (c >= d->frozenCols) {
        const int right = d->header + d->edges[c+1] - offset.x();
        offset.rx() += qMax(0, right - d->viewport.width());
        offset.setX(qMin(offset.x(), d->edges[c] - d->edges[d->frozenCols]));
    }
    if (r >= d->frozenRows) {
        offset.ry() += qMax(0, d->top(r) + d->line - d->viewport.height());
        offset.setY(qMin(offset.y(), (r - d->frozenRows) * d->line));
    }
    moveViewport(offset);
    emit selectionChanged();
}
void OfficeCanvas::navigate(int dx, int dy, bool extend)
{
    if (!d->sheet)
        return;
    const auto range = d->sheet->range(d->current);
    if (dx == 1) dx = range.width();
    if (dy == 1) dy = range.height();
    selectCell(d->current + QPoint(dx, dy), extend);
}

bool OfficeCanvas::find(const QString &query, bool previous)
{
    const bool repeat = query == d->lastSearch;
    d->lastSearch = query;
    if (query.isEmpty()) {
        d->match = -1;
        d->highlights.clear();
        d->selectedText.clear();
        refreshHighlights();
        return false;
    }
    if (d->sheet) {
        const auto &cells = std::as_const(d->sheet->cells);
        auto it = cells.lowerBound(key(d->current));
        if (repeat && !previous && it != cells.end() && it.key() == key(d->current))
            ++it;
        if (!repeat && previous && it != cells.end() && it.key() == key(d->current))
            ++it;
        for (auto remaining = cells.size(); remaining > 0; --remaining) {
            if (previous) {
                if (it == cells.begin()) it = cells.end();
                --it;
            } else if (it == cells.end()) {
                it = cells.begin();
            }
            if (it->text.contains(query, Qt::CaseInsensitive) || it->formula.contains(query, Qt::CaseInsensitive)) {
                selectCell(point(it.key()), false);
                return true;
            }
            if (!previous) ++it;
        }
    }
#if defined(QT_PDF_LIB)
    else if (!d->pageText.isEmpty()) {
        const int start = repeat && d->match >= 0 ? d->match + (previous ? -1 : 1) : (previous ? -1 : 0);
        d->match = previous ? d->pageText.lastIndexOf(query, start, Qt::CaseInsensitive)
                            : d->pageText.indexOf(query, start, Qt::CaseInsensitive);
        if (d->match < 0 && repeat)
            d->match = previous ? d->pageText.lastIndexOf(query, -1, Qt::CaseInsensitive)
                                : d->pageText.indexOf(query, 0, Qt::CaseInsensitive);
        if (d->match < 0) {
            d->highlights.clear();
            d->selectedText.clear();
            refreshHighlights();
            return false;
        }
        const auto hit = d->interactivePdf().getSelectionAtIndex(0, d->match, int(query.size()));
        d->highlights = hit.bounds();
        d->selectedText = hit.text();
        if (hit.isValid()) {
            moveViewport((hit.boundingRectangle().center() * d->scale()).toPoint()
                         - QPoint(d->viewport.width() / 2, d->viewport.height() / 2));
            return true;
        }
        refreshHighlights();
    }
#endif
    return false;
}

void OfficeCanvas::copy()
{
    if (!d->sheet) {
        QGuiApplication::clipboard()->setText(d->selectedText.isEmpty() ? d->pageText : d->selectedText);
        return;
    }
    const QRect range(QPoint(qMin(d->anchor.x(), d->current.x()), qMin(d->anchor.y(), d->current.y())),
                      QPoint(qMax(d->anchor.x(), d->current.x()), qMax(d->anchor.y(), d->current.y())));
    if (qint64(range.width()) * range.height() > 1000000)
        return;
    const bool multiple = range.width() > 1 || range.height() > 1;
    QString text;
    for (int r = range.top(); r <= range.bottom(); ++r) {
        if (r != range.top()) text += '\n';
        for (int c = range.left(); c <= range.right(); ++c) {
            if (c != range.left()) text += '\t';
            const auto v = d->sheet->cells.value(key({c, r}));
            auto value = v.text.isEmpty() && !v.formula.isEmpty() ? "=" + v.formula : v.text;
            // A single cell is plain text. Escape a range as TSV so embedded
            // tabs and line breaks stay inside their original cells.
            if (multiple && (value.contains('\t') || value.contains('\n')
                             || value.contains('\r') || value.contains('"'))) {
                text += '"';
                text += value.replace('"', "\"\"");
                text += '"';
            } else {
                text += value;
            }
        }
    }
    QGuiApplication::clipboard()->setText(text);
}

void OfficeCanvas::mousePressEvent(QMouseEvent *e)
{
    const auto pos = (e->position() * d->dpr).toPoint();
    d->press = pos;
    if (d->sheet) {
        const int col = d->colAt(pos.x() - d->px(4));
        const int width = d->edges[col+1] - d->edges[col];
        if (pos.y() < d->line && qAbs(pos.x() - d->left(col) - width) <= d->px(5)) {
            d->resizing = col;
            d->initialWidth = width;
            setCursor(Qt::SplitHCursor);
        } else {
            selectCell({d->colAt(pos.x()), d->rowAt(pos.y())}, e->modifiers().testFlag(Qt::ShiftModifier));
        }
    } else {
        d->highlights.clear();
        d->selectedText.clear();
        d->pendingSelection = false;
#if defined(QT_PDF_LIB)
        if (!d->pageText.isEmpty() && !d->image.isNull())
            d->selectionAnchor = d->textPoint(pos);
#endif
        refreshHighlights();
    }
}

void OfficeCanvas::mouseMoveEvent(QMouseEvent *e)
{
    const auto pos = (e->position() * d->dpr).toPoint();
    if (d->sheet) {
        if (d->resizing >= 0) {
            const auto w = d->initialWidth + pos.x() - d->press.x();
            d->sheet->widths[d->resizing] = qBound(4., (w / d->dpr * 100. / d->zoom - 12) / 8, 100.);
            layout();
        } else {
            selectCell({d->colAt(pos.x()), d->rowAt(pos.y())}, true);
        }
    }
#if defined(QT_PDF_LIB)
    else if (!d->pageText.isEmpty()) {
        d->selectionEnd = pos;
        d->pendingSelection = true;
        polish();
    }
#endif
}

void OfficeCanvas::updatePolish()
{
    if (d->pendingSelection)
        selectText(d->selectionEnd);
}

void OfficeCanvas::selectText(QPoint end)
{
    d->pendingSelection = false;
#if defined(QT_PDF_LIB)
    if (d->pageText.isEmpty() || d->image.isNull()) return;
    const auto sel = d->interactivePdf().getSelection(0, d->selectionAnchor, d->textPoint(end));
    // A missed glyph in a sparse PDF run is different from returning to
    // the anchor, which produces an empty selection with valid indices.
    if (sel.startIndex() < 0 || sel.endIndex() < 0) return;
    d->highlights = sel.bounds();
    d->selectedText = sel.text();
    refreshHighlights();
#else
    Q_UNUSED(end)
#endif
}

void OfficeCanvas::refreshHighlights()
{
    auto &rects = d->overlay->rects;
    if (rects.isEmpty() && d->highlights.isEmpty()) return;
    rects.clear();
    d->overlay->setSize(size());
    const auto origin = d->origin();
    const QRect viewport(QPoint(), d->viewport);
    for (const auto &poly : std::as_const(d->highlights)) {
        const auto bounds = poly.boundingRect();
        const auto topLeft = (bounds.topLeft() * d->scale()).toPoint();
        const auto bottomRight = (bounds.bottomRight() * d->scale()).toPoint();
        const auto rect = QRect(origin + topLeft, QSize(bottomRight.x() - topLeft.x(),
            bottomRight.y() - topLeft.y())).intersected(viewport);
        if (!rect.isEmpty())
            rects.append(QRectF(QPointF(rect.topLeft()) / d->dpr, QSizeF(rect.size()) / d->dpr));
    }
    d->overlay->update();
}

void OfficeCanvas::mouseReleaseEvent(QMouseEvent *e)
{
    const QPoint pos = (e->position() * d->dpr).toPoint();
    if (!d->sheet && (d->pendingSelection || pos != d->press || !d->selectedText.isEmpty()))
        selectText(pos);
    d->resizing = -1;
    unsetCursor();
}

void OfficeCanvas::paint(QPainter *p)
{
    p->save();
    p->scale(1. / d->dpr, 1. / d->dpr);
    if (d->sheet) {
        p->fillRect(QRect(QPoint(), d->viewport), m_sheetBackground);
        drawSheet(*p);
    } else if (!d->image.isNull()) {
        // Qt PDF leaves unpainted paper transparent.
        p->fillRect(QRect(d->origin(), d->image.size()), Qt::white);
        p->drawImage(d->origin(), d->image);
    }
    p->restore();
}

void OfficeCanvas::drawSheet(QPainter &p)
{
    const Sheet &s = *d->sheet;
    const QRect selection(QPoint(qMin(d->anchor.x(), d->current.x()), qMin(d->anchor.y(), d->current.y())),
                          QPoint(qMax(d->anchor.x(), d->current.x()), qMax(d->anchor.y(), d->current.y())));
    const int frozenX = d->header + d->edges[d->frozenCols], frozenY = d->line * (d->frozenRows + 1);
    const int w = d->viewport.width(), h = d->viewport.height();
    const auto headerText = cellInk(m_sheetHeader, m_sheetText);
    const auto activeHeaderText = cellInk(m_sheetActiveHeader, m_sheetText);
    const auto selectedText = cellInk(m_sheetSelection, m_sheetText);
    QFont base = QGuiApplication::font();
    base.setPixelSize(qMax(1, d->scaled(14)));
    const int pad = d->scaled(5);
    auto label = [&](const QRect &rect, const QString &value, bool active) {
        p.fillRect(rect, m_sheetLine);
        p.fillRect(rect.adjusted(0, 0, -1, -1), active ? m_sheetActiveHeader : m_sheetHeader);
        p.setFont(base);
        p.setPen(active ? activeHeaderText : headerText);
        p.drawText(rect, Qt::AlignCenter, value);
    };
    // Paint the scrollable quadrants and the frozen bands with separate
    // clips. No iteration over invisible rows or columns, even at the end.
    for (int band = 0; band < 4; ++band) {
        const bool fixedX = band & 1, fixedY = band & 2;
        const int x = fixedX ? d->header : frozenX, y = fixedY ? d->line : frozenY;
        const int right = fixedX ? frozenX : w, bottom = fixedY ? frozenY : h;
        if (x >= right || y >= bottom)
            continue;
        const int c0 = fixedX ? 0 : d->colAt(x), r0 = fixedY ? 0 : d->rowAt(y);
        const int c1 = fixedX ? d->frozenCols : d->colAt(right - 1) + 1;
        const int r1 = fixedY ? d->frozenRows : d->rowAt(bottom - 1) + 1;
        p.setClipRect(x, y, right - x, bottom - y);
        for (int r = r0; r < r1; ++r) {
            for (int c = c0; c < c1; ++c) {
                const QRect range = s.range({c, r});
                if (c != qMax(c0, range.left()) || r != qMax(r0, range.top()))
                    continue;
                const int left = d->header + d->edges[range.left()] - (fixedX ? 0 : d->offset.x());
                const int top = (range.top() + 1) * d->line - (fixedY ? 0 : d->offset.y());
                const QRect rect(left, top, d->edges[range.right()+1] - d->edges[range.left()],
                                 d->line * range.height());
                const auto cell = s.cells.value(key(range.topLeft()));
                const auto style = s.styles.value(cell.style);
                const bool selected = selection.intersects(range);
                QColor fill = selected ? m_sheetSelection : m_sheetBackground;
                if (style.fill.isValid()) {
                    // Keep the meaning of color-coded cells visible under a range.
                    fill = style.fill;
                    if (selected) {
                        const auto tint = [](int from, int to) { return (2 * from + to) / 3; };
                        fill = QColor(tint(fill.red(), m_sheetSelection.red()),
                                      tint(fill.green(), m_sheetSelection.green()),
                                      tint(fill.blue(), m_sheetSelection.blue()));
                    }
                }
                p.fillRect(rect, m_sheetLine);
                p.fillRect(rect.adjusted(0, 0, -1, -1), fill);
                if (range.contains(d->current)) {
                    p.setPen(QPen(m_sheetAccent, 2));
                    p.drawRect(rect.adjusted(1, 1, -1, -1));
                }
                const auto value = cell.text.isEmpty() && !cell.formula.isEmpty() ? "=" + cell.formula : cell.text;
                if (value.isEmpty())
                    continue;
                auto font = base;
                font.setBold(style.bold);
                font.setItalic(style.italic);
                p.setFont(font);
                QColor ink = selected ? selectedText : m_sheetText;
                if (style.text.isValid() || style.fill.isValid())
                    ink = cellInk(fill, m_sheetText, style.text);
                p.setPen(ink);
                bool number = false;
                value.toDouble(&number);
                const auto align = style.alignment == "center" ? Qt::AlignHCenter
                    : style.alignment == "right" || (style.alignment.isEmpty() && number)
                    ? Qt::AlignRight : Qt::AlignLeft;
                p.drawText(rect.adjusted(pad, 0, -pad, 0), align | Qt::AlignVCenter | Qt::TextSingleLine, value);
            }
        }
        p.setClipRect(x, 0, right - x, d->line);
        for (int c = c0; c < c1; ++c)
            label({d->left(c), 0, d->edges[c+1] - d->edges[c], d->line}, columnName(c), c == d->current.x());
        p.setClipRect(0, y, d->header, bottom - y);
        for (int r = r0; r < r1; ++r)
            label({0, d->top(r), d->header, d->line}, QString::number(r + 1), r == d->current.y());
    }
    p.setClipping(false);
    label({0, 0, d->header, d->line}, {}, false);
    if (d->frozenCols) p.fillRect(frozenX - 1, 0, 1, h, m_sheetAccent);
    if (d->frozenRows) p.fillRect(0, frozenY - 1, w, 1, m_sheetAccent);
}
