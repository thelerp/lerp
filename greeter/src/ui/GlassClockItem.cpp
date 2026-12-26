#include "GlassClockItem.hpp"

#include <lerp/kit/LerpKit.hpp>

#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGImageNode>
#include <QSGMaterial>
#include <QSGMaterialShader>
#include <QSGOpacityNode>
#include <QSGTexture>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

namespace lerp::greeter {

namespace {

// Must match std140 uniform block in src/shaders/glass_text.{vert,frag} byte-for-byte.
struct alignas(16) GlassTextUniforms {
  float qt_Matrix[16];     // offset 0
  float qt_Opacity;        // offset 64
  float mode;              // offset 68
  float intensity;         // offset 72
  float refractPx;         // offset 76
  float itemAndBevel[4];   // offset 80:  xy = itemSpan, z = bevel, w = hasSrc
  float srcGeom[4];        // offset 96:  xy = srcSize, zw = srcOffset
  float cropUv[4];         // offset 112: xy = cropUvOrigin, zw = cropUvSize
  float tint[4];           // offset 128: rgb = tint, a = texelsPerLogicalPx
  float lightAndTex[4];    // offset 144: xy = lightDir, zw = hmapGradStepUv
};
static_assert(sizeof(GlassTextUniforms) == 160, "GlassTextUniforms must match GLSL std140 layout");

// Fast O(W*H) 3-pass separable box blur approximating a true Gaussian on a single-channel float field.
void separableGaussianBlur(std::vector<float>& buf, int w, int h, int radius) {
  if (w <= 0 || h <= 0 || radius <= 0) return;
  const int r = std::min(radius, std::max(w, h) - 1);
  if (r <= 0) return;

  std::vector<float> tmp(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0.0f);
  const float invSpan = 1.0f / static_cast<float>(2 * r + 1);

  for (int pass = 0; pass < 3; ++pass) {
    // Horizontal pass: buf -> tmp
    for (int y = 0; y < h; ++y) {
      const float* row = buf.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
      float* out = tmp.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);

      float acc = row[0] * static_cast<float>(r + 1);
      for (int i = 1; i <= r; ++i) {
        acc += row[std::min(i, w - 1)];
      }
      for (int x = 0; x < w; ++x) {
        out[x] = acc * invSpan;
        const int addIdx = std::min(x + r + 1, w - 1);
        const int subIdx = std::max(x - r, 0);
        acc += row[addIdx] - row[subIdx];
      }
    }

    // Vertical pass: tmp -> buf
    for (int x = 0; x < w; ++x) {
      float acc = tmp[static_cast<std::size_t>(x)] * static_cast<float>(r + 1);
      for (int i = 1; i <= r; ++i) {
        acc += tmp[static_cast<std::size_t>(std::min(i, h - 1)) * static_cast<std::size_t>(w) +
                   static_cast<std::size_t>(x)];
      }
      for (int y = 0; y < h; ++y) {
        buf[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)] =
            acc * invSpan;
        const int addY = std::min(y + r + 1, h - 1);
        const int subY = std::max(y - r, 0);
        acc += tmp[static_cast<std::size_t>(addY) * static_cast<std::size_t>(w) +
                   static_cast<std::size_t>(x)] -
               tmp[static_cast<std::size_t>(subY) * static_cast<std::size_t>(w) +
                   static_cast<std::size_t>(x)];
      }
    }
  }
}

QImage alphaFieldToRgba(const std::vector<float>& field, int w, int h, bool blackRgb) {
  QImage out(w, h, QImage::Format_RGBA8888_Premultiplied);
  for (int y = 0; y < h; ++y) {
    auto* dst = out.scanLine(y);
    const float* src = field.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
    for (int x = 0; x < w; ++x) {
      const auto a = static_cast<quint8>(std::clamp(std::lround(src[x] * 255.0f), 0L, 255L));
      const quint8 rgb = blackRgb ? 0u : a;
      dst[x * 4 + 0] = rgb;
      dst[x * 4 + 1] = rgb;
      dst[x * 4 + 2] = rgb;
      dst[x * 4 + 3] = a;
    }
  }
  return out;
}

