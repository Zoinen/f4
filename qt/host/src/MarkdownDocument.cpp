#include "MarkdownDocument.h"
#include "MarkdownCode.h"

#include <QDir>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <QImageReader>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocumentFragment>
#include <QTextTable>
#include <QtQuick/private/qquicktextedit_p_p.h>

#include <algorithm>

namespace {
// Never let Qt resolve a URL against the process working directory, issue a
// network request or load an image from a Markdown document's raw HTML.
class Page : public QTextDocument
{
public:
    using QTextDocument::QTextDocument;
    QVariant loadResource(int, const QUrl &) override { return {}; }
};

QImage illustration(const QString &localPath, const QString &name, qint64 &budget)
{
    const QUrl url(name);
    const QString relative = url.path();
    if (localPath.isEmpty() || !url.isRelative() || !url.authority().isEmpty()
        || relative.isEmpty() || relative.startsWith('/') || relative.contains('\\')
        || relative.contains(':') || QDir::fromNativeSeparators(localPath).startsWith("//")
        || budget <= 0)
        return {};

    const auto cleaned = QDir::cleanPath(relative);
    if (cleaned == ".." || cleaned.startsWith("../") || cleaned.contains(QChar::Null))
        return {};
    const QString directory = QFileInfo(localPath).dir().canonicalPath();
    if (directory.isEmpty())
        return {};
    const QDir base(directory);
    const QString path = QFileInfo(base.filePath(cleaned)).canonicalFilePath();
    if (path.isEmpty() || base.relativeFilePath(path).startsWith("../")
        || QDir::isAbsolutePath(base.relativeFilePath(path)) || !QFileInfo(path).isFile())
        return {};

    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize original = reader.size();
    if (original.isEmpty() || qint64(original.width()) * original.height() > 32 * 1024 * 1024)
        return {};
    const QSize size = original.boundedTo(QSize(1600, 1600)) == original
        ? original : original.scaled(1600, 1600, Qt::KeepAspectRatio);
    if (qint64(size.width()) * size.height() * 4 > budget)
        return {};
    reader.setScaledSize(size);
    const QImage image = reader.read();
    budget -= image.sizeInBytes();
    return image;
}

QString slug(QString title)
{
    static const QRegularExpression punctuation(QStringLiteral("[^\\p{L}\\p{N}\\p{M}_\\- ]"));
    return title.trimmed().toLower().remove(punctuation).replace(' ', '-');
}

void styleTable(QTextTable *table, const QColor &shade, const QColor &ink)
{
    QTextTableFormat style = table->format();
    style.setBorderCollapse(true);
    style.setBorder(1);
    style.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
    style.setBorderBrush(QColor(ink.red(), ink.green(), ink.blue(), 58));
    style.setCellPadding(7);
    style.setCellSpacing(0);
    style.setTopMargin(8);
    style.setBottomMargin(12);
    style.setWidth(QTextLength(QTextLength::PercentageLength, 100));
    table->setFormat(style);
    for (int col = 0; col < table->columns(); ++col) {
        auto cell = table->cellAt(0, col);
        auto header = cell.format();
        header.setBackground(shade);
        cell.setFormat(header);
    }
}
} // namespace

MarkdownTextEdit::MarkdownTextEdit(QQuickItem *parent)
    : QQuickTextEdit(parent), m_code(new MarkdownCode(this))
{
    // Text is inserted with QTextCursor, bypassing TextEdit.setText().
    setFlag(ItemObservesViewport);
}

QRectF MarkdownTextEdit::clipRect() const
{
    auto rect = QQuickTextEdit::clipRect();
    // Keep a small margin of text ready for wheel and touchpad movement.
    // The Flickable still clips at the actual viewport edges.
    if ((m_hasTables || m_code->isVisible()) && selectionStart() == selectionEnd()) {
        const qreal margin = rect.height() / 5;
        rect.adjust(0, -margin, 0, margin);
    }
    return rect;
}

