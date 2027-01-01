#pragma once

#include <QColor>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>
#include <memory>

class OfficeCanvas : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString pageFormat READ pageFormat CONSTANT)
    Q_PROPERTY(bool asynchronousPages MEMBER m_asynchronousPages)
    Q_PROPERTY(QStringList sheets READ sheets NOTIFY contentChanged)
    Q_PROPERTY(QString separator READ separator NOTIFY contentChanged)
    Q_PROPERTY(int moreRows READ moreRows NOTIFY contentChanged)
    Q_PROPERTY(QString cellInfo READ cellInfo NOTIFY selectionChanged)
    Q_PROPERTY(bool searchable READ searchable NOTIFY contentChanged)
    Q_PROPERTY(int zoom READ zoom WRITE setZoom NOTIFY zoomChanged)
    Q_PROPERTY(qreal xPosition READ xPosition NOTIFY viewportChanged)
    Q_PROPERTY(qreal yPosition READ yPosition NOTIFY viewportChanged)
    Q_PROPERTY(qreal xSpan READ xSpan NOTIFY viewportChanged)
    Q_PROPERTY(qreal ySpan READ ySpan NOTIFY viewportChanged)
    Q_PROPERTY(QColor sheetBackground MEMBER m_sheetBackground NOTIFY sheetColorsChanged REQUIRED)
    Q_PROPERTY(QColor sheetText MEMBER m_sheetText NOTIFY sheetColorsChanged REQUIRED)
    Q_PROPERTY(QColor sheetHeader MEMBER m_sheetHeader NOTIFY sheetColorsChanged REQUIRED)
    Q_PROPERTY(QColor sheetLine MEMBER m_sheetLine NOTIFY sheetColorsChanged REQUIRED)
    Q_PROPERTY(QColor sheetSelection MEMBER m_sheetSelection NOTIFY sheetColorsChanged REQUIRED)
    Q_PROPERTY(QColor sheetActiveHeader MEMBER m_sheetActiveHeader NOTIFY sheetColorsChanged REQUIRED)
    Q_PROPERTY(QColor sheetAccent MEMBER m_sheetAccent NOTIFY sheetColorsChanged REQUIRED)

public:
    explicit OfficeCanvas(QQuickItem *parent = nullptr);
    ~OfficeCanvas() override;
    void paint(QPainter *painter) override;

    QString pageFormat() const;
    QStringList sheets() const;
    QString separator() const;
    int moreRows() const;
    QString cellInfo() const;
    bool searchable() const;
    int zoom() const;
    void setZoom(int percent);
    qreal xPosition() const;
    qreal yPosition() const;
    qreal xSpan() const;
    qreal ySpan() const;

    Q_INVOKABLE void clear();
    Q_INVOKABLE void resetZoom();
    Q_INVOKABLE void discardPending();
    Q_INVOKABLE bool displayCachedPage(int index);
    Q_INVOKABLE int appendChunk(const QByteArray &chunk, int total);
    Q_INVOKABLE int pageCount(const QByteArray &data) const { return data.toInt(); }
    Q_INVOKABLE void display(const QString &format, int index = -1);
    Q_INVOKABLE void scrollTo(qreal x, qreal y);
    Q_INVOKABLE bool scrollBy(qreal dx, qreal dy);
    Q_INVOKABLE void navigate(int dx, int dy, bool extend);
    Q_INVOKABLE bool find(const QString &text, bool previous);
    Q_INVOKABLE void copy();

signals:
    void sheetColorsChanged();
    void contentChanged();
    void selectionChanged();
    void zoomChanged();
    void viewportChanged();
    void loaded(bool ok);

protected:
    void updatePolish() override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData &data) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    bool m_asynchronousPages = false;
    struct State;
    std::unique_ptr<State> d;
    QColor m_sheetBackground, m_sheetText, m_sheetHeader, m_sheetLine;
    QColor m_sheetSelection, m_sheetActiveHeader, m_sheetAccent;
    void resetContent();
    void layout();
    void refreshHighlights();
    void selectText(QPoint end);
    void selectCell(QPoint cell, bool extend);
    void moveViewport(QPoint offset);
    void drawSheet(QPainter &painter);
};
