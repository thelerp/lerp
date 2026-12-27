#include "core/GreeterController.hpp"
#include "ui/GreeterBootstrap.hpp"

#include <lerp/kit/UI.hpp>

#include <QGuiApplication>
#include <QTimer>

int main(int argc, char** argv) {
  // Configure RGBA8888 surface format, fractional HiDPI, and native text rendering
  // before creating QGuiApplication so Wayland/EGL never selects RGB565.
  lerp::kit::configureProcessDefaults();

  QGuiApplication app(argc, argv);
  const QString appName = QStringLiteral("lerp-greeter");
  lerp::greeter::initGuiApplication(appName);

  const lerp::greeter::CliOptions cli = lerp::greeter::parseCliOptions(
      app,
      QStringLiteral("Lerp display greeter"),
      /*allowMenuOption=*/true,
      /*allowEnvPreview=*/true);

  lerp::greeter::GreeterController controller;
  QObject::connect(&controller, &lerp::greeter::GreeterController::quitRequested,
                   &app, &QCoreApplication::quit);

  controller.initialize(cli.preview, cli.clockOverride, cli.darkOverride);

  lerp::greeter::WindowHost host;
  if (cli.preview) {
    auto* rawWin = host.spawnPreview(&controller, /*lockMode=*/false, cli.osk);

    if (!cli.menu.isEmpty()) {
      lerp::greeter::GreeterMenuPanel::Mode mode = lerp::greeter::GreeterMenuPanel::Mode::None;
      if (cli.menu == QStringLiteral("power")) mode = lerp::greeter::GreeterMenuPanel::Mode::Power;
      else if (cli.menu == QStringLiteral("kb") || cli.menu == QStringLiteral("keyboard"))
        mode = lerp::greeter::GreeterMenuPanel::Mode::Keyboard;
      else if (cli.menu == QStringLiteral("a11y") || cli.menu == QStringLiteral("accessibility"))
        mode = lerp::greeter::GreeterMenuPanel::Mode::Accessibility;
      else if (cli.menu == QStringLiteral("session"))
        mode = lerp::greeter::GreeterMenuPanel::Mode::Session;
      if (mode != lerp::greeter::GreeterMenuPanel::Mode::None) {
        QTimer::singleShot(350, rawWin, [rawWin, mode]() { rawWin->openMenu(mode); });
      }
    }

    if (cli.screenshotRequested) {
      lerp::greeter::schedulePreviewScreenshot(app, rawWin, appName, cli.screenshotPath);
    }
  } else {
    host.spawnLiveWindows(app, &controller, /*lockMode=*/false);
  }

  return app.exec();
}
