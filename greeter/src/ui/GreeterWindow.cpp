#include "GreeterWindow.hpp"

#include <lerp/kit/ShellSurface.hpp>

#include <QColor>
#include <QExposeEvent>
#include <QImage>
#include <QImageReader>
#include <QKeyEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPlatformSurfaceEvent>
#include <QRadialGradient>
#include <QResizeEvent>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGMaterial>
#include <QSGMaterialShader>
#include <QSurfaceFormat>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace lerp::greeter {

using namespace lerp::kit;
namespace T = lerp::kit::Tokens;

namespace {

struct ScrimUniforms {
  float topAlpha = 0.28f;
  float bottomAlpha = 0.36f;
  float pxW = 1920.0f;
  float pxH = 1080.0f;
};

class ScrimMaterialShader final : public QSGMaterialShader {
public:
  ScrimMaterialShader() {
    setShaderFileName(VertexStage, QStringLiteral(":/greeter/shaders/scrim.vert.qsb"));
    setShaderFileName(FragmentStage, QStringLiteral(":/greeter/shaders/scrim.frag.qsb"));
  }

  bool updateUniformData(RenderState& state, QSGMaterial* newMaterial, QSGMaterial*) override;
};

class ScrimMaterial final : public QSGMaterial {
public:
  ScrimMaterial() { setFlag(Blending, true); }

  QSGMaterialType* type() const override {
    static QSGMaterialType t;
    return &t;
  }

  QSGMaterialShader* createShader(QSGRendererInterface::RenderMode) const override {
    return new ScrimMaterialShader();
  }

  int compare(const QSGMaterial* other) const override {
    const auto* o = static_cast<const ScrimMaterial*>(other);
    if (std::memcmp(&uniforms, &o->uniforms, sizeof(uniforms)) == 0) return 0;
    return this < o ? -1 : 1;
  }

  ScrimUniforms uniforms;
};

bool ScrimMaterialShader::updateUniformData(RenderState& state,
                                            QSGMaterial* newMaterial,
                                            QSGMaterial*) {
  auto* buf = state.uniformData();
  if (!buf || buf->size() < 96) return false;
  auto* dst = buf->data();

  if (state.isMatrixDirty()) {
    const QMatrix4x4 m = state.combinedMatrix();
    std::memcpy(dst, m.constData(), 64);
  }
  const auto& u = static_cast<const ScrimMaterial*>(newMaterial)->uniforms;
  const float tail[8] = {
      state.opacity(), u.topAlpha, u.bottomAlpha, 0.0f,
      u.pxW, u.pxH, 0.0f, 0.0f,
  };
  std::memcpy(dst + 64, tail, sizeof(tail));
  return true;
}

// Pure GPU smoothstep + dithered readability vignette over arbitrary wallpapers.
class ScrimOverlayItem final : public QQuickItem {
public:
  explicit ScrimOverlayItem(QQuickItem* parent = nullptr)
      : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
  }

  void setParameters(qreal topAlpha, qreal bottomAlpha) {
    if (qFuzzyCompare(m_topAlpha + 1.0, topAlpha + 1.0) &&
        qFuzzyCompare(m_bottomAlpha + 1.0, bottomAlpha + 1.0)) {
      return;
    }
    m_topAlpha = std::clamp(topAlpha, 0.0, 0.85);
    m_bottomAlpha = std::clamp(bottomAlpha, 0.0, 0.85);
    update();
  }

protected:
  QSGNode* updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData*) override {
    const QRectF r = boundingRect();
    if (r.isEmpty() || (m_topAlpha <= 0.001 && m_bottomAlpha <= 0.001)) {
      delete oldNode;
      return nullptr;
    }

    auto* node = static_cast<QSGGeometryNode*>(oldNode);
    if (!node) {
      node = new QSGGeometryNode();
      auto* geom = new QSGGeometry(QSGGeometry::defaultAttributes_TexturedPoint2D(), 4);
      geom->setDrawingMode(QSGGeometry::DrawTriangleStrip);
      node->setGeometry(geom);
      node->setFlag(QSGNode::OwnsGeometry);
      node->setMaterial(new ScrimMaterial());
      node->setFlag(QSGNode::OwnsMaterial);
    }

    QSGGeometry::updateTexturedRectGeometry(node->geometry(), r, QRectF(0.0, 0.0, 1.0, 1.0));
    node->markDirty(QSGNode::DirtyGeometry);

    const qreal dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    auto* mat = static_cast<ScrimMaterial*>(node->material());
    mat->uniforms.topAlpha = static_cast<float>(m_topAlpha);
    mat->uniforms.bottomAlpha = static_cast<float>(m_bottomAlpha);
    mat->uniforms.pxW = static_cast<float>(std::max<qreal>(1.0, r.width() * dpr));
    mat->uniforms.pxH = static_cast<float>(std::max<qreal>(1.0, r.height() * dpr));
    node->markDirty(QSGNode::DirtyMaterial);
    return node;
  }

private:
  qreal m_topAlpha = 0.28;
  qreal m_bottomAlpha = 0.36;
};

// Generates a smooth ambient fallback wallpaper when no image file is configured.
QImage makeFallbackWallpaper(bool dark) {
  QImage img(640, 400, QImage::Format_ARGB32_Premultiplied);
  QPainter p(&img);
  p.setRenderHint(QPainter::Antialiasing, true);

  QLinearGradient base(0.0, 0.0, img.width(), img.height());
  if (dark) {
    base.setColorAt(0.0, QColor(15, 20, 32));
    base.setColorAt(0.48, QColor(24, 30, 46));
    base.setColorAt(1.0, QColor(14, 16, 24));
  } else {
    base.setColorAt(0.0, QColor(186, 208, 232));
    base.setColorAt(0.52, QColor(216, 224, 236));
    base.setColorAt(1.0, QColor(174, 192, 218));
  }
  p.fillRect(img.rect(), base);

  QRadialGradient glow1(img.width() * 0.28, img.height() * 0.25, img.width() * 0.55);
  glow1.setColorAt(0.0, dark ? QColor(64, 118, 210, 90) : QColor(255, 255, 255, 130));
  glow1.setColorAt(1.0, Qt::transparent);
  p.fillRect(img.rect(), glow1);

  QRadialGradient glow2(img.width() * 0.78, img.height() * 0.74, img.width() * 0.50);
  glow2.setColorAt(0.0, dark ? QColor(112, 74, 178, 72) : QColor(112, 164, 224, 92));
  glow2.setColorAt(1.0, Qt::transparent);
  p.fillRect(img.rect(), glow2);

  return img;
}

LiquidGlassConfig makePillGlass(bool dark, bool clearVariant = false) {
  auto cfg = glassPreset(clearVariant ? GlassStyle::Clear : GlassStyle::Regular, dark);
  cfg.blurRadius = 22.0;
  cfg.tint = dark ? (clearVariant ? 0.44 : 0.52) : (clearVariant ? 0.62 : 0.72);
  cfg.rim = dark ? 0.52 : 0.62;
  cfg.bodyOpacity = dark ? 0.74 : 0.82;
  cfg.dispersion = 0.05;
  return cfg;
}

QColor overlayInkColor(bool dark, bool hc) {
  const Palette& pal = Theme::instance().palette();
  if (hc) {
    return dark ? QColor(Qt::white) : QColor(Qt::black);
  }
  return pal.text;
}

QColor overlayMutedColor(bool dark, bool hc) {
  const Palette& pal = Theme::instance().palette();
  if (hc) {
    QColor c = dark ? QColor(Qt::white) : QColor(Qt::black);
    c.setAlphaF(0.78);
    return c;
  }
  return pal.textMuted;
}

QColor heroWhite(qreal alpha = 1.0) {
  QColor c(Qt::white);
  c.setAlphaF(alpha);
  return c;
}

QColor heroShadow(int alpha) {
  QColor c(Qt::black);
  c.setAlpha(alpha);
  return c;
}

} // namespace

