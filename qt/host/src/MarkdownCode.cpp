#include "MarkdownCode.h"

#include <QAbstractTextDocumentLayout>
#include <QQuickWindow>
#include <QSGSimpleRectNode>
#include <QSet>
#include <QTextDocument>
#include <QTextLayout>
#include <utility>

namespace {
// Only foreground colours change. Leaving the underlying character runs
// intact keeps wrapping, copying and mouse selection independent of tokens.
struct TokenStyle : QTextCharFormat {
    TokenStyle(QRgb color) { setForeground(QColor(color)); }
};

struct Palette {
    TokenStyle comment, keyword, string, number, name, function;
};

enum class Language { Plain, Generic, Json, Python, Shell, Sql, Markup, Config, Http };

Language languageFor(QString name, QTextBlock first, const QTextBlock &last)
{
    name = name.toLower();
    if (name == "text" || name == "txt" || name == "plain" || name == "plaintext" || name == "nohighlight")
        return Language::Plain;
    if (name == "json" || name == "jsonc" || name == "json5")
        return Language::Json;
    if (name == "python" || name == "py" || name == "python3" || name == "ruby" || name == "rb")
        return Language::Python;
    if (name == "sh" || name == "bash" || name == "shell" || name == "zsh"
        || name == "powershell" || name == "ps1" || name == "pwsh" || name == "console")
        return Language::Shell;
    if (name == "sql" || name == "postgresql" || name == "mysql")
        return Language::Sql;
    if (name == "html" || name == "xml" || name == "svg")
        return Language::Markup;
    if (name == "yaml" || name == "yml" || name == "toml" || name == "ini")
        return Language::Config;
    if (name == "http" || name == "https")
        return Language::Http;
    if (name.isEmpty()) {
        while (first.isValid() && first != last && first.text().trimmed().isEmpty())
            first = first.next();
        const auto line = first.text().trimmed();
        if (line.startsWith('<')) return Language::Markup;
        if (line.startsWith('{') || line.startsWith('[')) return Language::Json;
        if (line.startsWith("#!") || line.startsWith("$ ") || line.startsWith("curl "))
            return line.contains("python") ? Language::Python : Language::Shell;
        if (line.startsWith("def ") || line.startsWith("from ") || line.startsWith("# ")
            || (line.startsWith("import ") && !line.contains(" from ")))
            return Language::Python;
        if (line.startsWith("select ", Qt::CaseInsensitive) || line.startsWith("create table ", Qt::CaseInsensitive)
            || line.startsWith("insert into ", Qt::CaseInsensitive) || line.startsWith("update ", Qt::CaseInsensitive))
            return Language::Sql;
        if (line.startsWith("GET ") || line.startsWith("POST ") || line.startsWith("HTTP/"))
            return Language::Http;
    }
    return Language::Generic;
}

bool word(QChar c)
{
    return c == u'_' || c.isLetterOrNumber();
}

// One forward scan per fence. Carry multiline strings and comments between
// lines, but never across a closing fence.
class Lexer
{
public:
    Lexer(Language language, const Palette &colors) : lang(language), palette(colors) {}

