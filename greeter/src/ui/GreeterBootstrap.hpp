#pragma once

#include "core/GreeterController.hpp"
#include "ui/GreeterWindow.hpp"

#include <QGuiApplication>
#include <QString>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace lerp::greeter {

struct CliOptions {
  bool preview = false;
  bool screenshotRequested = false;
  QString screenshotPath;
  QString clockOverride;
  std::optional<bool> darkOverride;
  bool osk = false;
  QString menu;
};

void initGuiApplication(const QString& appName);

[[nodiscard]] CliOptions parseCliOptions(const QGuiApplication& app,
                                         const QString& description,
                                         bool allowMenuOption,
                                         bool allowEnvPreview);

void schedulePreviewScreenshot(QGuiApplication& app,
                               GreeterWindow* window,
                               const QString& appName,
                               const QString& outPath);

class WindowHost final {
public:
  void activatePrimary(GreeterWindow* target);
  GreeterWindow* spawnPreview(GreeterController* controller, bool lockMode, bool openOsk);
  void spawnLiveWindows(QGuiApplication& app,
                        GreeterController* controller,
                        bool lockMode,
                        std::function<bool()> isShuttingDown = {});
  void closeAll();

private:
  std::vector<std::unique_ptr<GreeterWindow>> m_windows;
};

} // namespace lerp::greeter
