#include "GreeterMenus.hpp"

#include <algorithm>
#include <cmath>

namespace lerp::greeter {

using namespace lerp::kit;
namespace T = lerp::kit::Tokens;

GreeterMenuPanel::GreeterMenuPanel(GreeterController* controller,
                                   QQuickItem* glassBackdrop,
                                   QQuickItem* parent)
    : QQuickItem(parent)
    , m_ctrl(controller)
    , m_backdrop(glassBackdrop) {
  setVisible(false);
  setOpacity(0.0);
  setTransformOrigin(QQuickItem::TopRight);

  m_card = ui::VStack()
               .spacing(T::Space::Xxs)
               .padding(T::Space::Sm)
               .radius(T::Radius::Card)
               .glass(GlassStyle::Regular)
               .mount(this);
  if (m_backdrop) {
    m_card->setGlassBackdrop(m_backdrop);
  }

  onTheme(this, [this]() {
    syncCardStyle();
    if (m_mode != Mode::None) rebuild();
  });

  if (auto* ctrl = m_ctrl.data()) {
    ctrl->highContrast.observe(this, [this](bool) {
      syncCardStyle();
      if (m_mode != Mode::None) rebuild();
    }, false);
    ctrl->largeText.observe(this, [this](bool) {
      if (m_mode != Mode::None) rebuild();
    }, false);
    ctrl->pendingPowerAction.observe(this, [this](const QString&) {
      if (m_mode == Mode::Power) rebuild();
    }, false);
    ctrl->sessionIndex.observe(this, [this](int) {
      if (m_mode == Mode::Session) rebuild();
    }, false);
    ctrl->kbLayoutCode.observe(this, [this](const QString&) {
      if (m_mode == Mode::Keyboard) rebuild();
    }, false);
    ctrl->zoomLevel.observe(this, [this](double) {
      if (m_mode == Mode::Accessibility) rebuild();
    }, false);
    ctrl->oskOpen.observe(this, [this](bool) {
      if (m_mode == Mode::Accessibility) rebuild();
    }, false);
    ctrl->reduceMotion.observe(this, [this](bool) {
      if (m_mode == Mode::Accessibility) rebuild();
    }, false);
    ctrl->screenReader.observe(this, [this](bool) {
      if (m_mode == Mode::Accessibility) rebuild();
    }, false);
  }

  syncCardStyle();
}

void GreeterMenuPanel::syncCardStyle() {
  auto* ctrl = m_ctrl.data();
  if (!m_card || !ctrl) return;
  const bool hc = ctrl->highContrast.peek();
  if (hc) {
    m_card->setGlass(GlassStyle::None);
    m_card->setBackground(ColorRole::PopoverBg, T::Radius::Card);
    m_card->setBorder(ColorRole::BorderStrong, T::Border::Ring);
  } else {
    const bool dark = ctrl->darkMode.peek();
    m_card->setBorder(ColorRole::Transparent, 0.0);
    m_card->setGlass(GlassStyle::Regular);
    auto cfg = glassPreset(GlassStyle::Regular, dark);
    cfg.blurRadius = 26.0;
    cfg.tint = dark ? 0.56 : 0.72;
    cfg.rim = 0.55;
    cfg.bodyOpacity = dark ? 0.80 : 0.86;
    m_card->setGlassConfig(cfg);
    if (auto* bd = m_backdrop.data()) {
      m_card->setGlassBackdrop(bd);
    }
  }
}

void GreeterMenuPanel::setMode(Mode mode) {
  if (m_mode == mode) return;
  m_mode = mode;
  auto* ctrl = m_ctrl.data();
  const bool reduce = ctrl && ctrl->reduceMotion.peek();

  if (m_mode == Mode::None) {
    if (reduce) {
      setOpacity(0.0);
      setVisible(false);
    } else {
      QPointer<GreeterMenuPanel> self(this);
      Motion::toOpacity(this, 0.0, 120, QEasingCurve::OutCubic, [self]() {
        if (auto* raw = self.data(); raw && raw->m_mode == Mode::None) {
          raw->setVisible(false);
        }
      });
    }
    return;
  }

  setTransformOrigin(m_mode == Mode::Session ? QQuickItem::BottomRight : QQuickItem::TopRight);
  rebuild();
  setVisible(true);

  if (reduce) {
    setOpacity(1.0);
    setScale(1.0);
  } else {
    setOpacity(0.0);
    setScale(0.96);
    Motion::toOpacity(this, 1.0, 160, QEasingCurve::OutCubic);
    Motion::toScale(this, 1.0, 180, QEasingCurve::OutCubic);
  }
}

QQuickItem* GreeterMenuPanel::makeSectionHeader(const QString& title) {
  auto* ctrl = m_ctrl.data();
  const bool large = ctrl && ctrl->largeText.peek();
  return ui::Box()
      .padding(T::Space::Xs, T::Space::Md, T::Space::Xxs, T::Space::Md)
      .children(
          ui::Text(title)
              .font(large ? T::Type::Label : T::Type::Caption, QFont::DemiBold)
              .color(ColorRole::TextMuted))
      .get();
}

QQuickItem* GreeterMenuPanel::makeMenuRow(const QString& label,
                                          IconId icon,
                                          const QString& badge,
                                          bool checked,
                                          bool bold,
                                          bool armed,
                                          std::function<void()> onClick) {
  auto* ctrl = m_ctrl.data();
  const bool large = ctrl && ctrl->largeText.peek();
  const qreal rowH = large ? T::ControlSize::Lg : T::ControlSize::Md;
  const qreal innerR = T::Radius::concentric(T::Radius::Card, T::Space::Sm);

  auto row = ui::HStack()
                 .align(FlexAlign::Center)
                 .spacing(T::Space::Sm)
                 .padding(T::Space::None, T::Space::Md)
                 .fixedHeight(rowH)
                 .radius(innerR)
                 .bg(armed ? ColorRole::DangerSoft : ColorRole::Transparent, innerR)
                 .hover(armed ? ColorRole::DangerSoft : ColorRole::HoverOverlay)
                 .cursor(Qt::PointingHandCursor)
                 .onClick(std::move(onClick));

  const ColorRole fgRole = armed ? ColorRole::Danger : ColorRole::Text;

  if (icon != IconId::None) {
    row.child(ui::Icon(icon).iconSize(large ? 16.0 : 14.0).color(fgRole));
  }

  row.child(ui::Text(label)
                .font(large ? T::Type::Body : T::Type::BodySm,
                      (bold || armed) ? QFont::DemiBold : QFont::Normal)
                .color(fgRole)
                .elide(TextElide::Right)
                .grow(1.0));

  if (!badge.isEmpty()) {
    row.child(ui::Badge(badge)
                  .color(ColorRole::TextMuted)
                  .bg(ColorRole::SurfaceHigh));
  }

  if (checked) {
    row.child(ui::Icon(IconId::Check).iconSize(14.0).color(ColorRole::Accent));
  }

  return row.get();
}

QQuickItem* GreeterMenuPanel::makeSwitchRow(const QString& label,
                                            bool checked,
                                            std::function<void(bool)> onToggled) {
  auto* ctrl = m_ctrl.data();
  const bool large = ctrl && ctrl->largeText.peek();
  const qreal rowH = large ? T::ControlSize::HeroBtn : T::ControlSize::RowCompact;
  const qreal innerR = T::Radius::concentric(T::Radius::Card, T::Space::Sm);

  auto* toggle = ui::Toggle()
                     .checked(checked)
                     .onToggled(onToggled)
                     .get();

  return ui::HStack()
      .align(FlexAlign::Center)
      .spacing(T::Space::Sm)
      .padding(T::Space::None, T::Space::Md)
      .fixedHeight(rowH)
      .radius(innerR)
      .hover(ColorRole::HoverOverlay)
      .cursor(Qt::PointingHandCursor)
      .onClick([toggle, cb = std::move(onToggled)]() {
        const bool next = !toggle->isChecked();
        toggle->setChecked(next);
        if (cb) cb(next);
      })
      .children(
          ui::Text(label)
              .font(large ? T::Type::Body : T::Type::BodySm, QFont::Normal)
              .color(ColorRole::Text)
              .elide(TextElide::Right)
              .grow(1.0),
          ui::Child(toggle))
      .get();
}

void GreeterMenuPanel::rebuild() {
  auto* ctrl = m_ctrl.data();
  if (!m_card || !ctrl) return;
  m_card->clearChildren();
  syncCardStyle();

  const bool large = ctrl->largeText.peek();
  const qreal baseW = (m_mode == Mode::Accessibility || m_mode == Mode::Keyboard) ? 268.0 : 236.0;
  const qreal panelW = std::round(baseW * (large ? 1.12 : 1.0));
  m_card->setFixedWidth(panelW);

  if (m_mode == Mode::Power) {
    if (!ctrl->lockMode.peek()) {
      const bool inCustom = ctrl->customUserMode.peek();
      const auto& userList = ctrl->users.peek();
      const QString switchLabel = (inCustom && !userList.empty())
                                      ? userList.front().displayName
                                      : QStringLiteral("Other User…");
      m_card->addChild(makeMenuRow(switchLabel, IconId::User, {}, false, false, false, [this]() {
        if (m_onPickOtherUser) m_onPickOtherUser();
      }));
    }

    if (ctrl->allowPowerActions.peek()) {
      if (!ctrl->lockMode.peek()) {
        m_card->addChild(ui::Divider().color(ColorRole::Border).get());
      }

      struct PowerItem {
        const char* id;
        IconId icon;
        const char* label;
      };
      constexpr PowerItem kItems[] = {
          {"suspend", IconId::Moon, "Sleep"},
          {"reboot", IconId::RotateCcw, "Restart"},
          {"poweroff", IconId::Power, "Shut Down"},
      };
      const QString pending = ctrl->pendingPowerAction.peek();
      for (const auto& item : kItems) {
        const QString id = QString::fromLatin1(item.id);
        const bool armed = (pending == id);
        const QString text = armed
                                 ? (QStringLiteral("Confirm ") + QString::fromLatin1(item.label))
                                 : QString::fromLatin1(item.label);
        m_card->addChild(makeMenuRow(text, item.icon, {}, false, armed, armed, [this, id]() {
          if (auto* c = m_ctrl.data()) c->requestPower(id);
        }));
      }
    }
  } else if (m_mode == Mode::Session) {
    m_card->addChild(makeSectionHeader(QStringLiteral("Session")));
    const auto& list = ctrl->sessions.peek();
    const int activeIdx = ctrl->sessionIndex.peek();
    for (std::size_t i = 0; i < list.size(); ++i) {
      const int idx = static_cast<int>(i);
      const bool active = (idx == activeIdx);
      const QString badge = (list[i].sessionType == QStringLiteral("x11"))
                                ? QStringLiteral("X11")
                                : QStringLiteral("Wayland");
      m_card->addChild(makeMenuRow(list[i].name, IconId::None, badge, active, active, false, [this, idx]() {
        if (auto* c = m_ctrl.data()) c->selectSession(idx);
        if (m_onClose) m_onClose();
      }));
    }
  } else if (m_mode == Mode::Keyboard) {
    m_card->addChild(makeSectionHeader(QStringLiteral("Keyboard Layout")));
    const QString activeCode = ctrl->kbLayoutCode.peek();
    const auto& configured = ctrl->kbLayouts.peek();
    for (const auto& kb : configured) {
      const bool active = (kb.code == activeCode);
      m_card->addChild(makeMenuRow(kb.label, IconId::None, kb.shortCode, active, active, false,
                                   [this, code = kb.code, var = kb.variant]() {
                                     if (auto* c = m_ctrl.data()) c->selectKeyboardLayout(code, var);
                                     if (m_onClose) m_onClose();
                                   }));
    }

    m_card->addChild(ui::Divider().color(ColorRole::Border).get());
    m_card->addChild(makeSectionHeader(QStringLiteral("More Layouts")));

    auto* scroll = ui::Scroll()
                       .contentPadding(T::Space::None)
                       .contentSpacing(T::Space::Xxs)
                       .height(200.0)
                       .get();
    const auto& catalog = ctrl->allKbLayouts.peek();
    for (const auto& kb : catalog) {
      if (kb.configured) continue;
      const bool active = (kb.code == activeCode);
      scroll->content()->addChild(makeMenuRow(kb.label, IconId::None, kb.shortCode, active, active, false,
                                              [this, code = kb.code, var = kb.variant]() {
                                                if (auto* c = m_ctrl.data()) c->selectKeyboardLayout(code, var);
                                                if (m_onClose) m_onClose();
                                              }));
    }
    m_card->addChild(scroll);
  } else if (m_mode == Mode::Accessibility) {
    m_card->addChild(makeSectionHeader(QStringLiteral("Accessibility")));

    m_card->addChild(makeSwitchRow(QStringLiteral("High Contrast"), ctrl->highContrast.peek(),
                                   [this](bool) {
                                     if (auto* c = m_ctrl.data()) c->toggleHighContrast();
                                   }));
    m_card->addChild(makeSwitchRow(QStringLiteral("Large Text"), ctrl->largeText.peek(),
                                   [this](bool) {
                                     if (auto* c = m_ctrl.data()) c->toggleLargeText();
                                   }));
    m_card->addChild(makeSwitchRow(QStringLiteral("Reduce Motion"), ctrl->reduceMotion.peek(),
                                   [this](bool) {
                                     if (auto* c = m_ctrl.data()) c->toggleReduceMotion();
                                   }));
    m_card->addChild(makeSwitchRow(QStringLiteral("On-Screen Keyboard"), ctrl->oskOpen.peek(),
                                   [this](bool) {
                                     if (auto* c = m_ctrl.data()) c->toggleOsk();
                                   }));
    if (ctrl->hasOrca.peek() || ctrl->preview.peek()) {
      m_card->addChild(makeSwitchRow(QStringLiteral("Screen Reader"), ctrl->screenReader.peek(),
                                     [this](bool) {
                                       if (auto* c = m_ctrl.data()) c->toggleScreenReader();
                                     }));
    }

    m_card->addChild(ui::Box()
                         .padding(T::Space::Xs, T::Space::Sm)
                         .children(ui::Divider().color(ColorRole::BorderStrong))
                         .get());
    m_card->addChild(makeSectionHeader(QStringLiteral("Magnifier")));

    const double curZoom = ctrl->zoomLevel.peek();
    struct ZoomOpt {
      const char* label;
      double val;
    };
    constexpr ZoomOpt kZooms[] = {
        {"Off", 1.0},
        {"1.25×", 1.25},
        {"1.5×", 1.5},
        {"2×", 2.0},
    };
    auto zoomRow = ui::HStack()
                       .spacing(T::Space::Xs)
                       .padding(T::Space::Xs, T::Space::Xs);
    for (const auto& opt : kZooms) {
      const bool active = std::abs(curZoom - opt.val) < 0.05;
      const ButtonVariant var = (active && opt.val > 1.01)
                                    ? ButtonVariant::Primary
                                    : (active ? ButtonVariant::Secondary : ButtonVariant::Subtle);
      zoomRow.child(ui::Btn(QString::fromUtf8(opt.label))
                        .variant(var)
                        .font(large ? T::Type::Label : T::Type::Caption,
                              active ? QFont::DemiBold : QFont::Medium)
                        .controlHeight(T::ControlSize::Sm)
                        .radius(T::Radius::Sm)
                        .onClick([this, v = opt.val]() {
                          if (auto* c = m_ctrl.data()) c->setZoomLevel(v);
                        })
                        .grow(1.0));
    }
    m_card->addChild(zoomRow.get());
  }

  m_card->relayout(true);
  const QSizeF sz = m_card->fitContentNow();
  setImplicitSize(sz.width(), sz.height());
  setSize(sz);
  m_card->setSize(sz);
}

} // namespace lerp::greeter
