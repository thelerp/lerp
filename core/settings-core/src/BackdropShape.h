#pragma once

#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtQml/qqmlregistration.h>

// LerpSystem.BackdropShape: registers an item's scene bounds, corner radius,
// and opacity with the window's lerp-blur-v1 surface controller.
class BackdropShape : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(bool available READ isAvailable CONSTANT)
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(qreal radius READ radius WRITE setRadius NOTIFY radiusChanged)
    Q_PROPERTY(QString variant READ variant WRITE setVariant NOTIFY variantChanged)
    Q_PROPERTY(qreal strength READ strength WRITE setStrength NOTIFY strengthChanged)

public:
    explicit BackdropShape(QQuickItem *parent = nullptr);
    ~BackdropShape() override;

    static bool protocolAvailable();
    bool isAvailable() const { return m_available; }

    bool active() const { return m_active; }
    void setActive(bool on);

    qreal radius() const { return m_radius; }
    void setRadius(qreal r);

    QString variant() const { return m_variant; }
    void setVariant(const QString &name);
    quint32 variantCode() const { return m_variantCode; }

    qreal strength() const { return m_strength; }
    void setStrength(qreal value);

signals:
    void activeChanged();
    void radiusChanged();
    void variantChanged();
    void strengthChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData &value) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    void syncRegistration();
    void notifyHostDirty();

    bool m_available = false;
    bool m_active = true;
    qreal m_radius = 0.0;
    QString m_variant = QStringLiteral("default");
    quint32 m_variantCode = 0;
    qreal m_strength = 1.0;
    QPointer<QQuickWindow> m_registeredWindow;
};