    void highlight(QTextBlock block)
    {
        const QString text = block.text();
        const QStringView line(text);
        const qsizetype size = line.size();
        QList<QTextLayout::FormatRange> spans;
        const auto add = [&](qsizetype start, qsizetype end, const QTextCharFormat &format) {
            spans.append({int(start), int(end - start), format});
        };
        const auto at = [&](qsizetype i) { return i < size ? line.at(i) : QChar(); };
        const auto next = [&](qsizetype i) {
            while (i < size && line.at(i).isSpace()) ++i;
            return at(i);
        };
        const bool shell = lang == Language::Shell;
        const bool markup = lang == Language::Markup;
        const bool hashComment = shell || lang == Language::Python || lang == Language::Config;
        bool first = true;
        for (qsizetype i = 0; i < size;) {
            const qsizetype start = i;
            const auto c = line.at(i);
            const auto rest = line.sliced(i);
            if (closing.isEmpty()) {
                if (c.isSpace()) {
                    ++i;
                    continue;
                }
                if ((hashComment && c == u'#') || (lang == Language::Sql && rest.startsWith(u"--"))
                    || (!hashComment && !markup && lang != Language::Http && rest.startsWith(u"//"))) {
                    add(i, size, palette.comment);
                    break;
                }
                if (markup && rest.startsWith(u"<!--")) {
                    closing = u"-->";
                    i += 4;
                } else if (!hashComment && !markup && rest.startsWith(u"/*")) {
                    closing = u"*/";
                    i += 2;
                } else if (lang == Language::Python && (rest.startsWith(u"\"\"\"") || rest.startsWith(u"'''"))) {
                    closing = c == u'"' ? QStringView(u"\"\"\"") : QStringView(u"'''");
                    i += 3;
                } else if (c == u'"' || c == u'\'' || c == u'`') {
                    ++i;
                    while (i < size) {
                        const auto ch = line.at(i++);
                        if (ch == u'\\' && i < size) ++i;
                        else if (ch == c) break;
                    }
                    add(start, i, next(i) == u':' ? palette.name : palette.string);
                } else if (c.isDigit() || (c == u'-' && at(i + 1).isDigit())) {
                    if (c == u'-') ++i;
                    if (lang == Language::Json) {
                        while (at(i).isDigit()) ++i;
                        if (at(i) == u'.') {
                            ++i;
                            while (at(i).isDigit()) ++i;
                        }
                        if (at(i) == u'e' || at(i) == u'E') {
                            ++i;
                            if (at(i) == u'-' || at(i) == u'+') ++i;
                            while (at(i).isDigit()) ++i;
                        }
                    } else {
                        while (i < size && (word(line.at(i)) || line.at(i) == u'.')) ++i;
                    }
                    add(start, i, palette.number);
                } else if (word(c) || c == u'$') {
                    ++i;
                    while (i < size && (word(line.at(i)) || ((shell || lang == Language::Http
                            || lang == Language::Config) && line.at(i) == u'-'))) ++i;
                    const auto token = line.sliced(start, i - start);
                    const auto after = next(i);
                    if (after == u':' || c == u'$' || (after == u'=' && (shell || markup || lang == Language::Config)))
                        add(start, i, palette.name);
                    else if ((markup && start > 0 && (line[start - 1] == u'<' || line[start - 1] == u'/'))
                             || (lang == Language::Sql ? sql.contains(token.toString().toLower()) : keywords.contains(token)))
                        add(start, i, palette.keyword);
                    else if (after == u'(' || (first && (shell || lang == Language::Http)))
                        add(start, i, palette.function);
                } else {
                    ++i;
                }
            }
            if (!closing.isEmpty()) {
                const qsizetype end = line.indexOf(closing, i);
                i = end < 0 ? size : end + closing.size();
                add(start, i, closing.endsWith(u'/') || closing.endsWith(u'>') ? palette.comment : palette.string);
                if (end >= 0)
                    closing = {};
            }
            first = false;
        }
        if (!spans.isEmpty())
            block.layout()->setFormats(spans);
    }

private:
    const Language lang;
    const Palette &palette;
    QStringView closing;
    static const QSet<QStringView> keywords, sql;
};

const QSet<QStringView> Lexer::keywords {
    u"true", u"false", u"null", u"nil", u"undefined", u"True", u"False", u"None",
    u"if", u"else", u"elif", u"then", u"fi", u"for", u"in", u"of", u"while", u"do", u"done",
    u"break", u"continue", u"switch", u"case", u"default", u"match", u"try", u"except", u"finally",
    u"catch", u"throw", u"raise", u"return", u"yield", u"pass", u"with", u"as", u"is", u"and", u"or",
    u"not", u"lambda", u"async", u"await", u"import", u"from", u"export", u"package", u"include",
    u"using", u"namespace", u"class", u"struct", u"interface", u"enum", u"extends", u"implements",
    u"new", u"delete", u"this", u"self", u"public", u"private", u"protected", u"static", u"virtual",
    u"override", u"final", u"const", u"constexpr", u"let", u"var", u"val", u"auto", u"def", u"function",
    u"func", u"fn", u"pub", u"mut", u"use", u"impl", u"type", u"typedef", u"template", u"typename",
    u"void", u"bool", u"int", u"long", u"double", u"float", u"char", u"string", u"str",
    u"go", u"defer", u"range", u"chan", u"map", u"make", u"property", u"readonly", u"signal"
};
const QSet<QStringView> Lexer::sql {
    u"select", u"insert", u"into", u"update", u"delete", u"from", u"where", u"order", u"group",
    u"by", u"having", u"limit", u"offset", u"as", u"with", u"distinct", u"join", u"left", u"right",
    u"inner", u"outer", u"on", u"and", u"or", u"not", u"null", u"is", u"in", u"like", u"true",
    u"false", u"create", u"table", u"index", u"alter", u"drop", u"values", u"set", u"union", u"all"
};
} // namespace

