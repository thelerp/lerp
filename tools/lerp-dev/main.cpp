#include "bench.h"
#include "catalog.h"
#include "checks.h"
#include "dialog_prompt.h"
#include "imageops.h"
#include "io.h"
#include "keybinds.h"
#include "manifest.h"
#include "sanitize.h"
#include "plugin.h"
#include "probes.h"
#include "repo.h"
#include "share_picker.h"
#include "shortcuts.h"
#include "sounds.h"
#include "socket.h"
#include "theme.h"
#include "toml.h"
#include "tone.h"
#include "uivisual.h"

#include <QCoreApplication>
#include <QStringList>
#include <QTextStream>

namespace {

struct CommandEntry {
    const char *name;
    int (*handler)(const QStringList &);
};

constexpr CommandEntry kCommands[] = {
    {"bench", benchMain},
    {"manifest", manifestMain},
    {"lua-check", luaCheckMain},
    {"timer-check", timerCheckMain},
    {"naming-check", namingCheckMain},
    {"license-check", licenseCheckMain},
    {"motion-literal-check", motionCheckMain},
    {"export-scan", exportScanMain},
    {"sanitize-config", sanitizeConfigMain},
    {"sanitize-env", sanitizeEnvMain},
    {"strip-user-block", stripUserBlockMain},
    {"merge-user-block", mergeUserBlockMain},
    {"remove-hypridle-hook", removeHypridleHookMain},
    {"enable-sleep-lock", enableSleepLockMain},
    {"repo", repoMain},
    {"tone", toneMain},
    {"keybinds", keybindsMain},
    {"theme", themeMain},
    {"toml-get", tomlGetMain},
    {"sounds", soundsMain},
    {"ui-visual", uiVisualMain},
    {"image-compare", imageCompareMain},
    {"image-crop", imageCropMain},
    {"plugin", pluginMain},
    {"plugin-lint", pluginLintMain},
    {"catalog", catalogMain},
    {"socket-hold", socketHoldMain},
    {"share-picker", sharePickerMain},
    {"dialog-prompt", dialogPromptMain},
    {"shortcuts", shortcutsMain},
    {"ppm-pixel", ppmPixelMain},
    {"probe-cap", probeCapMain},
    {"probe-avcodec", probeAvcodecMain},
};

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("lerp-dev"));

    QStringList arguments = app.arguments();
    if (!arguments.isEmpty())
        arguments.takeFirst();
    int code = 2;
    if (arguments.isEmpty() || arguments.first() == QLatin1String("--help")
        || arguments.first() == QLatin1String("-h")) {
        err() << "usage: lerp-dev <command> [args]\ncommands: ";
        bool first = true;
        for (const auto &entry : kCommands) {
            if (!first)
                err() << ", ";
            err() << entry.name;
            first = false;
        }
        err() << '\n';
    } else {
        const QString command = arguments.takeFirst();
        bool matched = false;
        for (const auto &entry : kCommands) {
            if (command == QLatin1String(entry.name)) {
                code = entry.handler(arguments);
                matched = true;
                break;
            }
        }
        if (!matched)
            err() << "lerp-dev: unknown command: " << command << "\n";
    }
    err().flush();
    out().flush();
    return code;
}
