#pragma once

#include <QQuickItem>
#include <QTextBlock>

// A fence is a sequence of QTextBlocks, including empty lines. Positions
// refer to the unmodified text so search, selection and source links agree.
class MarkdownCode : public QQuickItem
{
public:
    struct Fence {
        int first;
        int last;
        QString language;
    };

    explicit MarkdownCode(QQuickItem *editor);
    void setFences(QTextDocument *document, const QList<Fence> &fences,
                   const QColor &text, const QColor &shade, int em);

protected:
    void itemChange(ItemChange change, const ItemChangeData &data) override;
    QSGNode *updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *) override;

private:
    struct Range { QTextBlock first, last; };
    QList<Range> m_ranges;
    QColor m_shade;
    qreal m_padding = 0;
};