class GlassTextMaterial final : public QSGMaterial {
public:
  GlassTextMaterial() {
    setFlag(Blending, true);
    setFlag(RequiresFullMatrix, false);
  }

  QSGMaterialType* type() const override {
    static QSGMaterialType s_type;
    return &s_type;
  }

  QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override;

  int compare(const QSGMaterial* other) const override {
    const auto* o = static_cast<const GlassTextMaterial*>(other);
    if (srcTex.get() != o->srcTex.get()) return srcTex.get() < o->srcTex.get() ? -1 : 1;
    if (maskTex.get() != o->maskTex.get()) return maskTex.get() < o->maskTex.get() ? -1 : 1;
    if (hmapTex.get() != o->hmapTex.get()) return hmapTex.get() < o->hmapTex.get() ? -1 : 1;
    const int c = std::memcmp(&state, &o->state, sizeof(state));
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
  }

  struct State {
    float mode = 1.0f;
    float intensity = 0.46f;
    float refractPx = 10.0f;
    float itemSpanX = 1.0f;
    float itemSpanY = 1.0f;
    float bevel = 4.8f;
    float hasSrc = 0.0f;
    float srcW = 1.0f;
    float srcH = 1.0f;
    float srcOffX = 0.0f;
    float srcOffY = 0.0f;
    float cropU0 = 0.0f;
    float cropV0 = 0.0f;
    float cropUW = 1.0f;
    float cropVH = 1.0f;
    float tintR = 1.0f;
    float tintG = 1.0f;
    float tintB = 1.0f;
    float texelsPerLogicalPx = 1.0f;
    float lightX = -0.6f;
    float lightY = -0.8f;
    float gradStepU = 0.005f;
    float gradStepV = 0.01f;
  };

  State state;
  std::unique_ptr<QSGTexture> srcTex;
  std::unique_ptr<QSGTexture> dummyTex;
  std::unique_ptr<QSGTexture> maskTex;
  std::unique_ptr<QSGTexture> hmapTex;
  qint64 uploadedWallpaperKey = 0;
  qint64 uploadedMaskKey = 0;
  float lastGeomW = -1.0f;
  float lastGeomH = -1.0f;
};

class GlassTextShader final : public QSGMaterialShader {
public:
  GlassTextShader() {
    setShaderFileName(VertexStage, QStringLiteral(":/greeter/shaders/glass_text.vert.qsb"));
    setShaderFileName(FragmentStage, QStringLiteral(":/greeter/shaders/glass_text.frag.qsb"));
  }

  bool updateUniformData(RenderState& rstate, QSGMaterial* newMat, QSGMaterial* oldMat) override {
    QByteArray* buf = rstate.uniformData();
    if (!buf || buf->size() < static_cast<qsizetype>(sizeof(GlassTextUniforms))) {
      return false;
    }
    const auto* mat = static_cast<const GlassTextMaterial*>(newMat);
    const auto& s = mat->state;

    GlassTextUniforms u{};
    const QMatrix4x4 m = rstate.combinedMatrix();
    std::memcpy(u.qt_Matrix, m.constData(), sizeof(u.qt_Matrix));
    u.qt_Opacity = rstate.opacity();
    u.mode = s.mode;
    u.intensity = s.intensity;
    u.refractPx = s.refractPx;

    u.itemAndBevel[0] = s.itemSpanX;
    u.itemAndBevel[1] = s.itemSpanY;
    u.itemAndBevel[2] = s.bevel;
    u.itemAndBevel[3] = s.hasSrc;

    u.srcGeom[0] = s.srcW;
    u.srcGeom[1] = s.srcH;
    u.srcGeom[2] = s.srcOffX;
    u.srcGeom[3] = s.srcOffY;

    u.cropUv[0] = s.cropU0;
    u.cropUv[1] = s.cropV0;
    u.cropUv[2] = s.cropUW;
    u.cropUv[3] = s.cropVH;

    u.tint[0] = s.tintR;
    u.tint[1] = s.tintG;
    u.tint[2] = s.tintB;
    u.tint[3] = s.texelsPerLogicalPx;

    u.lightAndTex[0] = s.lightX;
    u.lightAndTex[1] = s.lightY;
    u.lightAndTex[2] = s.gradStepU;
    u.lightAndTex[3] = s.gradStepV;

    if (oldMat != nullptr && !rstate.isMatrixDirty() && !rstate.isOpacityDirty() &&
        std::memcmp(buf->constData(), &u, sizeof(u)) == 0) {
      return false;
    }
    std::memcpy(buf->data(), &u, sizeof(u));
    return true;
  }