QSGNode *MarkdownTextEdit::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *data)
{
    // Qt 6.11 resumes a partial repaint at the first retained text node.
    // Its backwards block iterator stops at a table frame, leaving the
    // paragraphs above it blank. A partial selection repaint can also append
    // duplicate table headers. Rebuild just the visible nodes from the
    // existing layout, discarding the old viewport's coverage as well.
    if (m_hasTables) {
        auto *d = QQuickTextEditPrivate::get(this);
        if (d->updateType == QQuickTextEditPrivate::UpdatePaintNode
                || d->updateType == QQuickTextEditPrivate::UpdateAll) {
            d->renderedRegion = {};
            d->updateType = QQuickTextEditPrivate::UpdateAll;
        }
    }
    return QQuickTextEdit::updatePaintNode(oldNode, data);
}

struct MarkdownDocument::Prepared {
    QVariantList headings, links;
    QList<int> headingPositions;
    QHash<QString, int> anchors;
    QList<Line> sourcePositions;
    QList<Picture> pictures;
    QHash<QUrl, QImage> resources;
    QList<MarkdownCode::Fence> fences;
    QSharedPointer<Page> document{new Page, &QObject::deleteLater};
    bool hasTables = false;
    QColor ink, shadeColor;
    int fontSize = 0;
    QPointer<MarkdownTextEdit> editor;

    void parse(const QString &source, const QString &localPath, const QFont &font, const QString &mono,
               const QColor &text, const QColor &accent, const QColor &shade, const std::atomic_bool &cancelled);
};

MarkdownDocument::~MarkdownDocument() { resetPreview(); }

void MarkdownDocument::resetPreview()
{
    if (m_cancelled) *m_cancelled = true;
    m_preview.clear();
}

int MarkdownDocument::appendChunk(const QByteArray &chunk, int total)
{
    if (chunk.isEmpty() || total <= 0 || total > (64 << 20) || m_preview.size() + chunk.size() > total)
        return -1;
    m_preview.append(chunk);
    return int(m_preview.size());
}

void MarkdownDocument::load(QQuickTextDocument *target, const QString &source,
                            const QString &localPath, const QFont &font, const QString &mono,
                            const QColor &text, const QColor &accent, const QColor &shade, bool preview)
{
    if (!target || !target->textDocument()) return;
    if (m_cancelled) *m_cancelled = true;
    m_cancelled = std::make_shared<std::atomic_bool>(false);
    if (!preview) {
        auto page = std::make_shared<Prepared>();
        page->parse(source, localPath, font, mono, text, accent, shade, *m_cancelled);
        publish(target, font, text, shade, page, false);
        return;
    }

    // File reads, image decoding and rich-text parsing can outlive a hover.
    // The worker never references a QQuickItem or the live editor document.
    auto *watcher = new QFutureWatcher<std::shared_ptr<Prepared>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this,
            [this, watcher, target = QPointer(target), font, text, shade, cancelled = m_cancelled] {
        watcher->deleteLater();
        if (target && !*cancelled)
            publish(target, font, text, shade, watcher->result(), true);
    });
    watcher->setFuture(QtConcurrent::run([bytes = m_preview, owner = thread(), localPath, font, mono, text, accent,
                                          shade, cancelled = m_cancelled] {
        auto page = std::make_shared<Prepared>();
        if (!*cancelled)
            page->parse(QString::fromUtf8(bytes), localPath, font, mono, text, accent, shade, *cancelled);
        // QTextDocumentFragment lazily creates a layout when inserted. Transfer
        // ownership of the source before constructing the fragment on the GUI.
        page->document->moveToThread(owner);
        return page;
    }));
}