GreeterWindow::GreeterWindow(GreeterController* controller,
                             const Options& opts,
                             QWindow* parent)
    : QQuickWindow(parent)
    , m_ctrl(controller)
    , m_isPrimary(opts.isPrimary)
    , m_preview(opts.preview)
    , m_lockMode(opts.lockMode)
    , m_screen(opts.targetScreen) {
  QSurfaceFormat fmt = format();
  if (fmt.redBufferSize() < 8) fmt.setRedBufferSize(8);
  if (fmt.greenBufferSize() < 8) fmt.setGreenBufferSize(8);
  if (fmt.blueBufferSize() < 8) fmt.setBlueBufferSize(8);
  if (fmt.alphaBufferSize() < 8) fmt.setAlphaBufferSize(8);
  setFormat(fmt);
  setColor(Qt::black);

  if (m_preview) {
    setTitle(m_lockMode ? QStringLiteral("Lerp Lock — Preview")
                        : QStringLiteral("Lerp Greeter — Preview"));
    setFlags(Qt::Window | Qt::WindowTitleHint | Qt::WindowCloseButtonHint |
             Qt::WindowMinMaxButtonsHint);
    setMinimumSize(QSize(960, 640));
    resize(1280, 800);
  } else {
    setFlags(Qt::FramelessWindowHint | Qt::Window);
    if (m_screen) {
      setScreen(m_screen);
      setGeometry(m_screen->geometry());
    } else {
      resize(1920, 1080);
    }
    configureWaylandSurface();
  }

  m_postLeaveFlushTimer.setSingleShot(true);
  connect(&m_postLeaveFlushTimer, &QTimer::timeout, this, [this]() {
    if (m_ctrl && m_ctrl->leaving.peek() && m_isPrimary) {
      m_ctrl->completeLaunch();
    }
  });

  m_capsSoonTimer.setSingleShot(true);
  m_capsSoonTimer.setInterval(120);
  connect(&m_capsSoonTimer, &QTimer::timeout, this, [this]() {
    if (m_ctrl) m_ctrl->checkCaps();
  });

  if (m_ctrl && m_isPrimary) {
    m_ctrl->setUiControlsLaunch(true);
  }

  buildUi();
  layoutScene();
}

GreeterWindow::~GreeterWindow() {
  m_postLeaveFlushTimer.stop();
  m_capsSoonTimer.stop();
  Motion::stop(this, "greeter_enter");
  Motion::stop(this, "greeter_leave");
  Motion::stop(this, "greeter_shake");
}

void GreeterWindow::setPrimary(bool primary) {
  if (m_isPrimary == primary) return;
  m_isPrimary = primary;
  if (m_ctrl && m_isPrimary) {
    m_ctrl->setUiControlsLaunch(true);
  }
  if (!m_preview && !m_lockMode) {
    applyLayerSurface();
  }
  if (m_topStatus) m_topStatus->setVisible(m_isPrimary);
  if (m_loginCluster) m_loginCluster->setVisible(m_isPrimary);
  if (m_sessionPill) {
    m_sessionPill->setVisible(!m_lockMode && m_isPrimary && m_ctrl && !m_ctrl->sessions.peek().empty());
  }
  if (m_previewPill) m_previewPill->setVisible(m_isPrimary && m_preview);
  if (m_hostnameLabel) {
    m_hostnameLabel->setVisible(!m_lockMode && m_isPrimary && !m_preview && m_ctrl &&
                                m_ctrl->showHostname.peek() && !m_ctrl->hostname.peek().isEmpty());
  }
  if (!m_isPrimary) {
    closeMenus();
  }
  layoutScene();
}

void GreeterWindow::configureWaylandSurface() {
  if (m_preview) return;
  if (m_lockMode) {
    applyLockSurface();
  } else {
    applyLayerSurface();
  }
}

void GreeterWindow::applyLayerSurface() {
  if (m_preview || m_lockMode) return;
  LayerSurfaceConfig cfg;
  cfg.enabled = true;
  cfg.layerNamespace = QStringLiteral("lerp-greeter");
  cfg.screenName = m_screen ? m_screen->name() : QString{};
  cfg.layer = LayerPlane::Overlay;
  cfg.anchorTop = true;
  cfg.anchorBottom = true;
  cfg.anchorLeft = true;
  cfg.anchorRight = true;
  cfg.exclusiveZone = -1;
  cfg.keyboard = m_isPrimary ? LayerKeyboard::Exclusive : LayerKeyboard::None;
  m_layerConfigured = configureLayerSurface(this, cfg);
}

void GreeterWindow::applyLockSurface() {
  if (m_preview || !m_lockMode) return;
  m_layerConfigured = configureSessionLockSurface(this, m_screen);
}