  void updateSampledImage(RenderState& state, int binding, QSGTexture** texture,
                          QSGMaterial* newMat, QSGMaterial*) override {
    const auto* mat = static_cast<const GlassTextMaterial*>(newMat);
    QSGTexture* tex = nullptr;
    if (binding == 1) {
      tex = mat->srcTex ? mat->srcTex.get() : mat->dummyTex.get();
    } else if (binding == 2) {
      tex = mat->maskTex ? mat->maskTex.get() : mat->dummyTex.get();
    } else if (binding == 3) {
      tex = mat->hmapTex ? mat->hmapTex.get() : mat->dummyTex.get();
    }
    if (!tex) return;
    tex->setFiltering(QSGTexture::Linear);
    if (binding == 1 && tex->hasMipmaps()) {
      tex->setMipmapFiltering(QSGTexture::Linear);
    }
    tex->setHorizontalWrapMode(QSGTexture::ClampToEdge);
    tex->setVerticalWrapMode(QSGTexture::ClampToEdge);
    tex->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
    *texture = tex;
  }
};

QSGMaterialShader* GlassTextMaterial::createShader(QSGRendererInterface::RenderMode) const {
  return new GlassTextShader();
}

struct GlassClockRootNode final : public QSGNode {
  QSGOpacityNode* shadowOpacityNode = nullptr;
  QSGImageNode* shadowImageNode = nullptr;
  QSGGeometryNode* glassNode = nullptr;
  qint64 uploadedShadowKey = 0;
};

} // namespace

GlassClockItem::GlassClockItem(QQuickItem* parent)
    : QQuickItem(parent)
    , m_fontFamily(lerp::kit::Theme::instance().fontFamily()) {
  setFlag(ItemHasContents, true);
  setAcceptedMouseButtons(Qt::NoButton);
  connect(&lerp::kit::Theme::instance(), &lerp::kit::Theme::changed, this, [this]() {
    if (m_fontFamily.isEmpty()) {
      m_fontFamily = lerp::kit::Theme::instance().fontFamily();
    }
    markGlyphDirty();
  });
  updateMetrics();
}

GlassClockItem::~GlassClockItem() {
  disconnectBackdrop();
}

void GlassClockItem::setText(const QString& text) {
  if (m_text == text) return;
  m_text = text;
  updateMetrics();
  markGlyphDirty();
}

void GlassClockItem::setFontFamily(const QString& family) {
  if (m_fontFamily == family) return;
  m_fontFamily = family;
  updateMetrics();
  markGlyphDirty();
}

void GlassClockItem::setFontPixelSize(int px) {
  const int clamped = std::clamp(px, 24, 320);
  if (m_fontPx == clamped) return;
  m_fontPx = clamped;
  updateMetrics();
  markGlyphDirty();
}

void GlassClockItem::setFontWeight(QFont::Weight weight) {
  if (m_fontWeight == weight) return;
  m_fontWeight = weight;
  updateMetrics();
  markGlyphDirty();
}

