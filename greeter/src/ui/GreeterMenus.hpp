#pragma once

#include "core/GreeterController.hpp"

#include <lerp/kit/UI.hpp>

#include <QPointer>
#include <QQuickItem>
#include <QString>

#include <functional>

namespace lerp::greeter {

// Pure C++23 LerpKit Liquid Glass popover menu for Keyboard Layouts,
// Accessibility, Session Picker, and Power Actions.
class GreeterMenuPanel final : public QQuickItem {
  Q_OBJECT
public:
  enum class Mode {
    None,
    Power,
    Keyboard,
    Accessibility,
    Session,
  };

  explicit GreeterMenuPanel(GreeterController* controller,
                            QQuickItem* glassBackdrop,
                            QQuickItem* parent = nullptr);
  ~GreeterMenuPanel() override = default;

  void setMode(Mode mode);
  [[nodiscard]] Mode mode() const noexcept { return m_mode; }

  void setOnClose(std::function<void()> cb) { m_onClose = std::move(cb); }
  void setOnPickOtherUser(std::function<void()> cb) { m_onPickOtherUser = std::move(cb); }

  void rebuild();

private:
  void syncCardStyle();
  QQuickItem* makeSectionHeader(const QString& title);
  QQuickItem* makeMenuRow(const QString& label,
                          lerp::kit::IconId icon,
                          const QString& badge,
                          bool checked,
                          bool bold,
                          bool armed,
                          std::function<void()> onClick);
  QQuickItem* makeSwitchRow(const QString& label,
                            bool checked,
                            std::function<void(bool)> onToggled);

  QPointer<GreeterController> m_ctrl;
  QPointer<QQuickItem> m_backdrop;
  lerp::kit::FlexItem* m_card = nullptr;
  Mode m_mode = Mode::None;
  std::function<void()> m_onClose;
  std::function<void()> m_onPickOtherUser;
};

} // namespace lerp::greeter