void GreeterWindow::buildUi() {
  if (!m_ctrl) return;

  // 1. Full-bleed Wallpaper Backdrop
  m_backdrop = ui::Img()
                   .fillMode(ImageItem::FillMode::PreserveAspectCrop)
                   .z(0.0)
                   .mount(contentItem());
  m_backdrop->setTransformOrigin(QQuickItem::Center);

  // 2. Subtle Readability Scrims
  auto* scrim = new ScrimOverlayItem(contentItem());
  scrim->setZ(1.0);
  m_scrim = scrim;

  // 3. Chrome Container (fades cleanly on enter / leave)
  m_chromeLayer = new QQuickItem(contentItem());
  m_chromeLayer->setZ(2.0);

  // 4. Top-Left Preview Pill or Hostname
  m_previewPill = ui::HStack()
                      .align(FlexAlign::Center)
                      .spacing(T::Space::Xs)
                      .padding(T::Space::Xs, T::Space::Md)
                      .radius(T::Radius::Pill)
                      .glass(GlassStyle::Subtle)
                      .cursor(Qt::PointingHandCursor)
                      .visible(m_isPrimary && m_preview)
                      .z(10.0)
                      .onClick([this]() {
                        if (m_ctrl) m_ctrl->exitPreview();
                      })
                      .children(
                          ui::Text(m_lockMode
                                       ? QStringLiteral("Lock Preview · Password: lerp · Esc / Ctrl+Q")
                                       : QStringLiteral("Preview · Esc / Ctrl+Q"))
                              .font(T::Type::Caption, QFont::Medium)
                              .color(heroWhite(0.94)))
                      .mount(m_chromeLayer);
  m_previewPill->setGlassBackdrop(m_backdrop);

  m_hostnameLabel = ui::Text(m_ctrl->hostname)
                        .font(T::Type::Label, QFont::Medium)
                        .color(heroWhite(0.88))
                        .z(10.0)
                        .mount(m_chromeLayer);

  // 5. Top-Right Status & Action Strip
  const QColor onWarning = Theme::readableOn(resolveColor(ColorRole::Warning));
  m_capsIcon = ui::Icon(IconId::ArrowUp).iconSize(12.0).color(onWarning).get();
  m_capsLabel = ui::Text(QStringLiteral("CAPS"))
                    .font(T::Type::Micro, QFont::Bold)
                    .color(onWarning)
                    .get();
  m_capsPill = ui::HStack()
                   .align(FlexAlign::Center)
                   .spacing(T::Space::Xs)
                   .padding(T::Space::Xxs, T::Space::Sm)
                   .radius(T::Radius::Pill)
                   .bg(ColorRole::Warning, T::Radius::Pill)
                   .visible(m_ctrl->capsLock)
                   .children(ui::Child(m_capsIcon), ui::Child(m_capsLabel))
                   .get();

  m_kbLabel = ui::Text(m_ctrl->kbShortCode)
                  .font(T::Type::Label, QFont::Medium)
                  .color(heroWhite(0.96))
                  .get();
  m_kbPill = ui::HStack()
                 .align(FlexAlign::Center)
                 .spacing(T::Space::Xs)
                 .padding(T::Space::Xs, T::Space::Sm)
                 .fixedHeight(T::ControlSize::Sm)
                 .radius(T::Radius::Pill)
                 .hover(ColorRole::HoverOverlay)
                 .cursor(Qt::PointingHandCursor)
                 .onClick([this]() {
                   openMenu(m_menuPanel && m_menuPanel->mode() == GreeterMenuPanel::Mode::Keyboard
                                ? GreeterMenuPanel::Mode::None
                                : GreeterMenuPanel::Mode::Keyboard);
                 })
                 .children(
                     ui::Child(m_kbLabel),
                     ui::Glyph(QStringLiteral("keyboard"), 15.0).color(heroWhite(0.94)))
                 .get();

  m_themeBtn = ui::Btn(IconId::Sun)
                   .variant(ButtonVariant::Ghost)
                   .circular(true)
                   .controlHeight(T::ControlSize::Sm)
                   .iconSize(15.0)
                   .onClick([this]() {
                     if (m_ctrl) {
                       m_ctrl->toggleDarkMode();
                       m_ctrl->poke();
                     }
                   })
                   .get();

  m_a11yBtn = ui::Btn(IconId::Accessibility)
                  .variant(ButtonVariant::Ghost)
                  .circular(true)
                  .controlHeight(T::ControlSize::Sm)
                  .iconSize(16.0)
                  .onClick([this]() {
                    openMenu(m_menuPanel && m_menuPanel->mode() == GreeterMenuPanel::Mode::Accessibility
                                 ? GreeterMenuPanel::Mode::None
                                 : GreeterMenuPanel::Mode::Accessibility);
                  })
                  .get();

  m_batteryIcon = ui::Icon(IconId::Battery).iconSize(16.0).color(heroWhite(0.94)).get();
  auto batTextSig = computed(this, [pct = m_ctrl->batteryPercent]() {
    return QStringLiteral("%1%").arg(pct.get());
  });
  m_batteryLabel = ui::Text(batTextSig)
                       .font(T::Type::Label, QFont::Medium)
                       .color(heroWhite(0.94))
                       .get();
  m_batteryPill = ui::HStack()
                      .align(FlexAlign::Center)
                      .spacing(T::Space::Xs)
                      .padding(T::Space::None, T::Space::Xs)
                      .fixedHeight(T::ControlSize::Sm)
                      .visible(m_ctrl->batteryAvailable)
                      .children(ui::Child(m_batteryIcon), ui::Child(m_batteryLabel))
                      .get();

  auto netKindSig = computed(this, [eth = m_ctrl->ethernet]() {
    return eth.get() ? QStringLiteral("ethernet") : QStringLiteral("wifi");
  });
  auto netLevelSig = computed(this, [lvl = m_ctrl->wifiLevel]() -> qreal {
    return static_cast<qreal>(std::max(0, lvl.get()));
  });
  m_netGlyph = ui::Glyph(netKindSig, 16.0)
                   .level(netLevelSig)
                   .color(heroWhite(0.94))
                   .get();

  m_powerBtn = ui::Btn(IconId::Power)
                   .variant(ButtonVariant::Ghost)
                   .circular(true)
                   .controlHeight(T::ControlSize::Sm)
                   .iconSize(15.0)
                   .onClick([this]() {
                     openMenu(m_menuPanel && m_menuPanel->mode() == GreeterMenuPanel::Mode::Power
                                  ? GreeterMenuPanel::Mode::None
                                  : GreeterMenuPanel::Mode::Power);
                   })
                   .get();

  m_topStatus = ui::HStack()
                    .align(FlexAlign::Center)
                    .spacing(T::Space::Xs)
                    .padding(T::Space::Xxs, T::Space::Xs)
                    .radius(T::Radius::Pill)
                    .visible(m_isPrimary)
                    .z(10.0)
                    .children(
                        ui::Child(m_capsPill),
                        ui::Child(m_kbPill),
                        ui::Child(m_themeBtn),
                        ui::Child(m_a11yBtn),
                        ui::Child(m_batteryPill),
                        ui::Box().padding(T::Space::None, T::Space::Xs).children(ui::Child(m_netGlyph)),
                        ui::Child(m_powerBtn))
                    .mount(m_chromeLayer);

  // 6. Top-Center Hero Clock & Date Block
  m_clockContainer = new QQuickItem(m_chromeLayer);
  m_clockContainer->setZ(4.0);
  m_clockContainer->setTransformOrigin(QQuickItem::Top);

  m_dateShadow = ui::Text(m_ctrl->dateText)
                     .font(T::Type::Metric, QFont::DemiBold)
                     .color(heroShadow(68))
                     .align(TextAlign::Center)
                     .mount(m_clockContainer);
  m_dateLabel = ui::Text(m_ctrl->dateText)
                    .font(T::Type::Metric, QFont::DemiBold)
                    .color(heroWhite(0.92))
                    .align(TextAlign::Center)
                    .mount(m_clockContainer);

  m_glassClock = new GlassClockItem(m_clockContainer);
  m_glassClock->setBackdropItem(m_backdrop);
  m_glassClock->setText(m_ctrl->nowText.peek());
  m_glassClock->setFontWeight(QFont::Bold);
  m_glassClock->setBevel(4.8);
  m_glassClock->setLightDirection(QPointF(-0.6, -0.8));
  m_glassClock->setShadowOpacity(0.24, 0.12);

  auto hasBannerSig = computed(this, [b = m_ctrl->bannerMessage]() { return !b.get().isEmpty(); });
  m_bannerLabel = ui::Text(m_ctrl->bannerMessage)
                      .font(T::Type::Label, QFont::Medium)
                      .color(heroWhite(0.92))
                      .align(TextAlign::Center)
                      .get();
  m_bannerPill = ui::Box()
                     .padding(T::Space::Xs, T::Space::Md)
                     .radius(T::Radius::Pill)
                     .glass(GlassStyle::Subtle)
                     .visible(hasBannerSig)
                     .children(ui::Child(m_bannerLabel))
                     .mount(m_clockContainer);
  m_bannerPill->setGlassBackdrop(m_backdrop);

  // 7. Bottom-Center Login Cluster
  m_userRow = ui::HStack()
                  .align(FlexAlign::Center)
                  .justify(FlexJustify::Center)
                  .spacing(T::Space::Md)
                  .get();

  auto showNameSig = computed(this, [cm = m_ctrl->customUserMode, dn = m_ctrl->activeDisplayName]() {
    return !cm.get() && !dn.get().isEmpty();
  });
  m_displayNameLabel = ui::Text(m_ctrl->activeDisplayName)
                           .font(T::Type::Title, QFont::DemiBold)
                           .color(heroWhite(0.98))
                           .align(TextAlign::Center)
                           .visible(showNameSig)
                           .get();

  // Custom Username Pill
  m_usernameField = ui::Input()
                        .placeholder(QStringLiteral("Username"))
                        .borderless(true)
                        .fontSize(T::Type::BodySm)
                        .controlHeight(T::ControlSize::Lg)
                        .onTextChanged([this](const QString& txt) {
                          if (m_syncingUsername || !m_ctrl) return;
                          m_syncingUsername = true;
                          m_ctrl->setCustomUsername(txt);
                          m_syncingUsername = false;
                        })
                        .onAccepted([this]() {
                          if (m_passwordField) m_passwordField->focusInput();
                        })
                        .onKeyPressed([this](int key, Qt::KeyboardModifiers mods) -> bool {
                          if (key == Qt::Key_Tab) {
                            if (m_passwordField) m_passwordField->focusInput();
                            return true;
                          }
                          if (key == Qt::Key_Escape) {
                            closeMenus();
                            if (m_ctrl && m_ctrl->preview.peek()) m_ctrl->exitPreview();
                            return true;
                          }
                          if ((mods & Qt::ControlModifier) && key == Qt::Key_Q && m_ctrl && m_ctrl->preview.peek()) {
                            m_ctrl->exitPreview();
                            return true;
                          }
                          return false;
                        })
                        .grow(1.0)
                        .get();

  m_usernamePill = ui::HStack()
                       .align(FlexAlign::Center)
                       .padding(T::Space::None, T::Space::Md)
                       .fixedSize(260.0, T::ControlSize::HeroBtn)
                       .radius(T::Radius::Pill)
                       .glass(GlassStyle::Clear)
                       .visible(m_ctrl->customUserMode)
                       .children(ui::Child(m_usernameField, 1.0))
                       .get();
  m_usernamePill->setGlassBackdrop(m_backdrop);

  // Password Pill
  auto placeholderSig = computed(this, [pm = m_ctrl->promptMessage]() {
    const QString s = pm.get();
    return s.isEmpty() ? QStringLiteral("Enter Password") : s;
  });

  m_passwordField = ui::Input()
                        .placeholder(placeholderSig)
                        .borderless(true)
                        .fontSize(T::Type::BodySm)
                        .controlHeight(T::ControlSize::Lg)
                        .onTextChanged([this](const QString& txt) {
                          if (m_syncingInput || !m_ctrl) return;
                          m_syncingInput = true;
                          m_ctrl->poke();
                          m_ctrl->setInput(txt);
                          m_syncingInput = false;
                        })
                        .onAccepted([this]() { submitAuth(); })
                        .onKeyPressed([this](int key, Qt::KeyboardModifiers mods) -> bool {
                          if (!m_ctrl) return false;
                          const bool ctrl = (mods & Qt::ControlModifier) != 0;
                          if (key == Qt::Key_CapsLock) {
                            if (m_preview) m_ctrl->togglePreviewCaps();
                            else m_capsSoonTimer.start();
                            return false;
                          }
                          if (m_preview && ctrl && key == Qt::Key_Q) {
                            m_ctrl->exitPreview();
                            return true;
                          }
                          if (ctrl && key == Qt::Key_H && !m_ctrl->echoInput.peek()) {
                            m_showPassword = !m_showPassword;
                            syncPasswordFieldAppearance();
                            return true;
                          }
                          if (!m_lockMode && (mods & Qt::AltModifier) && key == Qt::Key_S && m_ctrl->sessions.peek().size() > 1) {
                            openMenu(m_menuPanel && m_menuPanel->mode() == GreeterMenuPanel::Mode::Session
                                         ? GreeterMenuPanel::Mode::None
                                         : GreeterMenuPanel::Mode::Session);
                            return true;
                          }
                          if (!m_lockMode && key == Qt::Key_Tab && m_ctrl->customUserMode.peek()) {
                            if (m_usernameField) m_usernameField->focusInput();
                            return true;
                          }
                          if (key == Qt::Key_Escape) {
                            handleEscape();
                            return true;
                          }
                          if (ctrl && key == Qt::Key_U) {
                            m_ctrl->setInput({});
                            return true;
                          }
                          if (!m_lockMode && !m_ctrl->customUserMode.peek() && m_ctrl->input.peek().isEmpty() &&
                              m_ctrl->users.peek().size() > 1) {
                            if (key == Qt::Key_Left || key == Qt::Key_Right) {
                              const int n = static_cast<int>(m_ctrl->users.peek().size());
                              const int step = (key == Qt::Key_Left) ? -1 : 1;
                              m_ctrl->selectUserByIndex((m_ctrl->userIndex.peek() + step + n) % n);
                              return true;
                            }
                          }
                          return false;
                        })
                        .grow(1.0)
                        .get();
  m_passwordField->setPasswordMode(true);

  m_revealBtn = ui::Btn(IconId::Eye)
                    .variant(ButtonVariant::Ghost)
                    .circular(true)
                    .controlHeight(T::ControlSize::Xs)
                    .iconSize(14.0)
                    .visible(false)
                    .onClick([this]() {
                      m_showPassword = !m_showPassword;
                      syncPasswordFieldAppearance();
                      focusPrimaryInput();
                    })
                    .get();

  m_submitBtn = ui::Btn(IconId::ArrowRight)
                    .variant(ButtonVariant::Primary)
                    .circular(true)
                    .controlHeight(T::ControlSize::Sm)
                    .iconSize(14.0)
                    .onClick([this]() { submitAuth(); })
                    .get();

  m_busySpinner = ui::Spinner(18.0)
                      .stroke(2.0)
                      .color(ColorRole::Text)
                      .spinning(m_ctrl->busy)
                      .visible(m_ctrl->busy)
                      .get();

  m_passwordPill = ui::HStack()
                       .align(FlexAlign::Center)
                       .spacing(T::Space::Xs)
                       .padding(T::Space::None, T::Space::Xs, T::Space::None, T::Space::Md)
                       .fixedSize(268.0, T::ControlSize::HeroBtn)
                       .radius(T::Radius::Pill)
                       .glass(GlassStyle::Clear)
                       .children(
                           ui::Child(m_passwordField, 1.0),
                           ui::Child(m_revealBtn),
                           ui::Child(m_submitBtn),
                           ui::Child(m_busySpinner))
                       .get();
  m_passwordPill->setGlassBackdrop(m_backdrop);

  auto captionTextSig = computed(this, [err = m_ctrl->errorMessage, info = m_ctrl->infoMessage,
                                        caps = m_ctrl->capsLock, isLock = m_lockMode]() {
    if (!err.get().isEmpty()) return err.get();
    if (!info.get().isEmpty()) return info.get();
    if (caps.get()) return QStringLiteral("Caps Lock is on");
    return isLock ? QStringLiteral("Enter password to unlock")
                  : QStringLiteral("Your password is required to log in");
  });

  m_captionLabel = ui::Text(captionTextSig)
                       .font(T::Type::Label, QFont::Medium)
                       .color(heroWhite(0.84))
                       .align(TextAlign::Center)
                       .get();

  m_loginCluster = ui::VStack()
                       .align(FlexAlign::Center)
                       .spacing(T::Space::Sm)
                       .visible(m_isPrimary)
                       .z(8.0)
                       .children(
                           ui::Child(m_userRow),
                           ui::Child(m_displayNameLabel),
                           ui::Child(m_usernamePill),
                           ui::Child(m_passwordPill),
                           ui::Child(m_captionLabel))
                       .mount(m_chromeLayer);

  // 8. Bottom-Right Session Selector Pill
  auto sessNameSig = computed(this, [as = m_ctrl->activeSession]() {
    const auto s = as.get();
    return s.has_value() ? s->name : QString{};
  });
  m_sessionIcon = ui::Icon(IconId::Monitor).iconSize(14.0).color(ColorRole::Text).get();
  m_sessionLabel = ui::Text(sessNameSig)
                       .font(T::Type::Label, QFont::Medium)
                       .color(ColorRole::Text)
                       .get();
  m_sessionChevron = ui::Icon(IconId::ChevD).iconSize(12.0).color(ColorRole::TextMuted).get();

  m_sessionPill = ui::HStack()
                      .align(FlexAlign::Center)
                      .spacing(T::Space::Xs)
                      .padding(T::Space::Xs, T::Space::Md)
                      .fixedHeight(T::ControlSize::Md)
                      .radius(T::Radius::Pill)
                      .glass(GlassStyle::Regular)
                      .cursor(Qt::PointingHandCursor)
                      .z(12.0)
                      .onClick([this]() {
                        if (!m_ctrl || m_ctrl->sessions.peek().size() <= 1) return;
                        openMenu(m_menuPanel && m_menuPanel->mode() == GreeterMenuPanel::Mode::Session
                                     ? GreeterMenuPanel::Mode::None
                                     : GreeterMenuPanel::Mode::Session);
                      })
                      .children(
                          ui::Child(m_sessionIcon),
                          ui::Child(m_sessionLabel),
                          ui::Child(m_sessionChevron))
                      .mount(m_chromeLayer);
  m_sessionPill->setGlassBackdrop(m_backdrop);

  // 9. Popover Menus & OSK
  m_menuPanel = new GreeterMenuPanel(m_ctrl, m_backdrop, m_chromeLayer);
  m_menuPanel->setZ(30.0);
  m_menuPanel->setOnClose([this]() { closeMenus(); });
  m_menuPanel->setOnPickOtherUser([this]() {
    closeMenus();
    if (!m_ctrl) return;
    if (m_ctrl->customUserMode.peek() && !m_ctrl->users.peek().empty()) {
      m_ctrl->selectUserByIndex(0);
    } else {
      m_ctrl->enterCustomUserMode();
    }
    focusPrimaryInput();
  });

  m_oskPanel = new GreeterOskPanel(m_ctrl, m_backdrop, m_chromeLayer);
  m_oskPanel->setZ(25.0);
  m_oskPanel->setOnTypeChar([this](const QString& ch) {
    if (!m_ctrl) return;
    const bool intoUser = m_ctrl->customUserMode.peek() && m_usernameField && m_usernameField->isFocused();
    m_ctrl->typeChar(ch, intoUser);
  });
  m_oskPanel->setOnBackspace([this]() {
    if (!m_ctrl) return;
    const bool intoUser = m_ctrl->customUserMode.peek() && m_usernameField && m_usernameField->isFocused();
    m_ctrl->backspace(false, intoUser);
  });
  m_oskPanel->setOnSubmit([this]() {
    if (!m_ctrl) return;
    if (m_ctrl->customUserMode.peek() && m_usernameField && m_usernameField->isFocused()) {
      if (m_passwordField) m_passwordField->focusInput();
    } else {
      submitAuth();
    }
  });
  m_oskPanel->setOnClose([this]() {
    if (m_ctrl) m_ctrl->toggleOsk();
  });

  // Reactive observations
  m_ctrl->wallpaper.observe(this, [this](const QString& wp) { loadWallpaper(wp); });
  m_ctrl->darkMode.observe(this, [this](bool dark) {
    Theme::instance().setDark(dark);
    if (m_loadedWallpaperPath.isEmpty()) {
      loadWallpaper(QString{});
    }
    syncThemeVisuals();
  });
  m_ctrl->highContrast.observe(this, [this](bool) {
    syncThemeVisuals();
    rebuildUserStrip();
  }, false);
  m_ctrl->largeText.observe(this, [this](bool) {
    syncThemeVisuals();
    layoutScene();
  }, false);
  m_ctrl->anyA11yActive.observe(this, [this](bool) { syncThemeVisuals(); }, false);
  m_ctrl->charging.observe(this, [this](bool chg) {
    if (m_batteryIcon) m_batteryIcon->setIcon(chg ? IconId::BatteryCharge : IconId::Battery);
  });
  m_ctrl->users.observe(this, [this](const std::vector<UserEntry>&) { rebuildUserStrip(); });
  m_ctrl->userIndex.observe(this, [this](int) {
    m_showPassword = false;
    rebuildUserStrip();
    syncPasswordFieldAppearance();
  }, false);
  m_ctrl->customUserMode.observe(this, [this](bool) {
    m_showPassword = false;
    rebuildUserStrip();
    syncPasswordFieldAppearance();
    layoutScene();
  }, false);
  m_ctrl->customUsername.observe(this, [this](const QString& txt) {
    if (!m_usernameField || m_syncingUsername) return;
    if (m_usernameField->text() != txt) {
      m_syncingUsername = true;
      m_usernameField->setText(txt);
      m_syncingUsername = false;
    }
  }, false);
  m_ctrl->input.observe(this, [this](const QString& txt) {
    if (txt.isEmpty()) m_showPassword = false;
    if (m_passwordField && !m_syncingInput && m_passwordField->text() != txt) {
      m_syncingInput = true;
      m_passwordField->setText(txt);
      m_syncingInput = false;
    }
    syncPasswordFieldAppearance();
  });
  m_ctrl->echoInput.observe(this, [this](bool) { syncPasswordFieldAppearance(); });
  m_ctrl->busy.observe(this, [this](bool isBusy) {
    if (m_submitBtn) m_submitBtn->setVisible(!isBusy);
    if (m_busySpinner) m_busySpinner->setVisible(isBusy);
    syncPasswordFieldAppearance();
  });
  m_ctrl->failureCount.observe(this, [this](int count) {
    m_showPassword = false;
    syncPasswordFieldAppearance();
    if (count > 0) {
      triggerErrorShake();
    }
  }, false);
  m_ctrl->errorMessage.observe(this, [this](const QString&) { syncThemeVisuals(); });
  m_ctrl->capsLock.observe(this, [this](bool) {
    syncThemeVisuals();
    layoutScene();
  });
  m_ctrl->sessions.observe(this, [this](const std::vector<SessionEntry>& list) {
    if (m_sessionPill) m_sessionPill->setVisible(!m_lockMode && m_isPrimary && !list.empty());
    if (m_sessionChevron) m_sessionChevron->setVisible(!m_lockMode && list.size() > 1);
    layoutScene();
  });
  m_ctrl->activeSession.observe(this, [this](const std::optional<SessionEntry>&) { layoutScene(); }, false);
  m_ctrl->oskOpen.observe(this, [this](bool open) {
    if (m_oskPanel) m_oskPanel->setVisible(m_isPrimary && open);
    layoutScene();
  });
  m_ctrl->leaving.observe(this, [this](bool isLeaving) {
    if (isLeaving) {
      closeMenus();
      if (m_ctrl && m_ctrl->oskOpen.peek()) m_ctrl->toggleOsk();
      triggerLeaveAnimation();
    } else {
      Motion::stop(this, "greeter_leave");
      m_postLeaveFlushTimer.stop();
      m_leaveProgress = 0.0;
      syncChromeAlpha();
    }
  }, false);
  m_ctrl->nowText.observe(this, [this](const QString& txt) {
    if (m_glassClock) m_glassClock->setText(txt);
    layoutScene();
  });
  m_ctrl->clockCfg.observe(this, [this](const ClockConfig&) {
    syncThemeVisuals();
    layoutScene();
  });
  m_ctrl->dateText.observe(this, [this](const QString&) { layoutScene(); }, false);
  m_ctrl->kbShortCode.observe(this, [this](const QString&) { layoutScene(); }, false);
  m_ctrl->hostname.observe(this, [this](const QString&) {
    if (m_hostnameLabel) {
      m_hostnameLabel->setVisible(!m_lockMode && m_isPrimary && !m_preview &&
                                  m_ctrl->showHostname.peek() && !m_ctrl->hostname.peek().isEmpty());
    }
  });

  syncThemeVisuals();
  syncPasswordFieldAppearance();
}

