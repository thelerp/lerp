#pragma once

#include <QColor>
#include <QImage>
#include <QQuickItem>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

class BarGlyphItem : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY kindChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)
    Q_PROPERTY(qreal level READ level WRITE setLevel NOTIFY levelChanged)
    Q_PROPERTY(bool flag READ flag WRITE setFlag NOTIFY flagChanged)
    Q_PROPERTY(QStringList kinds READ kinds CONSTANT)
    Q_PROPERTY(bool knownKind READ knownKind NOTIFY kindChanged)

public:
    explicit BarGlyphItem(QQuickItem *parent = nullptr);
    ~BarGlyphItem() override = default;

    QString kind() const { return m_kind; }
    void setKind(const QString &kind);

    QColor color() const { return m_color; }
    void setColor(const QColor &color);

    qreal level() const { return m_level; }
    void setLevel(qreal level);

    using QQuickItem::setFlag;
    bool flag() const { return m_flag; }
    void setFlag(bool flag);

    QStringList kinds() const { return allKinds(); }
    bool knownKind() const { return m_knownKind; }

    static const QStringList &allKinds();
    static bool isKnownKind(const QString &kind);
    static QImage renderGlyph(const QString &kind,
                              int pixW,
                              int pixH,
                              const QColor &color,
                              qreal level = 3.0,
                              bool flag = false);

signals:
    void kindChanged();
    void colorChanged();
    void levelChanged();
    void flagChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *oldNode, UpdatePaintNodeData *updatePaintNodeData) override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;

private:
    QString m_kind;
    QColor m_color = QColor(Qt::white);
    qreal m_level = 3.0;
    bool m_flag = false;
    bool m_knownKind = false;
};
