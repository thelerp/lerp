#include "GreeterOsk.hpp"

#include <algorithm>
#include <array>

namespace lerp::greeter {

using namespace lerp::kit;
namespace T = lerp::kit::Tokens;

GreeterOskPanel::GreeterOskPanel(GreeterController* controller,
                                 QQuickItem* glassBackdrop,
                                 QQuickItem* parent)
    : QQuickItem(parent)
    , m_ctrl(controller)
    , m_backdrop(glassBackdrop) {
  setVisible(false);

  m_card = ui::VStack()
               .spacing(T::Space::Xs)
               .padding(T::Space::Md)
               .radius(T::Radius::Card)
               .glass(GlassStyle::Regular)
               .mount(this);
  if (m_backdrop) {
    m_card->setGlassBackdrop(m_backdrop);
  }

  onTheme(this, [this]() {
    syncCardStyle();
    rebuildKeys();
  });

  if (auto* ctrl = m_ctrl.data()) {
    ctrl->capsLock.observe(this, [this](bool) { rebuildKeys(); }, false);
    ctrl->largeText.observe(this, [this](bool) { rebuildKeys(); }, false);
    ctrl->highContrast.observe(this, [this](bool) {
      syncCardStyle();
      rebuildKeys();
    }, false);
  }

  syncCardStyle();
  rebuildKeys();
}

void GreeterOskPanel::setMaxWidth(qreal maxW) {
  const qreal clamped = std::clamp(maxW, 320.0, 620.0);
  if (qFuzzyCompare(m_maxWidth, clamped)) return;
  m_maxWidth = clamped;
  rebuildKeys();
}

void GreeterOskPanel::syncCardStyle() {
  auto* ctrl = m_ctrl.data();
  if (!m_card || !ctrl) return;
  if (ctrl->highContrast.peek()) {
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
    cfg.rim = 0.50;
    cfg.bodyOpacity = dark ? 0.80 : 0.86;
    m_card->setGlassConfig(cfg);
    if (auto* bd = m_backdrop.data()) {
      m_card->setGlassBackdrop(bd);
    }
  }
}

Button* GreeterOskPanel::makeKey(const QString& label,
                                 IconId icon,
                                 ButtonVariant variant,
                                 std::function<void()> onClick) {
  auto* ctrl = m_ctrl.data();
  const bool large = ctrl && ctrl->largeText.peek();
  const qreal keyH = large ? T::ControlSize::HeroBtn : T::ControlSize::Lg;
  auto b = ui::Btn()
               .variant(variant)
               .controlHeight(keyH)
               .radius(T::Radius::Md)
               .font(large ? T::Type::Body : T::Type::BodySm,
                     variant == ButtonVariant::Primary ? QFont::DemiBold : QFont::Medium)
               .onClick(std::move(onClick));
  if (icon != IconId::None) {
    b.icon(icon).iconSize(large ? 17.0 : 15.0);
  } else {
    b.text(label);
  }
  return b.get();
}

void GreeterOskPanel::rebuildKeys() {
  if (!m_card) return;
  m_card->clearChildren();

  auto* ctrl = m_ctrl.data();
  const bool caps = ctrl && ctrl->capsLock.peek();
  const bool upper = (m_shifted != caps);
  const bool large = ctrl && ctrl->largeText.peek();
  const qreal targetW = std::min(m_maxWidth, large ? 600.0 : 560.0);
  m_card->setFixedWidth(targetW);

  const std::vector<QString> row1 = m_symbols
                                        ? std::vector<QString>{QStringLiteral("1"), QStringLiteral("2"), QStringLiteral("3"), QStringLiteral("4"), QStringLiteral("5"),
                                                               QStringLiteral("6"), QStringLiteral("7"), QStringLiteral("8"), QStringLiteral("9"), QStringLiteral("0")}
                                        : std::vector<QString>{QStringLiteral("q"), QStringLiteral("w"), QStringLiteral("e"), QStringLiteral("r"), QStringLiteral("t"),
                                                               QStringLiteral("y"), QStringLiteral("u"), QStringLiteral("i"), QStringLiteral("o"), QStringLiteral("p")};
  const std::vector<QString> row2 = m_symbols
                                        ? std::vector<QString>{QStringLiteral("-"), QStringLiteral("/"), QStringLiteral(":"), QStringLiteral(";"), QStringLiteral("("),
                                                               QStringLiteral(")"), QStringLiteral("$"), QStringLiteral("&"), QStringLiteral("@"), QStringLiteral("\"")}
                                        : std::vector<QString>{QStringLiteral("a"), QStringLiteral("s"), QStringLiteral("d"), QStringLiteral("f"), QStringLiteral("g"),
                                                               QStringLiteral("h"), QStringLiteral("j"), QStringLiteral("k"), QStringLiteral("l")};
  const std::vector<QString> row3 = m_symbols
                                        ? std::vector<QString>{QStringLiteral("."), QStringLiteral(","), QStringLiteral("?"), QStringLiteral("!"), QStringLiteral("'"),
                                                               QStringLiteral("_"), QStringLiteral("+"), QStringLiteral("=")}
                                        : std::vector<QString>{QStringLiteral("z"), QStringLiteral("x"), QStringLiteral("c"), QStringLiteral("v"), QStringLiteral("b"),
                                                               QStringLiteral("n"), QStringLiteral("m")};

  auto addCharKey = [this, upper](FlexItem* row, const QString& ch) {
    const QString out = (!m_symbols && upper) ? ch.toUpper() : ch;
    row->addChild(makeKey(out, IconId::None, ButtonVariant::Digit, [this, out]() {
                    if (m_onTypeChar) m_onTypeChar(out);
                    if (m_shifted) {
                      m_shifted = false;
                      rebuildKeys();
                    }
                  }),
                  1.0);
  };

  // Row 1
  auto* r1 = ui::HStack().spacing(T::Space::Xs).get();
  for (const QString& ch : row1) addCharKey(r1, ch);
  m_card->addChild(r1);

  // Row 2 (slightly inset for QWERTY)
  auto* r2 = ui::HStack()
                 .spacing(T::Space::Xs)
                 .padding(T::Space::None, m_symbols ? T::Space::None : T::Space::Lg)
                 .get();
  for (const QString& ch : row2) addCharKey(r2, ch);
  m_card->addChild(r2);

  // Row 3 (Shift + chars + Backspace)
  auto* r3 = ui::HStack().spacing(T::Space::Xs).get();
  auto* shiftBtn = makeKey(m_symbols ? QStringLiteral("#+") : QString{},
                           m_symbols ? IconId::None : IconId::ArrowUp,
                           (!m_symbols && m_shifted) ? ButtonVariant::Primary : ButtonVariant::Secondary,
                           [this]() {
                             if (!m_symbols) {
                               m_shifted = !m_shifted;
                               rebuildKeys();
                             }
                           });
  shiftBtn->setFixedWidth(56.0);
  r3->addChild(shiftBtn, 0.0);

  for (const QString& ch : row3) addCharKey(r3, ch);

  auto* bsBtn = makeKey({}, IconId::Delete, ButtonVariant::Secondary, [this]() {
    if (m_onBackspace) m_onBackspace();
  });
  bsBtn->setFixedWidth(56.0);
  r3->addChild(bsBtn, 0.0);
  m_card->addChild(r3);

  // Row 4 (123/ABC + Space + Submit + Close)
  auto* r4 = ui::HStack().spacing(T::Space::Xs).get();
  auto* modeBtn = makeKey(m_symbols ? QStringLiteral("ABC") : QStringLiteral("123"),
                          IconId::None, ButtonVariant::Secondary, [this]() {
                            m_symbols = !m_symbols;
                            m_shifted = false;
                            rebuildKeys();
                          });
  modeBtn->setFixedWidth(68.0);
  r4->addChild(modeBtn, 0.0);

  r4->addChild(makeKey(QStringLiteral("Space"), IconId::None, ButtonVariant::Digit, [this]() {
                 if (m_onTypeChar) m_onTypeChar(QStringLiteral(" "));
               }),
               1.0);

  auto* retBtn = makeKey({}, IconId::ArrowRight, ButtonVariant::Primary, [this]() {
    if (m_onSubmit) m_onSubmit();
  });
  retBtn->setFixedWidth(82.0);
  r4->addChild(retBtn, 0.0);

  auto* closeBtn = makeKey({}, IconId::Close, ButtonVariant::Secondary, [this]() {
    if (m_onClose) m_onClose();
  });
  closeBtn->setFixedWidth(44.0);
  r4->addChild(closeBtn, 0.0);

  m_card->addChild(r4);

  m_card->relayout(true);
  const QSizeF sz = m_card->fitContentNow();
  setImplicitSize(sz.width(), sz.height());
  setSize(sz);
  m_card->setSize(sz);
}

} // namespace lerp::greeter
