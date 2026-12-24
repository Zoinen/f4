#pragma once

#include <QColor>
#include <QFont>
#include <QPointer>
#include <QQuickTextDocument>
#include <QVariantList>
#include <QtQmlIntegration/qqmlintegration.h>
#include <QtQuick/private/qquicktextedit_p.h>

class MarkdownCode;

class MarkdownTextEdit : public QQuickTextEdit
{
    Q_OBJECT
    QML_ELEMENT
public:
    explicit MarkdownTextEdit(QQuickItem *parent = nullptr);
    MarkdownCode *code() const { return m_code; }
    void setHasTables(bool value) { m_hasTables = value; }
    QRectF clipRect() const override;

protected:
    QSGNode *updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *data) override;

private:
    MarkdownCode *m_code;
    bool m_hasTables = false;
};

// Document formatting and navigation are independent of viewport width.
// TextEdit owns selection, text shaping, accessibility and line wrapping.
class MarkdownDocument : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantList headings READ headings NOTIFY headingsChanged)
    Q_PROPERTY(int headingCount READ headingCount NOTIFY headingsChanged)
    Q_PROPERTY(QVariantList links READ links NOTIFY loaded)
public:
    using QObject::QObject;
    QVariantList headings() const { return m_headings; }
    int headingCount() const { return int(m_headings.size()); }
    QVariantList links() const { return m_links; }

    Q_INVOKABLE void load(QQuickTextDocument *target, const QString &source,
                          const QString &localPath, const QFont &font, const QString &mono,
                          const QColor &text, const QColor &accent, const QColor &shade);
    Q_INVOKABLE int anchorPosition(const QString &fragment) const;
    Q_INVOKABLE int sourceLineAt(int position) const;
    Q_INVOKABLE int positionForLine(int line) const;
    Q_INVOKABLE int headingAt(int position) const;
    Q_INVOKABLE int search(const QString &query);
    Q_INVOKABLE int matchAt(int index) const { return m_matches.value(index, -1); }
    Q_INVOKABLE void layout(qreal width);

signals:
    void headingsChanged();
    void loaded();

private:
    QVariantList m_headings;
    QList<int> m_headingPositions;
    QList<int> m_matches;
    QVariantList m_links;
    QHash<QString, int> m_anchors;
    QString m_plain;
    struct Line { int line; int position; };
    QList<Line> m_lines;
    struct Picture { int position; QSize size; };
    QList<Picture> m_pictures;
    QPointer<QTextDocument> m_document;
};