void GlassClockItem::setLetterSpacing(qreal px) {
  if (qFuzzyCompare(m_letterSpacing + 100.0, px + 100.0)) return;
  m_letterSpacing = px;
  updateMetrics();
  markGlyphDirty();
}

void GlassClockItem::setScaleUnit(qreal u) {
  const qreal clamped = std::clamp(u, 0.5, 2.5);
  if (qFuzzyCompare(m_u, clamped)) return;
  m_u = clamped;
  updateMetrics();
  markGlyphDirty();
}

void GlassClockItem::setBackdropImage(const QImage& image) {
  const qint64 key = image.isNull() ? 0 : image.cacheKey();
  if (m_wallpaperKey == key) return;
  m_wallpaperImg = image;
  m_wallpaperKey = key;
  update();
}

void GlassClockItem::setBackdropItem(QQuickItem* backdrop) {
  if (m_backdrop == backdrop) return;
  disconnectBackdrop();
  m_backdrop = backdrop;
  if (m_backdrop) {
    m_bdWConn = connect(m_backdrop.data(), &QQuickItem::widthChanged, this, &QQuickItem::update);
    m_bdHConn = connect(m_backdrop.data(), &QQuickItem::heightChanged, this, &QQuickItem::update);
    m_bdScaleConn = connect(m_backdrop.data(), &QQuickItem::scaleChanged, this, &QQuickItem::update);
    m_bdXConn = connect(m_backdrop.data(), &QQuickItem::xChanged, this, &QQuickItem::update);
    m_bdYConn = connect(m_backdrop.data(), &QQuickItem::yChanged, this, &QQuickItem::update);
  }
  update();
}

void GlassClockItem::setGlassMode(bool glass) {
  if (m_glassMode == glass) return;
  m_glassMode = glass;
  update();
}

void GlassClockItem::setIntensity(qreal intensity) {
  const qreal clamped = std::clamp(intensity, 0.0, 1.0);
  if (qFuzzyCompare(m_intensity + 1.0, clamped + 1.0)) return;
  m_intensity = clamped;
  update();
}

void GlassClockItem::setBevel(qreal bevel) {
  const qreal clamped = std::clamp(bevel, 0.5, 16.0);
  if (qFuzzyCompare(m_bevel, clamped)) return;
  m_bevel = clamped;
  update();
}

void GlassClockItem::setTint(const QColor& tint) {
  if (m_tint == tint) return;
  m_tint = tint;
  update();
}

void GlassClockItem::setLightDirection(const QPointF& dir) {
  if (qFuzzyCompare(m_lightDir.x() + 10.0, dir.x() + 10.0) &&
      qFuzzyCompare(m_lightDir.y() + 10.0, dir.y() + 10.0)) {
    return;
  }
  m_lightDir = dir;
  update();
}

void GlassClockItem::setShadowOffsetY(qreal offsetY) {
  if (qFuzzyCompare(m_shadowOffsetY + 100.0, offsetY + 100.0)) return;
  m_shadowOffsetY = offsetY;
  update();
}

void GlassClockItem::setShadowOpacity(qreal glassOpacity, qreal solidOpacity) {
  const qreal g = std::clamp(glassOpacity, 0.0, 1.0);
  const qreal s = std::clamp(solidOpacity, 0.0, 1.0);
  if (qFuzzyCompare(m_glassShadowOpacity + 1.0, g + 1.0) &&
      qFuzzyCompare(m_solidShadowOpacity + 1.0, s + 1.0)) {
    return;
  }
  m_glassShadowOpacity = g;
  m_solidShadowOpacity = s;
  update();
}

