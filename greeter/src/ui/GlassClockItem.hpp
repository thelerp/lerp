#pragma once

#include <QColor>
#include <QFont>
#include <QImage>
#include <QPointF>
#include <QPointer>
#include <QQuickItem>
#include <QString>

namespace lerp::greeter {

// Pure public Qt6 SceneGraph Liquid Glass clock item (zero QML, zero private Qt headers).
// Renders a soft floating drop shadow beneath GPU-refracted frosted glass numerals that
// sample the wallpaper backdrop with exact PreserveAspectCrop alignment, Snell bevel
// bending, RGB edge dispersion, and directional specular rim lighting.
class GlassClockItem final : public QQuickItem {
  Q_OBJECT
public:
  explicit GlassClockItem(QQuickItem* parent = nullptr);
  ~GlassClockItem() override;

  void setText(const QString& text);
  void setFontFamily(const QString& family);
  void setFontPixelSize(int px);
  void setFontWeight(QFont::Weight weight);
  void setLetterSpacing(qreal px);
  void setScaleUnit(qreal u);

  void setBackdropImage(const QImage& image);
  void setBackdropItem(QQuickItem* backdrop);

  void setGlassMode(bool glass);
  void setIntensity(qreal intensity);
  void setBevel(qreal bevel);
  void setTint(const QColor& tint);
  void setLightDirection(const QPointF& dir);
  void setShadowOffsetY(qreal offsetY);
  void setShadowOpacity(qreal glassOpacity, qreal solidOpacity = 0.12);

  // Tight visual glyph dimensions (excluding shadow/height-field padding) for crisp layout.
  [[nodiscard]] qreal visualWidth() const noexcept { return m_visualW; }
  [[nodiscard]] qreal visualHeight() const noexcept { return m_visualH; }
  [[nodiscard]] qreal padLeft() const noexcept { return m_padX; }
  [[nodiscard]] qreal padTop() const noexcept { return m_padY; }

protected:
  void geometryChange(const QRectF& newGeo, const QRectF& oldGeo) override;
  void itemChange(ItemChange change, const ItemChangeData& value) override;
  QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* data) override;

private:
  void updateMetrics();
  void markGlyphDirty();
  void disconnectBackdrop();
  void rebuildGlyphImages(qreal dpr);
  [[nodiscard]] QFont buildFont() const;

  QString m_text;
  QString m_fontFamily;
  int m_fontPx = 138;
  QFont::Weight m_fontWeight = QFont::Bold;
  qreal m_letterSpacing = -2.5;
  qreal m_u = 1.0;

  QImage m_wallpaperImg;
  qint64 m_wallpaperKey = 0;
  QPointer<QQuickItem> m_backdrop;
  QMetaObject::Connection m_bdWConn;
  QMetaObject::Connection m_bdHConn;
  QMetaObject::Connection m_bdScaleConn;
  QMetaObject::Connection m_bdXConn;
  QMetaObject::Connection m_bdYConn;

  bool m_glassMode = true;
  qreal m_intensity = 0.46;
  qreal m_bevel = 4.8;
  QColor m_tint = Qt::white;
  QPointF m_lightDir{-0.6, -0.8};
  qreal m_shadowOffsetY = 8.0;
  qreal m_glassShadowOpacity = 0.22;
  qreal m_solidShadowOpacity = 0.12;

  qreal m_visualW = 0.0;
  qreal m_visualH = 0.0;
  qreal m_padX = 36.0;
  qreal m_padY = 36.0;
  qreal m_inkOffsetX = 0.0;
  qreal m_inkOffsetY = 0.0;

  bool m_glyphDirty = true;
  qreal m_cachedDpr = 0.0;
  QImage m_maskImg;
  QImage m_hmapImg;
  QImage m_shadowImg;
};

} // namespace lerp::greeter