MarkdownCode::MarkdownCode(QQuickItem *editor) : QQuickItem(editor)
{
    setObjectName("markdownCodeBackground");
    setFlag(ItemHasContents);
    setZ(-1);
    setVisible(false);
    const auto resize = [this, editor] {
        setSize(editor->size());
        update();
    };
    connect(editor, &QQuickItem::widthChanged, this, resize);
    connect(editor, &QQuickItem::heightChanged, this, resize);
}

void MarkdownCode::setFences(QTextDocument *document, const QList<Fence> &fences,
                             const QColor &text, const QColor &shade, int em)
{
    m_ranges.clear();
    m_shade = shade;
    m_padding = em * .375;
    static const Palette dark{0x9aaaad, 0xd5a2ff, 0x9ed89a, 0xffbd80, 0x87cbff, 0xf3da91};
    static const Palette light{0x536e62, 0x76359a, 0x1c6b36, 0xa54209, 0x005696, 0x754d00};
    const Palette &colors = text.lightness() > 128 ? dark : light;
    for (const auto &fence : fences) {
        const auto first = document->findBlock(fence.first);
        const auto last = document->findBlock(fence.last);
        m_ranges.append({first, last});
        const auto language = languageFor(fence.language, first, last);
        if (language == Language::Plain)
            continue;
        Lexer lexer(language, colors);
        for (auto block = first; block.isValid(); block = block.next()) {
            lexer.highlight(block);
            if (block == last)
                break;
        }
    }
    setVisible(!m_ranges.isEmpty());
    update();
}

void MarkdownCode::itemChange(ItemChange change, const ItemChangeData &data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemDevicePixelRatioHasChanged)
        update();
}

QSGNode *MarkdownCode::updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *)
{
    delete oldNode;
    auto *root = new QSGNode;
    const qreal dpr = window()->effectiveDevicePixelRatio();
    const auto snap = [dpr](qreal value) { return qRound64(value * dpr) / dpr; };
    // This layer is retained during scrolling and selection. Its geometry
    // only changes when the document is replaced or reflowed.
    for (const auto &range : std::as_const(m_ranges)) {
        if (!range.first.isValid() || !range.last.isValid())
            continue;
        auto *layout = range.first.document()->documentLayout();
        const qreal top = snap(layout->blockBoundingRect(range.first).top() - m_padding);
        const qreal bottom = snap(layout->blockBoundingRect(range.last).bottom() + m_padding);
        // Fenced lines can extend past the page in a horizontal scroller.
        qreal right = width();
        const qreal margin = range.first.blockFormat().rightMargin();
        for (auto block = range.first; block.isValid(); block = block.next()) {
            right = qMax(right, block.layout()->boundingRect().right() + margin);
            if (block == range.last)
                break;
        }
        root->appendChildNode(new QSGSimpleRectNode(QRectF(0, top, snap(right), bottom - top), m_shade));
    }
    return root;
}