void GlassClockItem::disconnectBackdrop() {
  if (m_bdWConn) disconnect(m_bdWConn);
  if (m_bdHConn) disconnect(m_bdHConn);
  if (m_bdScaleConn) disconnect(m_bdScaleConn);
  if (m_bdXConn) disconnect(m_bdXConn);
  if (m_bdYConn) disconnect(m_bdYConn);
  m_bdWConn = {};
  m_bdHConn = {};
  m_bdScaleConn = {};
  m_bdXConn = {};
  m_bdYConn = {};
}

QFont GlassClockItem::buildFont() const {
  QFont f(m_fontFamily.isEmpty() ? lerp::kit::Theme::instance().fontFamily() : m_fontFamily);
  f.setPixelSize(m_fontPx);
  f.setWeight(m_fontWeight);
  f.setLetterSpacing(QFont::AbsoluteSpacing, m_letterSpacing);
  f.setHintingPreference(QFont::PreferNoHinting);
  f.setStyleStrategy(QFont::PreferAntialias);
  return f;
}

void GlassClockItem::updateMetrics() {
  const qreal pad = std::ceil(std::max<qreal>(32.0 * m_u, static_cast<qreal>(m_fontPx) * 0.28));
  m_padX = pad;
  m_padY = pad;

  if (m_text.isEmpty()) {
    m_visualW = 0.0;
    m_visualH = 0.0;
    m_inkOffsetX = 0.0;
    m_inkOffsetY = 0.0;
    setImplicitWidth(0.0);
    setImplicitHeight(0.0);
    return;
  }

  const QFont f = buildFont();
  QPainterPath path;
  path.addText(0.0, 0.0, f, m_text);
  const QRectF tight = path.boundingRect();
  if (!tight.isEmpty()) {
    m_visualW = std::ceil(tight.width());
    m_visualH = std::ceil(tight.height());
    m_inkOffsetX = -tight.left();
    m_inkOffsetY = -tight.top();
  } else {
    const QFontMetricsF fm(f);
    m_visualW = std::ceil(fm.horizontalAdvance(m_text));
    m_visualH = std::ceil(fm.capHeight() > 1.0 ? fm.capHeight() : fm.ascent());
    m_inkOffsetX = 0.0;
    m_inkOffsetY = fm.ascent();
  }

  const qreal totalW = m_visualW + 2.0 * m_padX;
  const qreal totalH = m_visualH + 2.0 * m_padY;
  setImplicitWidth(totalW);
  setImplicitHeight(totalH);
  setSize(QSizeF(totalW, totalH));
}

void GlassClockItem::markGlyphDirty() {
  m_glyphDirty = true;
  update();
}