void MarkdownDocument::Prepared::parse(const QString &source, const QString &localPath, const QFont &font,
                                       const QString &mono, const QColor &text, const QColor &accent,
                                       const QColor &shade, const std::atomic_bool &cancelled)
{
    Page &parsed = *document;
    parsed.setUndoRedoEnabled(false);
    parsed.setLayoutEnabled(false);
    parsed.setDefaultFont(font);
    parsed.setMarkdown(source, QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub)
                                   | QTextDocument::MarkdownNoHTML);

    // Work backwards when replacing image objects so later offsets stay valid.
    QList<QTextFragment> images;
    for (auto block = parsed.begin(); block.isValid(); block = block.next()) {
        if (cancelled) return;
        for (auto it = block.begin(); !it.atEnd(); ++it)
            if (it.fragment().charFormat().isImageFormat())
                images.append(it.fragment());
    }
    qint64 budget = 32 * 1024 * 1024;
    for (auto it = images.crbegin(); it != images.crend(); ++it) {
        if (cancelled) return;
        QTextCursor cursor(&parsed);
        cursor.setPosition(it->position());
        cursor.setPosition(it->position() + it->length(), QTextCursor::KeepAnchor);
        auto format = it->charFormat().toImageFormat();
        const QImage image = illustration(localPath, format.name(), budget);
        if (image.isNull()) {
            const QString alt = format.stringProperty(QTextFormat::ImageAltText);
            QTextCharFormat fallback;
            fallback.setFontItalic(true);
            cursor.insertText(alt.isEmpty() ? MarkdownDocument::tr("[Image]") : alt, fallback);
        } else {
            const QUrl resource(QStringLiteral("f4-image:%1").arg(it->position()));
            resources.insert(resource, image);
            format.setName(resource.toString());
            format.setWidth(image.width());
            format.setHeight(image.height());
            cursor.setCharFormat(format);
        }
    }

    // Style the parsed document while its layout is disabled. Publish the
    // finished fragment once so TextEdit never lays out the unstyled page.
    QTextCursor transaction(&parsed);
    transaction.beginEditBlock();
    const int em = font.pixelSize();
    QTextCharFormat monospace;
    monospace.setFontFamilies({mono});
    monospace.setProperty(QTextFormat::FontPixelSize, qMax(10, em - 1));
    monospace.setForeground(text);
    QSet<QTextTable *> tables;
    bool inCode = false;
    QHash<QString, int> duplicates;
    const auto lines = QStringView(source).split(u'\n');
    int line = 0;
    for (auto block = parsed.begin(); block.isValid(); block = block.next()) {
        if (cancelled) return;
        QTextCursor cursor(block);
        auto format = block.blockFormat();
        const int level = format.headingLevel();
        const bool code = format.hasProperty(QTextFormat::BlockCodeFence)
            || format.hasProperty(QTextFormat::BlockCodeLanguage);
        const bool quote = format.intProperty(QTextFormat::BlockQuoteLevel) > 0;
        auto *table = cursor.currentTable();
        if (table && !tables.contains(table)) {
            styleTable(table, shade, text);
            tables.insert(table);
        }

        const int beforeLine = line;
        const QString title = block.text().trimmed();
        if (!title.isEmpty()) {
            // Match blocks monotonically to source lines. Inline formatting,
            // list markers and tables can put several fragments on one line.
            const QString prefix = title.section(' ', 0, 0).left(40);
            while (line < lines.size() - 1 && lines.at(line).trimmed().isEmpty())
                ++line;
            for (int n = line; n < qMin<qsizetype>(lines.size(), line + 6); ++n) {
                if (lines.at(n).contains(prefix)) {
                    line = n;
                    break;
                }
            }
            sourcePositions.append({line, block.position()});
            if (!table && line + 1 < lines.size())
                ++line;
        }
        bool startsFence = false;
        if (code) {
            const auto language = format.stringProperty(QTextFormat::BlockCodeLanguage);
            // Qt discards the delimiters, including the break between two
            // adjacent fences of the same language. Check the skipped source
            // lines before merging them into the same background.
            startsFence = !inCode || fences.last().language != language;
            for (int n = beforeLine; !startsFence && n + 1 < line; ++n) {
                auto skipped = lines.at(n).trimmed();
                while (skipped.startsWith(u'>'))
                    skipped = skipped.sliced(1).trimmed();
                startsFence = skipped.startsWith(u"```") || skipped.startsWith(u"~~~");
            }
            if (startsFence)
                fences.append({block.position(), block.position(), language});
            else
                fences.last().last = block.position();
        }
        if (level) {
            const QString id = slug(title);
            int &suffix = duplicates[id];
            QString unique = id;
            while (anchors.contains(unique))
                unique = id + '-' + QString::number(++suffix);
            anchors.insert(unique, block.position());
            headingPositions.append(block.position());
            headings.append(QVariantMap{{"title", title}, {"level", level},
                                         {"position", block.position()}});
        }

        const bool gap = startsFence || (inCode && !code) || (level && block.position());
        inCode = code;
        format.setTopMargin(gap ? em * 1.25 : 0);
        format.setBottomMargin(table || code ? 0 : block.textList() ? em * .28 : em * .7);
        format.setLineHeight(code ? 128 : 138, QTextBlockFormat::ProportionalHeight);
        if (quote || code) {
            if (!code)
                format.setBackground(shade);
            format.setLeftMargin(em);
            format.setRightMargin(em);
        }
        cursor.setBlockFormat(format);
        if (code)
            continue; // Format the literal contents of each fence in one operation.
        // Snapshot spans before merging, which can coalesce adjacent fragments.
        QList<QTextFragment> fragments;
        for (auto it = block.begin(); !it.atEnd(); ++it)
            fragments.append(it.fragment());
        for (auto it = fragments.crbegin(); it != fragments.crend(); ++it) {
            const auto original = it->charFormat();
            const int start = it->position(), end = start + it->length();
            if (original.isImageFormat()) {
                const auto image = original.toImageFormat();
                pictures.append({start, QSize(int(image.width()), int(image.height()))});
                continue;
            }
            QTextCharFormat style;
            style.setForeground(text);
            if (level) {
                constexpr qreal scale[] = {1, 2, 1.55, 1.28, 1.12, 1, 1};
                style.setProperty(QTextFormat::FontPixelSize, qRound(em * scale[qBound(1, level, 6)]));
                style.setFontWeight(QFont::Bold);
            }
            if (original.fontFixedPitch() || original.hasProperty(QTextFormat::FontFamilies)) {
                style.merge(monospace);
                style.setBackground(shade);
            }
            if (original.isAnchor() && !original.anchorHref().isEmpty()) {
                style.setForeground(accent);
                style.setFontUnderline(true);
                links.append(QVariantMap{{"start", start}, {"end", end},
                                           {"href", original.anchorHref()}});
            }
            cursor.setPosition(start);
            cursor.setPosition(end, QTextCursor::KeepAnchor);
            cursor.mergeCharFormat(style);
        }
    }
    std::sort(links.begin(), links.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value("start").toInt() < b.toMap().value("start").toInt();
    });
    for (const auto &fence : std::as_const(fences)) {
        QTextCursor range(&parsed);
        range.setPosition(fence.first);
        range.setPosition(fence.last + parsed.findBlock(fence.last).length() - 1, QTextCursor::KeepAnchor);
        range.mergeCharFormat(monospace);
    }
    transaction.endEditBlock();
    hasTables = !tables.isEmpty();
}