void GreeterWindow::loadWallpaper(const QString& path) {
  if (!m_backdrop || !m_ctrl) return;
  const bool dark = m_ctrl->darkMode.peek();

  QString clean = path;
  if (clean.startsWith(QLatin1String("file://"), Qt::CaseInsensitive)) {
    const QUrl url(clean);
    if (url.isLocalFile()) clean = url.toLocalFile();
  }

  if (!clean.isEmpty() && clean == m_loadedWallpaperPath) {
    return;
  }
  if (clean.isEmpty() && m_loadedWallpaperPath.isEmpty() && m_backdrop->hasImage() &&
      m_loadedWallpaperDark == dark) {
    return;
  }

  QImage img;
  if (!clean.isEmpty()) {
    QImageReader reader(clean);
    reader.setAutoTransform(true);
    img = reader.read();
  }
  if (!img.isNull()) {
    m_loadedWallpaperPath = clean;
    m_loadedWallpaperDark = dark;
    m_backdrop->setImage(img, /*mipmap=*/true);
    if (m_glassClock) m_glassClock->setBackdropImage(img);
  } else {
    m_loadedWallpaperPath.clear();
    m_loadedWallpaperDark = dark;
    const QImage fallback = makeFallbackWallpaper(dark);
    m_backdrop->setImage(fallback, /*mipmap=*/true);
    if (m_glassClock) m_glassClock->setBackdropImage(fallback);
  }
}

