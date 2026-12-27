#pragma once

#include "core/GreeterController.hpp"
#include "ui/GlassClockItem.hpp"
#include "ui/GreeterMenus.hpp"
#include "ui/GreeterOsk.hpp"

#include <lerp/kit/UI.hpp>

#include <QPointer>
#include <QQuickWindow>
#include <QScreen>
#include <QTimer>

#include <functional>

namespace lerp::greeter {

// Pure C++23 LerpKit fullscreen/preview greeter window.
// Live greetd mode: Wayland wlr-layer-shell Overlay across all monitors.
// Preview mode: standard 1280x800 desktop window with mock auth & screenshot support.
class GreeterWindow final : public QQuickWindow {
  Q_OBJECT
public:
  struct Options {
    bool isPrimary = true;
    bool preview = false;
    bool lockMode = false;
    QScreen* targetScreen = nullptr;
  };

  explicit GreeterWindow(GreeterController* controller,
                         const Options& opts,
                         QWindow* parent = nullptr);
  ~GreeterWindow() override;

  void setPrimary(bool primary);
  [[nodiscard]] bool isPrimary() const noexcept { return m_isPrimary; }

  void openMenu(GreeterMenuPanel::Mode mode);
  void closeMenus();
  void focusPrimaryInput();

  std::function<void()> onRequestPrimary;

protected:
  bool event(QEvent* ev) override;
  void resizeEvent(QResizeEvent* ev) override;
  void exposeEvent(QExposeEvent* ev) override;
  void keyPressEvent(QKeyEvent* ev) override;
  void mousePressEvent(QMouseEvent* ev) override;

private:
  void configureWaylandSurface();
  void applyLayerSurface();
  void applyLockSurface();
  void handleEscape();
  void buildUi();
  void loadWallpaper(const QString& path);
  void rebuildUserStrip();
  void syncThemeVisuals();
  void syncPasswordFieldAppearance();
  void syncChromeAlpha();
  void layoutScene();
  void triggerEnterAnimation();
  void triggerLeaveAnimation();
  void triggerErrorShake();
  void submitAuth();

  GreeterController* m_ctrl = nullptr; // Non-owning; outlives GreeterWindow in main()
  bool m_isPrimary = true;
  bool m_preview = false;
  bool m_lockMode = false;
  QPointer<QScreen> m_screen;
  bool m_layerConfigured = false;
  bool m_shown = false;
  bool m_showPassword = false;
  bool m_syncingInput = false;
  bool m_syncingUsername = false;

  qreal m_enterProgress = 0.0;
  qreal m_leaveProgress = 0.0;
  qreal m_shakeOffset = 0.0;

  // Scene graph items
  lerp::kit::ImageItem* m_backdrop = nullptr;
  QQuickItem* m_scrim = nullptr;
  QQuickItem* m_chromeLayer = nullptr;

  // Top-left preview / hostname
  lerp::kit::FlexItem* m_previewPill = nullptr;
  lerp::kit::Label* m_hostnameLabel = nullptr;

  // Top-right status bar
  lerp::kit::FlexItem* m_topStatus = nullptr;
  lerp::kit::FlexItem* m_capsPill = nullptr;
  lerp::kit::Icon* m_capsIcon = nullptr;
  lerp::kit::Label* m_capsLabel = nullptr;
  lerp::kit::FlexItem* m_kbPill = nullptr;
  lerp::kit::Label* m_kbLabel = nullptr;
  lerp::kit::Button* m_themeBtn = nullptr;
  lerp::kit::Button* m_a11yBtn = nullptr;
  lerp::kit::FlexItem* m_batteryPill = nullptr;
  lerp::kit::Icon* m_batteryIcon = nullptr;
  lerp::kit::Label* m_batteryLabel = nullptr;
  lerp::kit::SystemGlyph* m_netGlyph = nullptr;
  lerp::kit::Button* m_powerBtn = nullptr;

  // Top-center hero clock
  QQuickItem* m_clockContainer = nullptr;
  lerp::kit::Label* m_dateShadow = nullptr;
  lerp::kit::Label* m_dateLabel = nullptr;
  GlassClockItem* m_glassClock = nullptr;
  lerp::kit::FlexItem* m_bannerPill = nullptr;
  lerp::kit::Label* m_bannerLabel = nullptr;

  // Bottom-center login cluster
  lerp::kit::FlexItem* m_loginCluster = nullptr;
  lerp::kit::FlexItem* m_userRow = nullptr;
  lerp::kit::Label* m_displayNameLabel = nullptr;
  lerp::kit::FlexItem* m_usernamePill = nullptr;
  lerp::kit::TextField* m_usernameField = nullptr;
  lerp::kit::FlexItem* m_passwordPill = nullptr;
  lerp::kit::TextField* m_passwordField = nullptr;
  lerp::kit::Button* m_revealBtn = nullptr;
  lerp::kit::Button* m_submitBtn = nullptr;
  lerp::kit::Spinner* m_busySpinner = nullptr;
  lerp::kit::Label* m_captionLabel = nullptr;

  // Bottom-right session pill
  lerp::kit::FlexItem* m_sessionPill = nullptr;
  lerp::kit::Icon* m_sessionIcon = nullptr;
  lerp::kit::Label* m_sessionLabel = nullptr;
  lerp::kit::Icon* m_sessionChevron = nullptr;

  // Popover menus & OSK
  GreeterMenuPanel* m_menuPanel = nullptr;
  GreeterOskPanel* m_oskPanel = nullptr;

  QTimer m_postLeaveFlushTimer;
  QTimer m_capsSoonTimer;
  QString m_loadedWallpaperPath;
  bool m_loadedWallpaperDark = true;
};

} // namespace lerp::greeter