void GlassClockItem::rebuildGlyphImages(qreal dpr) {
  m_glyphDirty = false;
  m_cachedDpr = dpr;

  const qreal logicalW = width();
  const qreal logicalH = height();
  if (m_text.isEmpty() || logicalW < 2.0 || logicalH < 2.0) {
    m_maskImg = QImage();
    m_hmapImg = QImage();
    m_shadowImg = QImage();
    return;
  }

  const int physW = std::max(1, static_cast<int>(std::ceil(logicalW * dpr)));
  const int physH = std::max(1, static_cast<int>(std::ceil(logicalH * dpr)));

  // 1. Crisp HiDPI glyph alpha mask
  QImage mask(physW, physH, QImage::Format_RGBA8888_Premultiplied);
  mask.fill(Qt::transparent);
  {
    QPainter p(&mask);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.scale(dpr, dpr);

    const QFont f = buildFont();
    QPainterPath path;
    path.addText(m_padX + m_inkOffsetX, m_padY + m_inkOffsetY, f, m_text);
    p.fillPath(path, Qt::white);
  }
  m_maskImg = std::move(mask);

  // 2. Logical-resolution alpha field for height-field (hmap) & soft drop shadow (<0.4ms on CPU)
  const int fieldW = std::max(1, static_cast<int>(std::ceil(logicalW)));
  const int fieldH = std::max(1, static_cast<int>(std::ceil(logicalH)));
  QImage logicalMask(fieldW, fieldH, QImage::Format_RGBA8888_Premultiplied);
  logicalMask.fill(Qt::transparent);
  {
    QPainter p(&logicalMask);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QFont f = buildFont();
    QPainterPath path;
    path.addText(m_padX + m_inkOffsetX, m_padY + m_inkOffsetY, f, m_text);
    p.fillPath(path, Qt::white);
  }

  std::vector<float> baseAlpha(static_cast<std::size_t>(fieldW) * static_cast<std::size_t>(fieldH));
  for (int y = 0; y < fieldH; ++y) {
    const auto* row = logicalMask.constScanLine(y);
    float* dst = baseAlpha.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(fieldW);
    for (int x = 0; x < fieldW; ++x) {
      dst[x] = static_cast<float>(row[x * 4 + 3]) * (1.0f / 255.0f);
    }
  }

  // Height field: tight 3-pass box blur (~2 dp at 138 px -> crisp flat glass face + taut outer bevel)
  std::vector<float> hmapField = baseAlpha;
  const int hRadius = std::clamp(static_cast<int>(std::lround(m_fontPx * 0.017)), 2, 4);
  separableGaussianBlur(hmapField, fieldW, fieldH, hRadius);
  m_hmapImg = alphaFieldToRgba(hmapField, fieldW, fieldH, /*blackRgb=*/false);

  // Drop shadow: 3-pass box blur with wider radius ~ 0.085 * fontPx (~12 dp -> sigma ~14 dp)
  std::vector<float> shadowField = std::move(baseAlpha);
  const int sRadius = std::clamp(static_cast<int>(std::lround(m_fontPx * 0.085)), 5, 16);
  separableGaussianBlur(shadowField, fieldW, fieldH, sRadius);
  m_shadowImg = alphaFieldToRgba(shadowField, fieldW, fieldH, /*blackRgb=*/true);
}

void GlassClockItem::geometryChange(const QRectF& newGeo, const QRectF& oldGeo) {
  QQuickItem::geometryChange(newGeo, oldGeo);
  if (newGeo != oldGeo) {
    update();
  }
}

void GlassClockItem::itemChange(ItemChange change, const ItemChangeData& value) {
  QQuickItem::itemChange(change, value);
  if (change == ItemSceneChange || change == ItemDevicePixelRatioHasChanged) {
    const qreal dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    if (!qFuzzyCompare(m_cachedDpr, dpr)) {
      markGlyphDirty();
    } else {
      update();
    }
  } else if (change == ItemTransformHasChanged || change == ItemVisibleHasChanged) {
    update();
  }
}