void GreeterWindow::rebuildUserStrip() {
  if (!m_userRow || !m_ctrl) return;
  m_userRow->clearChildren();

  const bool custom = m_ctrl->customUserMode.peek();
  const auto& list = m_ctrl->users.peek();
  m_userRow->setVisible(!custom && !list.empty());
  if (custom || list.empty()) {
    layoutScene();
    return;
  }

  const int activeIdx = m_ctrl->userIndex.peek();
  const bool hc = m_ctrl->highContrast.peek();
  const bool single = (list.size() == 1);

  for (std::size_t i = 0; i < list.size(); ++i) {
    const int idx = static_cast<int>(i);
    const bool selected = (idx == activeIdx);
    const qreal dia = (single || selected) ? 64.0 : 48.0;

    QImage avatarImg;
    if (!list[i].avatar.isEmpty()) {
      QImageReader r(list[i].avatar);
      r.setAutoTransform(true);
      avatarImg = r.read();
    }

    auto* av = ui::Avatar(list[i].displayName, dia)
                   .image(avatarImg)
                   .showInitials(avatarImg.isNull())
                   .get();

    const qreal ringPad = T::Space::Xxs;
    auto* tile = ui::Box()
                     .padding(ringPad)
                     .radius(T::Radius::Pill)
                     .border(selected ? heroWhite(hc ? 0.96 : 0.42) : heroWhite(0.18),
                             (hc && selected) ? T::Border::Ring : T::Border::Hairline)
                     .opacity(selected ? 1.0 : 0.62)
                     .cursor(list.size() > 1 ? Qt::PointingHandCursor : Qt::ArrowCursor)
                     .onClick([this, idx]() {
                       if (!m_ctrl) return;
                       m_ctrl->poke();
                       m_ctrl->selectUserByIndex(idx);
                       focusPrimaryInput();
                     })
                     .children(ui::Child(av))
                     .get();
    m_userRow->addChild(tile);
  }

  m_userRow->relayout(true);
  layoutScene();
}