void MarkdownDocument::publish(QQuickTextDocument *target, const QFont &font, const QColor &text,
                               const QColor &shade, const std::shared_ptr<Prepared> &prepared, bool preview)
{
    auto &page = *prepared;
    m_headings = std::move(page.headings);
    m_headingPositions = std::move(page.headingPositions);
    m_matches.clear();
    m_plain.clear();
    m_links = std::move(page.links);
    m_lines = std::move(page.sourcePositions);
    m_anchors = std::move(page.anchors);
    m_pictures = std::move(page.pictures);
    // Windows accessibility keeps the original TextEdit document even across
    // zoom and preview refreshes. Populate it in place. Parse separately so
    // the live document only ever sees validated, in-memory image resources.
    auto *doc = target->textDocument();
    m_document = doc;
    auto *editor = qobject_cast<MarkdownTextEdit *>(target->parent());
    if (editor) editor->code()->setFences(doc, {}, text, shade, font.pixelSize());
    doc->setUndoRedoEnabled(false);
    doc->clear();
    doc->setDefaultFont(font);
    doc->setDocumentMargin(0);
    QTextOption options = doc->defaultTextOption();
    options.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    options.setTabStopDistance(4 * QFontMetricsF(font).horizontalAdvance(' '));
    doc->setDefaultTextOption(options);
    for (auto it = page.resources.cbegin(); it != page.resources.cend(); ++it)
        doc->addResource(QTextDocument::ImageResource, it.key(), it.value());
    // Let the outline claim its width while the editor is still empty.
    // Otherwise opening it reflows the entire freshly inserted document.
    emit headingsChanged();
    if (preview && page.document->blockCount() > 256) {
        page.editor = editor;
        page.ink = text;
        page.shadeColor = shade;
        page.fontSize = font.pixelSize();
        appendBlocks(prepared, 0);
        return;
    }
    QTextCursor publish(doc);
    publish.beginEditBlock();
    publish.insertFragment(QTextDocumentFragment(page.document.data()));
    if (editor) {
        editor->setHasTables(page.hasTables);
        editor->code()->setFences(doc, page.fences, text, shade, font.pixelSize());
    }
    publish.endEditBlock();
    m_plain = doc->toPlainText();
    emit loaded();
}