QSGNode* GlassClockItem::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) {
  const qreal w = width();
  const qreal h = height();
  if (!window() || m_text.isEmpty() || w <= 1.0 || h <= 1.0) {
    delete oldNode;
    return nullptr;
  }

  const qreal dpr = window()->effectiveDevicePixelRatio() > 0.0
                        ? window()->effectiveDevicePixelRatio()
                        : 1.0;
  if (m_glyphDirty || !qFuzzyCompare(m_cachedDpr, dpr) || m_maskImg.isNull()) {
    rebuildGlyphImages(dpr);
  }
  if (m_maskImg.isNull() || m_hmapImg.isNull() || m_shadowImg.isNull()) {
    delete oldNode;
    return nullptr;
  }

  auto* root = static_cast<GlassClockRootNode*>(oldNode);
  const bool isNew = (root == nullptr);
  if (isNew) {
    root = new GlassClockRootNode();

    root->shadowOpacityNode = new QSGOpacityNode();
    root->shadowImageNode = window()->createImageNode();
    root->shadowImageNode->setOwnsTexture(true);
    root->shadowImageNode->setFiltering(QSGTexture::Linear);
    root->shadowOpacityNode->appendChildNode(root->shadowImageNode);
    root->appendChildNode(root->shadowOpacityNode);

    root->glassNode = new QSGGeometryNode();
    auto* geom = new QSGGeometry(QSGGeometry::defaultAttributes_TexturedPoint2D(), 4);
    geom->setDrawingMode(QSGGeometry::DrawTriangleStrip);
    root->glassNode->setGeometry(geom);
    root->glassNode->setFlag(QSGNode::OwnsGeometry, true);
    auto* mat = new GlassTextMaterial();
    root->glassNode->setMaterial(mat);
    root->glassNode->setFlag(QSGNode::OwnsMaterial, true);
    root->appendChildNode(root->glassNode);
  }

  auto* mat = static_cast<GlassTextMaterial*>(root->glassNode->material());

  // Upload 1x1 dummy texture once per material lifetime (render thread).
  if (!mat->dummyTex) {
    QImage dummy(1, 1, QImage::Format_RGBA8888_Premultiplied);
    dummy.fill(Qt::transparent);
    mat->dummyTex.reset(window()->createTextureFromImage(dummy));
  }

  // Upload wallpaper texture with GPU mipmaps ONLY when wallpaper QImage changes.
  if (m_wallpaperKey != mat->uploadedWallpaperKey) {
    mat->uploadedWallpaperKey = m_wallpaperKey;
    if (!m_wallpaperImg.isNull()) {
      mat->srcTex.reset(
          window()->createTextureFromImage(m_wallpaperImg, QQuickWindow::TextureHasMipmaps));
      if (mat->srcTex) {
        mat->srcTex->setFiltering(QSGTexture::Linear);
        if (mat->srcTex->hasMipmaps()) {
          mat->srcTex->setMipmapFiltering(QSGTexture::Linear);
        }
        mat->srcTex->setHorizontalWrapMode(QSGTexture::ClampToEdge);
        mat->srcTex->setVerticalWrapMode(QSGTexture::ClampToEdge);
      }
    } else {
      mat->srcTex.reset();
    }
  }

  // Upload glyph mask, height-field, and drop-shadow textures ONLY when clock text/font/DPR changes.
  const qint64 maskKey = m_maskImg.cacheKey();
  if (maskKey != mat->uploadedMaskKey) {
    mat->uploadedMaskKey = maskKey;
    mat->maskTex.reset(window()->createTextureFromImage(
        m_maskImg, QQuickWindow::TextureHasAlphaChannel));
    mat->hmapTex.reset(window()->createTextureFromImage(
        m_hmapImg, QQuickWindow::TextureHasAlphaChannel));
  }

  const qint64 shadowKey = m_shadowImg.cacheKey();
  if (shadowKey != root->uploadedShadowKey) {
    root->uploadedShadowKey = shadowKey;
    if (QSGTexture* shTex = window()->createTextureFromImage(
            m_shadowImg, QQuickWindow::TextureHasAlphaChannel)) {
      shTex->setFiltering(QSGTexture::Linear);
      shTex->setHorizontalWrapMode(QSGTexture::ClampToEdge);
      shTex->setVerticalWrapMode(QSGTexture::ClampToEdge);
      root->shadowImageNode->setTexture(shTex);
    }
  }

  // Update drop-shadow node geometry & opacity.
  root->shadowOpacityNode->setOpacity(m_glassMode ? m_glassShadowOpacity : m_solidShadowOpacity);
  root->shadowImageNode->setRect(QRectF(0.0, m_shadowOffsetY, w, h));

  // Update glass quad geometry.
  const float wf = static_cast<float>(w);
  const float hf = static_cast<float>(h);
  if (isNew || mat->lastGeomW != wf || mat->lastGeomH != hf) {
    auto* v = root->glassNode->geometry()->vertexDataAsTexturedPoint2D();
    v[0].set(0.0f, 0.0f, 0.0f, 0.0f);
    v[1].set(wf, 0.0f, 1.0f, 0.0f);
    v[2].set(0.0f, hf, 0.0f, 1.0f);
    v[3].set(wf, hf, 1.0f, 1.0f);
    mat->lastGeomW = wf;
    mat->lastGeomH = hf;
    root->glassNode->markDirty(QSGNode::DirtyGeometry);
  }

  // Compute exact 1:1 PreserveAspectCrop UV mapping matching lerp::kit::ImageItem!
  const bool hasSrc = (mat->srcTex != nullptr && m_backdrop != nullptr &&
                       m_backdrop->width() > 1.0 && m_backdrop->height() > 1.0);
  auto& s = mat->state;
  s.mode = m_glassMode ? 1.0f : 0.0f;
  s.intensity = m_glassMode
                    ? static_cast<float>(m_intensity)
                    : static_cast<float>(0.55 + 0.40 * m_intensity);
  s.refractPx = static_cast<float>((6.5 + 4.5 * (1.0 - m_intensity)) * m_u);
  s.bevel = static_cast<float>(m_bevel);
  s.hasSrc = hasSrc ? 1.0f : 0.0f;
  s.tintR = static_cast<float>(m_tint.redF());
  s.tintG = static_cast<float>(m_tint.greenF());
  s.tintB = static_cast<float>(m_tint.blueF());
  s.lightX = static_cast<float>(m_lightDir.x());
  s.lightY = static_cast<float>(m_lightDir.y());
  s.gradStepU = static_cast<float>(1.5 / std::max<qreal>(w, 1.0));
  s.gradStepV = static_cast<float>(1.5 / std::max<qreal>(h, 1.0));

  if (hasSrc) {
    const qreal bw = m_backdrop->width();
    const qreal bh = m_backdrop->height();
    const QSize texSz = mat->srcTex->textureSize();
    const qreal texW = std::max<qreal>(1.0, texSz.width());
    const qreal texH = std::max<qreal>(1.0, texSz.height());

    // Exact match to ImageItem::FillMode::PreserveAspectCrop in lerpkit/src/ShellControls.cpp
    const QSizeF cropSz = QSizeF(bw, bh).scaled(QSizeF(texW, texH), Qt::KeepAspectRatio);
    const qreal cropX = (texW - cropSz.width()) * 0.5;
    const qreal cropY = (texH - cropSz.height()) * 0.5;

    s.cropU0 = static_cast<float>(cropX / texW);
    s.cropV0 = static_cast<float>(cropY / texH);
    s.cropUW = static_cast<float>(cropSz.width() / texW);
    s.cropVH = static_cast<float>(cropSz.height() / texH);
    s.texelsPerLogicalPx = static_cast<float>(cropSz.width() / bw);

    const QPointF tl = mapToItem(m_backdrop.data(), QPointF(0.0, 0.0));
    const QPointF br = mapToItem(m_backdrop.data(), QPointF(w, h));
    s.srcW = static_cast<float>(bw);
    s.srcH = static_cast<float>(bh);
    s.srcOffX = static_cast<float>(tl.x());
    s.srcOffY = static_cast<float>(tl.y());
    s.itemSpanX = static_cast<float>(std::max<qreal>(1.0, br.x() - tl.x()));
    s.itemSpanY = static_cast<float>(std::max<qreal>(1.0, br.y() - tl.y()));
  } else {
    s.srcW = wf;
    s.srcH = hf;
    s.srcOffX = 0.0f;
    s.srcOffY = 0.0f;
    s.itemSpanX = wf;
    s.itemSpanY = hf;
    s.cropU0 = 0.0f;
    s.cropV0 = 0.0f;
    s.cropUW = 1.0f;
    s.cropVH = 1.0f;
    s.texelsPerLogicalPx = 1.0f;
  }

  root->glassNode->markDirty(QSGNode::DirtyMaterial);
  return root;
}

} // namespace lerp::greeter