void GreeterWindow::syncThemeVisuals() {
  if (!m_ctrl) return;
  const bool dark = m_ctrl->darkMode.peek();
  const bool hc = m_ctrl->highContrast.peek();
  const bool large = m_ctrl->largeText.peek();
  const Palette& pal = Theme::instance().palette();

  if (auto* scrim = static_cast<ScrimOverlayItem*>(m_scrim)) {
    const qreal topA = hc ? 0.56 : (dark ? 0.28 : 0.22);
    const qreal botA = hc ? 0.64 : (dark ? 0.36 : 0.26);
    scrim->setParameters(topA, botA);
  }

  auto styleGlassPill = [&](FlexItem* pill, bool clearVariant) {
    if (!pill) return;
    if (hc) {
      pill->setGlass(GlassStyle::None);
      pill->setBackground(ColorRole::PopoverBg, T::Radius::Pill);
      pill->setBorder(ColorRole::BorderStrong, T::Border::Ring);
    } else {
      pill->setBorder(ColorRole::Transparent, 0.0);
      pill->setGlass(clearVariant ? GlassStyle::Clear : GlassStyle::Regular);
      pill->setGlassConfig(makePillGlass(dark, clearVariant));
      if (m_backdrop) pill->setGlassBackdrop(m_backdrop);
    }
  };

  styleGlassPill(m_passwordPill, true);
  styleGlassPill(m_usernamePill, true);
  styleGlassPill(m_sessionPill, false);

  auto styleTopCapsule = [&](FlexItem* capsule) {
    if (!capsule) return;
    if (hc) {
      capsule->setGlass(GlassStyle::None);
      capsule->setBackground(ColorRole::PopoverBg, T::Radius::Pill);
      capsule->setBorder(ColorRole::BorderStrong, T::Border::Hairline);
    } else {
      capsule->setBorder(ColorRole::Transparent, 0.0);
      auto cfg = makePillGlass(true, false);
      cfg.tint = 0.42;
      cfg.bodyOpacity = 0.62;
      cfg.rim = 0.40;
      capsule->setGlass(GlassStyle::Subtle);
      capsule->setGlassConfig(cfg);
      if (m_backdrop) capsule->setGlassBackdrop(m_backdrop);
    }
  };
  if (m_topStatus) {
    if (hc) {
      m_topStatus->setGlass(GlassStyle::None);
      m_topStatus->setBackground(ColorRole::PopoverBg, T::Radius::Pill);
      m_topStatus->setBorder(ColorRole::BorderStrong, T::Border::Hairline);
    } else {
      m_topStatus->setGlass(GlassStyle::None);
      m_topStatus->setBackground(ColorRole::Transparent, T::Radius::Pill);
      m_topStatus->setBorder(ColorRole::Transparent, 0.0);
    }
  }
  styleTopCapsule(m_previewPill);
  styleTopCapsule(m_bannerPill);

  if (m_glassClock) {
    const ClockConfig cfg = m_ctrl->clockCfg.peek();
    const bool useGlass = !hc && (cfg.material.compare(QStringLiteral("solid"), Qt::CaseInsensitive) != 0);
    m_glassClock->setGlassMode(useGlass);
    m_glassClock->setIntensity(cfg.intensity);
    m_glassClock->setTint(Qt::white);
  }

  const QColor onWarning = Theme::readableOn(resolveColor(ColorRole::Warning));
  if (m_capsIcon) m_capsIcon->setCustomColor(onWarning);
  if (m_capsLabel) m_capsLabel->setCustomColor(onWarning);

  if (m_themeBtn) {
    m_themeBtn->setIcon(dark ? IconId::Sun : IconId::Moon);
    m_themeBtn->setCustomColors(Qt::transparent, heroWhite(0.94));
  }
  if (m_a11yBtn) {
    const bool a11yOn = m_ctrl->anyA11yActive.peek();
    m_a11yBtn->setVariant(a11yOn ? ButtonVariant::Primary : ButtonVariant::Ghost);
    if (!a11yOn) {
      m_a11yBtn->setCustomColors(Qt::transparent, heroWhite(0.94));
    } else {
      m_a11yBtn->setCustomColors(pal.accent, pal.accentText);
    }
  }
  if (m_powerBtn) {
    m_powerBtn->setCustomColors(Qt::transparent, heroWhite(0.94));
  }

  const QColor ink = overlayInkColor(dark, hc);
  const QColor muted = overlayMutedColor(dark, hc);
  if (m_passwordField) {
    m_passwordField->setCustomTextColor(ink);
    m_passwordField->setCustomPlaceholderColor(muted);
    m_passwordField->setFontSize(large ? T::Type::Body : T::Type::BodySm);
  }
  if (m_usernameField) {
    m_usernameField->setCustomTextColor(ink);
    m_usernameField->setCustomPlaceholderColor(muted);
    m_usernameField->setFontSize(large ? T::Type::Body : T::Type::BodySm);
  }
  if (m_sessionIcon) m_sessionIcon->setCustomColor(ink);
  if (m_sessionLabel) {
    m_sessionLabel->setCustomColor(ink);
    m_sessionLabel->setFontSize(large ? T::Type::BodySm : T::Type::Label);
  }
  if (m_sessionChevron) m_sessionChevron->setCustomColor(muted);

  if (m_captionLabel) {
    m_captionLabel->setFontSize(large ? T::Type::BodySm : T::Type::Label);
    if (!m_ctrl->errorMessage.peek().isEmpty()) {
      m_captionLabel->setCustomColor(QColor(255, 198, 194, 250));
    } else if (m_ctrl->capsLock.peek()) {
      m_captionLabel->setCustomColor(pal.warning);
    } else {
      m_captionLabel->setCustomColor(heroWhite(0.84));
    }
  }

  if (m_displayNameLabel) {
    m_displayNameLabel->setFontSize(large ? T::Type::TitleLg : T::Type::Title);
  }

  if (m_dateLabel && m_dateShadow) {
    const int datePx = large ? T::Type::Headline : T::Type::Metric;
    m_dateLabel->setFontSize(datePx);
    m_dateShadow->setFontSize(datePx);
  }
}

void GreeterWindow::syncPasswordFieldAppearance() {
  if (!m_ctrl || !m_passwordField) return;
  const bool echo = m_ctrl->echoInput.peek();
  const bool hasInput = !m_ctrl->input.peek().isEmpty();
  const bool isBusy = m_ctrl->busy.peek();

  m_passwordField->setPasswordMode(!echo && !m_showPassword);
  if (m_revealBtn) {
    m_revealBtn->setVisible(!echo && hasInput && !isBusy);
    m_revealBtn->setActive(m_showPassword);
  }
  if (m_submitBtn) {
    m_submitBtn->setVisible(!isBusy);
    m_submitBtn->setVariant(hasInput ? ButtonVariant::Primary : ButtonVariant::Subtle);
    if (!hasInput) {
      const bool dark = m_ctrl->darkMode.peek();
      const Palette& pal = Theme::instance().palette();
      QColor subBg = pal.text;
      subBg.setAlpha(dark ? 34 : 22);
      QColor subFg = dark ? heroWhite(0.92) : pal.text;
      if (!dark) subFg.setAlpha(220);
      m_submitBtn->setCustomColors(subBg, subFg);
    } else {
      const Palette& pal = Theme::instance().palette();
      m_submitBtn->setCustomColors(pal.accent, pal.accentText);
    }
  }
  if (m_passwordPill) {
    m_passwordPill->relayout(true);
  }
}

