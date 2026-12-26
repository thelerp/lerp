#include "core/GreeterController.hpp"
#include "ui/GreeterWindow.hpp"

#include <lerp/kit/ShellSurface.hpp>
#include <lerp/kit/UI.hpp>

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QScreen>
#include <QTimer>

#include <iostream>
#include <memory>
#include <optional>
#include <vector>

int main(int argc, char** argv) {
  // Configure 8-bit/channel RGBA8888 surface format, PassThrough fractional HiDPI,
  // and NativeTextRendering before constructing QGuiApplication so Wayland/EGL
  // never selects a 16-bit RGB565 framebuffer.
  lerp::kit::configureProcessDefaults();

  QGuiApplication app(argc, argv);
  QGuiApplication::setApplicationName(QStringLiteral("lerp-greeter"));
  QGuiApplication::setApplicationVersion(QStringLiteral("1.0.0"));
  QGuiApplication::setOrganizationName(QStringLiteral("Lerp"));

  lerp::kit::installSharedRenderLoop(true);

  QCommandLineParser parser;
  parser.setApplicationDescription(QStringLiteral("Native C++23 LerpKit Wayland greeter for greetd"));
  parser.addHelpOption();
  parser.addVersionOption();

  const QCommandLineOption optPreview(
      QStringLiteral("preview"),
      QStringLiteral("Run in standalone 1280x800 preview window with mock auth"));
  const QCommandLineOption optScreenshot(
      QStringLiteral("screenshot"),
      QStringLiteral("Capture live rendered window to PNG path and exit"),
      QStringLiteral("path"));
  const QCommandLineOption optMenu(
      QStringLiteral("menu"),
      QStringLiteral("Open initial menu in preview mode (power|kb|a11y|session)"),
      QStringLiteral("name"));
  const QCommandLineOption optClock(
      QStringLiteral("clock"),
      QStringLiteral("Override clock text in preview mode (e.g. 09:41)"),
      QStringLiteral("HH:MM"));
  const QCommandLineOption optDark(
      QStringLiteral("dark"),
      QStringLiteral("Force dark mode in preview"));
  const QCommandLineOption optLight(
      QStringLiteral("light"),
      QStringLiteral("Force light mode in preview"));
  const QCommandLineOption optOsk(
      QStringLiteral("osk"),
      QStringLiteral("Open on-screen keyboard in preview mode"));

  parser.addOption(optPreview);
  parser.addOption(optScreenshot);
  parser.addOption(optMenu);
  parser.addOption(optClock);
  parser.addOption(optDark);
  parser.addOption(optLight);
  parser.addOption(optOsk);
  parser.process(app);

  const bool envPreview = (qEnvironmentVariable("LERP_GREETER_PREVIEW") == QStringLiteral("1"));
  const bool screenshotRequested = parser.isSet(optScreenshot);
  const bool previewMode = parser.isSet(optPreview) || envPreview || screenshotRequested;

  std::optional<bool> darkOverride;
  if (parser.isSet(optDark)) darkOverride = true;
  else if (parser.isSet(optLight)) darkOverride = false;

  lerp::greeter::GreeterController controller;
  QObject::connect(&controller, &lerp::greeter::GreeterController::quitRequested,
                   &app, &QCoreApplication::quit);

  controller.initialize(previewMode, parser.value(optClock), darkOverride);

  std::vector<std::unique_ptr<lerp::greeter::GreeterWindow>> windows;

  auto activatePrimary = [&windows](lerp::greeter::GreeterWindow* target) {
    for (auto& w : windows) {
      w->setPrimary(w.get() == target);
    }
    if (target) {
      target->focusPrimaryInput();
    }
  };

  if (previewMode) {
    lerp::greeter::GreeterWindow::Options opts;
    opts.isPrimary = true;
    opts.preview = true;
    opts.targetScreen = QGuiApplication::primaryScreen();

    auto win = std::make_unique<lerp::greeter::GreeterWindow>(&controller, opts);
    auto* rawWin = win.get();
    windows.push_back(std::move(win));

    if (parser.isSet(optOsk)) {
      controller.toggleOsk();
    }

    rawWin->show();

    if (parser.isSet(optMenu)) {
      const QString m = parser.value(optMenu).trimmed().toLower();
      lerp::greeter::GreeterMenuPanel::Mode mode = lerp::greeter::GreeterMenuPanel::Mode::None;
      if (m == QStringLiteral("power")) mode = lerp::greeter::GreeterMenuPanel::Mode::Power;
      else if (m == QStringLiteral("kb") || m == QStringLiteral("keyboard"))
        mode = lerp::greeter::GreeterMenuPanel::Mode::Keyboard;
      else if (m == QStringLiteral("a11y") || m == QStringLiteral("accessibility"))
        mode = lerp::greeter::GreeterMenuPanel::Mode::Accessibility;
      else if (m == QStringLiteral("session")) mode = lerp::greeter::GreeterMenuPanel::Mode::Session;
      if (mode != lerp::greeter::GreeterMenuPanel::Mode::None) {
        QTimer::singleShot(350, rawWin, [rawWin, mode]() { rawWin->openMenu(mode); });
      }
    }

    if (screenshotRequested) {
      const QString outPath = parser.value(optScreenshot);
      QTimer::singleShot(950, rawWin, [rawWin, outPath, &app]() {
        const QImage img = rawWin->grabWindow();
        if (img.isNull()) {
          std::cerr << "lerp-greeter: grabWindow() returned null image\n";
          app.exit(1);
          return;
        }
        const QFileInfo fi(outPath);
        QDir().mkpath(fi.absolutePath());
        if (!img.save(outPath, "PNG")) {
          std::cerr << "lerp-greeter: failed to save screenshot to " << outPath.toStdString() << '\n';
          app.exit(1);
          return;
        }
        std::cout << "Saved screenshot: " << outPath.toStdString()
                  << " (" << img.width() << "x" << img.height() << ")\n";
        app.exit(0);
      });
    }
  } else {
    const auto screens = QGuiApplication::screens();
    QScreen* primary = QGuiApplication::primaryScreen();
    if (!primary && !screens.isEmpty()) primary = screens.first();

    auto spawnForScreen = [&](QScreen* scr, bool isPrimary) {
      lerp::greeter::GreeterWindow::Options opts;
      opts.isPrimary = isPrimary;
      opts.preview = false;
      opts.targetScreen = scr;
      auto win = std::make_unique<lerp::greeter::GreeterWindow>(&controller, opts);
      auto* raw = win.get();
      raw->onRequestPrimary = [raw, &activatePrimary]() { activatePrimary(raw); };
      raw->showFullScreen();
      windows.push_back(std::move(win));
    };

    if (screens.isEmpty()) {
      spawnForScreen(nullptr, true);
    } else {
      for (QScreen* scr : screens) {
        spawnForScreen(scr, scr == primary);
      }
    }

    QObject::connect(&app, &QGuiApplication::screenAdded, &app, [&](QScreen* scr) {
      spawnForScreen(scr, windows.empty());
    });
    QObject::connect(&app, &QGuiApplication::screenRemoved, &app, [&](QScreen* scr) {
      bool removedPrimary = false;
      std::erase_if(windows, [&](const auto& w) {
        if (w->screen() == scr) {
          removedPrimary = removedPrimary || w->isPrimary();
          w->close();
          return true;
        }
        return false;
      });
      if (removedPrimary && !windows.empty()) {
        activatePrimary(windows.front().get());
      }
    });
  }

  return app.exec();
}
