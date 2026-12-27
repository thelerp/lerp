#include "GreeterBootstrap.hpp"

#include <lerp/kit/ShellSurface.hpp>

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QPointer>
#include <QScreen>
#include <QTimer>

#include <iostream>

namespace lerp::greeter {

void initGuiApplication(const QString& appName) {
  QGuiApplication::setApplicationName(appName);
  QGuiApplication::setApplicationVersion(QStringLiteral("1.0.0"));
  QGuiApplication::setOrganizationName(QStringLiteral("Lerp"));
  lerp::kit::installSharedRenderLoop(true);
}

CliOptions parseCliOptions(const QGuiApplication& app,
                           const QString& description,
                           bool allowMenuOption,
                           bool allowEnvPreview) {
  QCommandLineParser parser;
  parser.setApplicationDescription(description);
  parser.addHelpOption();
  parser.addVersionOption();

  const QCommandLineOption optPreview(
      QStringLiteral("preview"),
      QStringLiteral("Run in standalone 1280x800 preview window"));
  const QCommandLineOption optScreenshot(
      QStringLiteral("screenshot"),
      QStringLiteral("Capture live rendered preview window to PNG path and exit"),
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
  if (allowMenuOption) {
    parser.addOption(optMenu);
  }
  parser.addOption(optClock);
  parser.addOption(optDark);
  parser.addOption(optLight);
  parser.addOption(optOsk);
  parser.process(app);

  CliOptions opts;
  opts.screenshotRequested = parser.isSet(optScreenshot);
  opts.screenshotPath = parser.value(optScreenshot);
  const bool envPreview =
      allowEnvPreview && (qEnvironmentVariable("LERP_GREETER_PREVIEW") == QStringLiteral("1"));
  opts.preview = parser.isSet(optPreview) || envPreview || opts.screenshotRequested;
  opts.clockOverride = parser.value(optClock);
  if (parser.isSet(optDark)) opts.darkOverride = true;
  else if (parser.isSet(optLight)) opts.darkOverride = false;
  opts.osk = parser.isSet(optOsk);
  if (allowMenuOption && parser.isSet(optMenu)) {
    opts.menu = parser.value(optMenu).trimmed().toLower();
  }
  return opts;
}

void schedulePreviewScreenshot(QGuiApplication& app,
                               GreeterWindow* window,
                               const QString& appName,
                               const QString& outPath) {
  QPointer<GreeterWindow> winPtr(window);
  QPointer<QGuiApplication> appPtr(&app);
  QTimer::singleShot(950, window, [winPtr, appPtr, appName, outPath]() {
    if (!winPtr || !appPtr) return;
    const QImage img = winPtr->grabWindow();
    if (img.isNull()) {
      std::cerr << appName.toStdString() << ": grabWindow() returned null image\n";
      appPtr->exit(1);
      return;
    }
    const QFileInfo fi(outPath);
    QDir().mkpath(fi.absolutePath());
    if (!img.save(outPath, "PNG")) {
      std::cerr << appName.toStdString() << ": failed to save screenshot to "
                << outPath.toStdString() << '\n';
      appPtr->exit(1);
      return;
    }
    std::cout << "Saved screenshot: " << outPath.toStdString()
              << " (" << img.width() << "x" << img.height() << ")\n";
    appPtr->exit(0);
  });
}

void WindowHost::activatePrimary(GreeterWindow* target) {
  for (auto& w : m_windows) {
    if (w) w->setPrimary(w.get() == target);
  }
  if (target) {
    target->focusPrimaryInput();
  }
}

GreeterWindow* WindowHost::spawnPreview(GreeterController* controller,
                                        bool lockMode,
                                        bool openOsk) {
  GreeterWindow::Options opts;
  opts.isPrimary = true;
  opts.preview = true;
  opts.lockMode = lockMode;
  opts.targetScreen = QGuiApplication::primaryScreen();

  auto win = std::make_unique<GreeterWindow>(controller, opts);
  auto* rawWin = win.get();
  m_windows.push_back(std::move(win));

  if (openOsk && controller) {
    controller->toggleOsk();
  }
  rawWin->show();
  return rawWin;
}

void WindowHost::spawnLiveWindows(QGuiApplication& app,
                                  GreeterController* controller,
                                  bool lockMode,
                                  std::function<bool()> isShuttingDown) {
  auto spawnForScreen = [this, controller, lockMode, isShuttingDown](QScreen* scr, bool isPrimary) {
    if (isShuttingDown && isShuttingDown()) return;
    if (lockMode && !scr) return;
    if (scr) {
      for (const auto& existing : m_windows) {
        if (existing && existing->screen() == scr) return;
      }
    }

    GreeterWindow::Options opts;
    opts.isPrimary = isPrimary;
    opts.preview = false;
    opts.lockMode = lockMode;
    opts.targetScreen = scr;
    auto win = std::make_unique<GreeterWindow>(controller, opts);
    auto* raw = win.get();
    raw->onRequestPrimary = [this, raw]() { activatePrimary(raw); };
    if (lockMode) {
      raw->show();
    } else {
      raw->showFullScreen();
    }
    m_windows.push_back(std::move(win));
  };

  const auto screens = QGuiApplication::screens();
  QScreen* primary = QGuiApplication::primaryScreen();
  if (!primary && !screens.isEmpty()) primary = screens.first();

  if (screens.isEmpty() && !lockMode) {
    spawnForScreen(nullptr, true);
  } else {
    for (QScreen* scr : screens) {
      spawnForScreen(scr, scr == primary);
    }
  }

  QObject::connect(&app, &QGuiApplication::screenAdded, &app, [this, spawnForScreen](QScreen* scr) {
    spawnForScreen(scr, m_windows.empty());
  });
  QObject::connect(&app, &QGuiApplication::screenRemoved, &app, [this](QScreen* scr) {
    bool removedPrimary = false;
    std::erase_if(m_windows, [&](const auto& w) {
      if (w && w->screen() == scr) {
        removedPrimary = removedPrimary || w->isPrimary();
        w->close();
        return true;
      }
      return false;
    });
    if (removedPrimary && !m_windows.empty()) {
      activatePrimary(m_windows.front().get());
    }
  });
}

void WindowHost::closeAll() {
  for (auto& w : m_windows) {
    if (w) w->close();
  }
  m_windows.clear();
}

} // namespace lerp::greeter