void GreeterWindow::syncChromeAlpha() {
  const qreal alpha = std::clamp(m_enterProgress * (1.0 - m_leaveProgress), 0.0, 1.0);
  if (m_chromeLayer) {
    m_chromeLayer->setOpacity(alpha);
  }
  if (m_scrim) {
    m_scrim->setOpacity(alpha);
  }
  if (m_clockContainer) {
    m_clockContainer->setScale(1.0 - 0.03 * m_leaveProgress);
  }
  if (m_glassClock) {
    m_glassClock->update();
  }
  if (m_loginCluster) {
    m_loginCluster->setScale(1.0 - 0.03 * m_leaveProgress);
  }
  layoutScene();
}

void GreeterWindow::layoutScene() {
  const qreal w = width() > 0 ? static_cast<qreal>(width()) : 1280.0;
  const qreal h = height() > 0 ? static_cast<qreal>(height()) : 800.0;
  const qreal u = std::clamp(std::min(w / 1024.0, h / 640.0), 0.72, 1.0);
  const bool large = m_ctrl && m_ctrl->largeText.peek();

  if (m_backdrop) {
    m_backdrop->setPosition(QPointF(0.0, 0.0));
    m_backdrop->setSize(QSizeF(w, h));
  }
  if (m_scrim) {
    m_scrim->setPosition(QPointF(0.0, 0.0));
    m_scrim->setSize(QSizeF(w, h));
  }
  if (m_chromeLayer) {
    m_chromeLayer->setPosition(QPointF(0.0, 0.0));
    m_chromeLayer->setSize(QSizeF(w, h));
  }

  // Top-left pill / hostname
  if (m_previewPill && m_previewPill->isVisible()) {
    const QSizeF sz = m_previewPill->fitContentNow();
    m_previewPill->setPosition(QPointF(T::Space::Xl, T::Space::Lg));
    m_previewPill->setSize(sz);
  }
  if (m_hostnameLabel && m_hostnameLabel->isVisible()) {
    m_hostnameLabel->setPosition(QPointF(T::Space::Xl, T::Space::Lg));
    m_hostnameLabel->setSize(QSizeF(m_hostnameLabel->implicitWidth(), m_hostnameLabel->implicitHeight()));
  }

  // Top-right status bar
  if (m_topStatus && m_topStatus->isVisible()) {
    const QSizeF sz = m_topStatus->fitContentNow();
    m_topStatus->setSize(sz);
    m_topStatus->setPosition(QPointF(w - sz.width() - T::Space::Xl, T::Space::Lg));
  }

  // Hero clock block
  if (m_clockContainer && m_dateLabel && m_glassClock) {
    const int cfgSize = m_ctrl ? m_ctrl->clockCfg.peek().size : 138;
    const int timePx = static_cast<int>(std::round(
        std::clamp(cfgSize * u * (large ? 1.06 : 1.0), 64.0, std::min(h * 0.185, w * 0.25))));
    m_glassClock->setScaleUnit(u);
    m_glassClock->setFontPixelSize(timePx);
    m_glassClock->setLetterSpacing(-2.2 * u);
    m_glassClock->setShadowOffsetY(8.0 * u);

    const qreal clockW = std::min(w - T::Space::Hero * 2.0, 720.0);
    const qreal dateH = std::max(26.0, m_dateLabel->implicitHeight());
    const qreal visualTimeH = std::max(static_cast<qreal>(timePx) * 0.72, m_glassClock->visualHeight());
    const qreal dateGap = 10.0 * u;
    const qreal timeVisualY = dateH + dateGap;

    m_dateLabel->setSize(QSizeF(clockW, dateH));
    m_dateLabel->setPosition(QPointF(0.0, 0.0));
    if (m_dateShadow) {
      m_dateShadow->setSize(QSizeF(clockW, dateH));
      m_dateShadow->setPosition(QPointF(0.0, 1.5));
    }

    const qreal gcW = m_glassClock->width();
    const qreal gcX = std::round((clockW - gcW) * 0.5);
    const qreal gcY = std::round(timeVisualY - m_glassClock->padTop());
    m_glassClock->setPosition(QPointF(gcX, gcY));

    qreal totalH = timeVisualY + visualTimeH;
    if (m_bannerPill && m_bannerPill->isVisible()) {
      const QSizeF bsz = m_bannerPill->fitContentNow();
      m_bannerPill->setSize(bsz);
      m_bannerPill->setPosition(QPointF((clockW - bsz.width()) * 0.5, totalH + T::Space::Md));
      totalH += T::Space::Md + bsz.height();
    }

    const qreal baseTopY = std::clamp(h * 0.082, 46.0, 114.0);
    const qreal animY = baseTopY * (0.64 + 0.36 * m_enterProgress) - 22.0 * m_leaveProgress;
    m_clockContainer->setSize(QSizeF(clockW, totalH));
    m_clockContainer->setPosition(QPointF((w - clockW) * 0.5, std::round(animY)));
    m_glassClock->update();
  }

  // OSK Panel
  qreal oskReserve = 0.0;
  if (m_oskPanel && m_oskPanel->isVisible()) {
    m_oskPanel->setMaxWidth(w - T::Space::Hero * 2.0);
    const qreal ow = m_oskPanel->width();
    const qreal oh = m_oskPanel->height();
    m_oskPanel->setPosition(QPointF(std::round((w - ow) * 0.5), std::round(h - oh - T::Space::Lg)));
    oskReserve = oh + T::Space::Lg;
  }

  // Bottom-center login cluster
  if (m_loginCluster && m_loginCluster->isVisible()) {
    const qreal pillW = std::round((large ? 296.0 : 268.0) * u);
    const qreal pillH = large ? T::ControlSize::ToolbarBtn : T::ControlSize::HeroBtn;
    if (m_passwordPill) {
      m_passwordPill->setFixedWidth(pillW);
      m_passwordPill->setFixedHeight(pillH);
    }
    if (m_usernamePill) {
      m_usernamePill->setFixedWidth(pillW);
      m_usernamePill->setFixedHeight(pillH);
    }
    const QSizeF sz = m_loginCluster->fitContentNow();
    const qreal clusterW = std::max(sz.width(), pillW + T::Space::Xl * 2.0);
    m_loginCluster->setSize(QSizeF(clusterW, sz.height()));

    const qreal baseBottom = std::clamp(h * 0.06, 28.0, 68.0);
    const qreal bottomMargin = baseBottom + oskReserve;
    const qreal leaveDrop = 18.0 * m_leaveProgress;
    const qreal cx = std::round((w - clusterW) * 0.5 + m_shakeOffset);
    const qreal cy = std::round(h - sz.height() - bottomMargin + leaveDrop);
    m_loginCluster->setPosition(QPointF(cx, cy));
  }

  // Bottom-right session pill
  if (m_sessionPill && m_sessionPill->isVisible()) {
    const QSizeF sz = m_sessionPill->fitContentNow();
    m_sessionPill->setSize(sz);
    m_sessionPill->setPosition(QPointF(std::round(w - sz.width() - T::Space::Xl),
                                       std::round(h - sz.height() - T::Space::Xl)));
  }

  // Popover Menu positioning
  if (m_menuPanel && m_menuPanel->mode() != GreeterMenuPanel::Mode::None) {
    const qreal mw = m_menuPanel->width();
    const qreal mh = m_menuPanel->height();
    if (m_menuPanel->mode() == GreeterMenuPanel::Mode::Session && m_sessionPill) {
      const qreal mx = std::round(w - mw - T::Space::Xl);
      const qreal my = std::round(m_sessionPill->y() - mh - T::Space::Sm);
      m_menuPanel->setPosition(QPointF(mx, std::max(T::Space::Lg, my)));
    } else if (m_topStatus) {
      const qreal mx = std::round(w - mw - T::Space::Xl);
      const qreal my = std::round(m_topStatus->y() + m_topStatus->height() + T::Space::Sm);
      m_menuPanel->setPosition(QPointF(mx, my));
    }
  }
}

