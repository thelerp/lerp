#pragma once

#include "core/GreeterController.hpp"

#include <lerp/kit/UI.hpp>

#include <QPointer>
#include <QQuickItem>
#include <QString>

#include <functional>

namespace lerp::greeter {

// Pure C++23 LerpKit On-Screen Keyboard drawer (QWERTY + Shift + Symbols + Backspace + Enter).
class GreeterOskPanel final : public QQuickItem {
  Q_OBJECT
public:
  explicit GreeterOskPanel(GreeterController* controller,
                           QQuickItem* glassBackdrop,
                           QQuickItem* parent = nullptr);
  ~GreeterOskPanel() override = default;

  void setOnTypeChar(std::function<void(const QString&)> cb) { m_onTypeChar = std::move(cb); }
  void setOnBackspace(std::function<void()> cb) { m_onBackspace = std::move(cb); }
  void setOnSubmit(std::function<void()> cb) { m_onSubmit = std::move(cb); }
  void setOnClose(std::function<void()> cb) { m_onClose = std::move(cb); }

  void setMaxWidth(qreal maxW);

private:
  void syncCardStyle();
  void rebuildKeys();
  lerp::kit::Button* makeKey(const QString& label,
                             lerp::kit::IconId icon,
                             lerp::kit::ButtonVariant variant,
                             std::function<void()> onClick);

  QPointer<GreeterController> m_ctrl;
  QPointer<QQuickItem> m_backdrop;
  lerp::kit::FlexItem* m_card = nullptr;
  qreal m_maxWidth = 560.0;
  bool m_shifted = false;
  bool m_symbols = false;

  std::function<void(const QString&)> m_onTypeChar;
  std::function<void()> m_onBackspace;
  std::function<void()> m_onSubmit;
  std::function<void()> m_onClose;
};

} // namespace lerp::greeter