// Keep the TextEdit's original accessible document, but yield to pointer
// events and cancellation between batches of formatted paragraphs.
void MarkdownDocument::appendBlocks(const std::shared_ptr<Prepared> &page, int position)
{
    if (!m_document || *m_cancelled) return;
    auto *source = page->document.data();
    auto block = source->findBlock(position);
    block = source->findBlockByNumber(block.blockNumber() + 192);
    // Keep tables and lists together so their structure and numbers survive.
    while (block.isValid() && (block.textList() || QTextCursor(block).currentTable()))
        block = block.next();
    const int end = block.isValid() ? block.position() : source->characterCount() - 1;
    QTextCursor range(source);
    range.setPosition(position);
    range.setPosition(end, QTextCursor::KeepAnchor);
    QTextCursor output(m_document);
    output.movePosition(QTextCursor::End);
    output.insertFragment(QTextDocumentFragment(range));
    if (end < source->characterCount() - 1) {
        if (position == 0) emit firstBlocksReady();
        QMetaObject::invokeMethod(this, [this, page, end, cancelled = m_cancelled] {
            if (!*cancelled) appendBlocks(page, end);
        }, Qt::QueuedConnection);
        return;
    }
    if (auto *editor = page->editor.data()) {
        editor->setHasTables(page->hasTables);
        editor->code()->setFences(m_document, page->fences, page->ink, page->shadeColor, page->fontSize);
    }
    m_plain = m_document->toPlainText();
    emit loaded();
}

void MarkdownDocument::layout(qreal width)
{
    if (!m_document || width <= 0)
        return;
    if (!qFuzzyCompare(width, m_document->textWidth()))
        m_document->setTextWidth(width);
    for (const auto &picture : std::as_const(m_pictures)) {
        QTextCursor cursor(m_document);
        cursor.setPosition(picture.position);
        cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
        auto format = cursor.charFormat().toImageFormat();
        const int fitted = qMin(int(width), picture.size.width());
        if (format.width() == fitted)
            continue;
        format.setWidth(fitted);
        format.setHeight(qRound(qreal(fitted) * picture.size.height() / picture.size.width()));
        cursor.setCharFormat(format);
    }
}

int MarkdownDocument::anchorPosition(const QString &fragment) const
{
    const QString id = QUrl::fromPercentEncoding(fragment.toUtf8());
    return id.isEmpty() ? 0 : m_anchors.value(slug(id), -1);
}

int MarkdownDocument::sourceLineAt(int position) const
{
    auto it = std::upper_bound(m_lines.cbegin(), m_lines.cend(), position,
                               [](int value, const Line &line) { return value < line.position; });
    return it == m_lines.cbegin() ? 0 : std::prev(it)->line;
}

int MarkdownDocument::positionForLine(int line) const
{
    auto it = std::lower_bound(m_lines.cbegin(), m_lines.cend(), line,
                               [](const Line &entry, int value) { return entry.line < value; });
    return it != m_lines.cend() ? it->position : m_lines.isEmpty() ? 0 : m_lines.last().position;
}

int MarkdownDocument::headingAt(int position) const
{
    const auto it = std::upper_bound(m_headingPositions.cbegin(), m_headingPositions.cend(), position);
    return qMax(0, int(it - m_headingPositions.cbegin()) - 1);
}

int MarkdownDocument::search(const QString &query)
{
    m_matches.clear();
    if (!query.isEmpty()) {
        qsizetype pos = 0;
        while ((pos = m_plain.indexOf(query, pos, Qt::CaseInsensitive)) >= 0) {
            m_matches.append(int(pos));
            pos += query.size();
        }
    }
    return int(m_matches.size());
}