void GreeterWindow::triggerEnterAnimation() {
  if (m_shown) return;
  m_shown = true;

  const bool reduce = m_ctrl && m_ctrl->reduceMotion.peek();
  const bool seamless = m_ctrl && m_ctrl->seamlessHandover.peek();

  if (reduce) {
    m_enterProgress = 1.0;
    if (m_backdrop) m_backdrop->setScale(1.0);
    syncChromeAlpha();
    focusPrimaryInput();
    return;
  }

  if (m_backdrop) {
    m_backdrop->setScale(seamless ? 1.0 : 1.05);
    if (!seamless) {
      Motion::toScale(m_backdrop, 1.0, 520, QEasingCurve::OutCubic);
    }
  }

  Motion::to(this, "greeter_enter", 0.0, 1.0, 480, QEasingCurve::OutCubic,
             [](GreeterWindow* self, qreal v) {
               self->m_enterProgress = v;
               self->syncChromeAlpha();
             });
  focusPrimaryInput();
}

void GreeterWindow::triggerLeaveAnimation() {
  const bool reduce = m_ctrl && m_ctrl->reduceMotion.peek();
  const bool seamless = m_ctrl && m_ctrl->seamlessHandover.peek();
  m_postLeaveFlushTimer.stop();

  if (reduce) {
    m_leaveProgress = 1.0;
    syncChromeAlpha();
    if (m_isPrimary) m_postLeaveFlushTimer.start(20);
    return;
  }

  if (m_backdrop && !seamless) {
    Motion::toScale(m_backdrop, 1.04, 220, QEasingCurve::OutCubic);
  }

  QPointer<GreeterWindow> self(this);
  Motion::to(this, "greeter_leave", 0.0, 1.0, 220, QEasingCurve::OutCubic,
             [](GreeterWindow* w, qreal v) {
               w->m_leaveProgress = v;
               w->syncChromeAlpha();
             },
             [self]() {
               auto* raw = self.data();
               if (raw && raw->m_ctrl && raw->m_ctrl->leaving.peek() && raw->m_isPrimary) {
                 raw->m_postLeaveFlushTimer.start(65);
               }
             });
}

void GreeterWindow::triggerErrorShake() {
  if (m_ctrl && m_ctrl->reduceMotion.peek()) return;
  QPointer<GreeterWindow> self(this);
  Motion::to(this, "greeter_shake", 0.0, 1.0, 340, QEasingCurve::Linear,
             [](GreeterWindow* w, qreal t) {
               constexpr qreal kPi = 3.14159265358979323846;
               const qreal decay = (1.0 - t) * (1.0 - t);
               w->m_shakeOffset = -14.0 * decay * std::sin(t * 4.0 * kPi);
               w->layoutScene();
             },
             [self]() {
               if (auto* raw = self.data()) {
                 raw->m_shakeOffset = 0.0;
                 raw->layoutScene();
               }
             });
}

void GreeterWindow::openMenu(GreeterMenuPanel::Mode mode) {
  if (!m_menuPanel) return;
  if (mode != GreeterMenuPanel::Mode::Power && m_ctrl) {
    m_ctrl->clearPendingPower();
  }
  m_menuPanel->setMode(mode);
  layoutScene();
}

void GreeterWindow::closeMenus() {
  if (m_menuPanel && m_menuPanel->mode() != GreeterMenuPanel::Mode::None) {
    m_menuPanel->setMode(GreeterMenuPanel::Mode::None);
  }
  if (m_ctrl) {
    m_ctrl->clearPendingPower();
  }
}

void GreeterWindow::focusPrimaryInput() {
  if (!m_isPrimary || !m_ctrl) return;
  if (m_ctrl->customUserMode.peek() && m_usernameField) {
    m_usernameField->focusInput();
  } else if (m_passwordField) {
    m_passwordField->focusInput();
  }
}

void GreeterWindow::submitAuth() {
  if (!m_ctrl) return;
  m_showPassword = false;
  syncPasswordFieldAppearance();
  m_ctrl->submit();
}

void GreeterWindow::handleEscape() {
  if (m_menuPanel && m_menuPanel->mode() != GreeterMenuPanel::Mode::None) {
    closeMenus();
  } else if (m_ctrl && m_ctrl->oskOpen.peek()) {
    m_ctrl->toggleOsk();
  } else if (m_ctrl && !m_ctrl->input.peek().isEmpty()) {
    m_ctrl->setInput({});
  } else if (!m_lockMode && m_ctrl && m_ctrl->authState().sessionActive) {
    m_ctrl->cancelAuth();
  } else if (m_preview && m_ctrl) {
    m_ctrl->exitPreview();
  }
}

bool GreeterWindow::event(QEvent* ev) {
  if (!m_preview && ev->type() == QEvent::PlatformSurface) {
    const auto* se = static_cast<const QPlatformSurfaceEvent*>(ev);
    if (se->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated) {
      configureWaylandSurface();
    }
  }
  return QQuickWindow::event(ev);
}

void GreeterWindow::resizeEvent(QResizeEvent* ev) {
  QQuickWindow::resizeEvent(ev);
  layoutScene();
}

void GreeterWindow::exposeEvent(QExposeEvent* ev) {
  QQuickWindow::exposeEvent(ev);
  if (isExposed()) {
    if (!m_preview && !m_layerConfigured) {
      configureWaylandSurface();
    }
    layoutScene();
    triggerEnterAnimation();
  }
}

void GreeterWindow::keyPressEvent(QKeyEvent* ev) {
  if (!m_isPrimary && onRequestPrimary) {
    onRequestPrimary();
  }
  if (m_ctrl) m_ctrl->poke();

  const bool ctrl = (ev->modifiers() & Qt::ControlModifier) != 0;
  const bool alt = (ev->modifiers() & Qt::AltModifier) != 0;
  const bool meta = (ev->modifiers() & Qt::MetaModifier) != 0;
  if (ev->key() == Qt::Key_CapsLock && m_ctrl) {
    if (m_preview) m_ctrl->togglePreviewCaps();
    else m_capsSoonTimer.start();
  }
  if (m_preview && ctrl && ev->key() == Qt::Key_Q && m_ctrl) {
    m_ctrl->exitPreview();
    ev->accept();
    return;
  }

  // Typing immediately focuses the password field if not already focused.
  if (m_isPrimary && m_passwordField && !m_passwordField->isFocused() &&
      (!m_ctrl || !m_ctrl->customUserMode.peek())) {
    const QString txt = ev->text();
    const bool printable = !ctrl && !alt && !meta && !txt.isEmpty() && txt.at(0).isPrint();
    if (printable || ev->key() == Qt::Key_Backspace ||
        ev->key() == Qt::Key_Return || ev->key() == Qt::Key_Enter) {
      m_passwordField->focusInput();
    }
  }

  QQuickWindow::keyPressEvent(ev);
  if (ev->isAccepted()) return;

  if (ev->key() == Qt::Key_Escape) {
    handleEscape();
    ev->accept();
  }
}

void GreeterWindow::mousePressEvent(QMouseEvent* ev) {
  if (!m_isPrimary && onRequestPrimary) {
    onRequestPrimary();
  }
  if (m_ctrl) m_ctrl->poke();

  // Dismiss open popover menu when clicking outside its bounds and outside toggle buttons.
  if (m_menuPanel && m_menuPanel->mode() != GreeterMenuPanel::Mode::None) {
    const QPointF p = ev->position();
    const auto hitItem = [&p](const QQuickItem* item) {
      if (!item || !item->isVisible()) return false;
      const QPointF tl = item->mapToScene(QPointF(0.0, 0.0));
      return QRectF(tl, item->size()).contains(p);
    };
    if (!hitItem(m_menuPanel) && !hitItem(m_topStatus) && !hitItem(m_sessionPill)) {
      closeMenus();
    }
  }

  QQuickWindow::mousePressEvent(ev);
}

} // namespace lerp::greeter
