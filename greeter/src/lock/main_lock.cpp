#include "core/GreeterController.hpp"
#include "lock/InstanceLock.hpp"
#include "ui/GreeterBootstrap.hpp"

#include <lerp/kit/ShellSurface.hpp>
#include <lerp/kit/UI.hpp>

#include <QGuiApplication>
#include <QPointer>

#include <iostream>
#include <memory>

int main(int argc, char** argv) {
  lerp::kit::configureProcessDefaults();

  QGuiApplication app(argc, argv);
  const QString appName = QStringLiteral("lerp-lock");
  lerp::greeter::initGuiApplication(appName);

  const lerp::greeter::CliOptions cli = lerp::greeter::parseCliOptions(
      app,
      QStringLiteral("Lerp screen locker"),
      /*allowMenuOption=*/false,
      /*allowEnvPreview=*/false);

  lerp::greeter::InstanceLock instanceLock;
  if (!cli.preview) {
    if (!instanceLock.acquire()) {
      std::cerr << "lerp-lock: another instance is already active\n";
      return 0;
    }
  }

  lerp::greeter::GreeterController controller;
  controller.initializeLock(cli.preview, cli.clockOverride, cli.darkOverride);

  struct LockRuntime {
    lerp::greeter::WindowHost host;
    bool unlocking = false;
    int exitCode = 0;
  };
  auto state = std::make_shared<LockRuntime>();
  QPointer<QGuiApplication> appPtr(&app);

  auto teardownAndQuit = [state, appPtr](bool doUnlock, int code) {
    if (state->unlocking) return;
    state->unlocking = true;
    state->exitCode = code;
    if (doUnlock) {
      lerp::kit::unlockSessionLock();
    }
    state->host.closeAll();
    if (appPtr) {
      appPtr->exit(code);
    }
  };

  QObject::connect(&controller, &lerp::greeter::GreeterController::quitRequested, &app,
                   [teardownAndQuit]() { teardownAndQuit(/*doUnlock=*/false, /*code=*/0); });
  QObject::connect(&controller, &lerp::greeter::GreeterController::unlockRequested, &app,
                   [teardownAndQuit, isPreview = cli.preview]() {
                     teardownAndQuit(/*doUnlock=*/!isPreview, /*code=*/0);
                   });

  if (cli.preview) {
    auto* rawWin = state->host.spawnPreview(&controller, /*lockMode=*/true, cli.osk);
    if (cli.screenshotRequested) {
      lerp::greeter::schedulePreviewScreenshot(app, rawWin, appName, cli.screenshotPath);
    }
  } else {
    lerp::kit::SessionLockCallbacks lockCbs;
    lockCbs.onLocked = []() {};
    lockCbs.onFinished = [teardownAndQuit]() {
      teardownAndQuit(/*doUnlock=*/false, /*code=*/1);
    };

    if (!lerp::kit::acquireSessionLock(lockCbs)) {
      std::cerr << "lerp-lock: failed to acquire Wayland ext-session-lock-v1 lock\n";
      return 1;
    }

    state->host.spawnLiveWindows(
        app, &controller, /*lockMode=*/true, [state]() { return state->unlocking; });
  }

  if (state->unlocking) {
    return state->exitCode;
  }
  return app.exec();
}
