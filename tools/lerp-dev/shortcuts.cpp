#include "shortcuts.h"
#include "io.h"
#include "util.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>

namespace {

struct BuiltinShortcut {
    QString id;
    QString category;
    QString title;
    QString defaultChord;
    QString lua;
    bool defaultEnabled = true;
};

struct ShortcutOverride {
    bool hasChord = false;
    QString chord;
    bool hasEnabled = false;
    bool enabled = true;
};

struct CustomShortcut {
    QString id;
    QString title;
    QString chord;
    QString command;
    bool enabled = true;
};

struct ShortcutState {
    QMap<QString, ShortcutOverride> overrides;
    QList<CustomShortcut> custom;
};

QString luaStr(const QString &s)
{
    QString out;
    out.reserve(s.size() + 4);
    out.append(QLatin1Char('"'));
    for (const QChar c : s) {
        const ushort u = c.unicode();
        if (u == 0 || u == '\r')
            continue;
        if (u == '\n' || u == '\t')
            out.append(QLatin1Char(' '));
        else if (u == '\\')
            out.append(QStringLiteral("\\\\"));
        else if (u == '"')
            out.append(QStringLiteral("\\\""));
        else if (u < 0x20)
            continue;
        else
            out.append(c);
    }
    out.append(QLatin1Char('"'));
    return out;
}

QString shSingleQuote(const QString &s)
{
    QString out = s;
    out.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
    return QLatin1Char('\'') + out + QLatin1Char('\'');
}

QString luaUnbind(const QString &chord)
{
    return QStringLiteral("pcall(hl.unbind, %1)").arg(luaStr(chord));
}

QString luaBind(const QString &chord, const QString &luaAction)
{
    return QStringLiteral("hl.bind(%1, %2)").arg(luaStr(chord), luaAction);
}

QString luaExecCmd(const QString &cmd)
{
    return QStringLiteral("hl.dsp.exec_cmd(%1)").arg(luaStr(cmd));
}

QString cfgSh(const QString &rel, const QString &args = QString())
{
    static const QString kXdgCfg = QStringLiteral(
        "(os.getenv(\"XDG_CONFIG_HOME\") or ((os.getenv(\"HOME\") or \"\") .. \"/.config\"))");
    const QString tail = args.isEmpty() ? QString() : (QLatin1Char(' ') + args);
    return QStringLiteral("hl.dsp.exec_cmd(\"sh '\" .. %1 .. \"/%2'%3\")")
        .arg(kXdgCfg, rel, tail);
}

QString assetSh(const QString &name, const QString &args = QString())
{
    static const QString kXdgData = QStringLiteral(
        "(os.getenv(\"XDG_DATA_HOME\") or ((os.getenv(\"HOME\") or \"\") .. \"/.local/share\"))");
    const QString tail = args.isEmpty() ? QString() : (QLatin1Char(' ') + args);

    const QString here = qEnvironmentVariable("LERP_ASSETS_DIR");
    const QString installedAssets = dataHome() + QStringLiteral("/lerp/qml/LerpCore/assets");
    if (!here.isEmpty()) {
        const QString cand = here + QLatin1Char('/') + name;
        if (QFileInfo(cand).isFile()) {
            const QString canonHere = QFileInfo(here).canonicalFilePath();
            const QString canonInst = QFileInfo(installedAssets).canonicalFilePath();
            if (canonHere.isEmpty() || canonHere != canonInst)
                return luaExecCmd(QStringLiteral("sh ") + shSingleQuote(cand) + tail);
        }
    }
    return QStringLiteral("hl.dsp.exec_cmd(\"sh '\" .. %1 .. \"/lerp/qml/LerpCore/assets/%2'%3\")")
        .arg(kXdgData, name, tail);
}

QList<BuiltinShortcut> buildBuiltins()
{
    static const QString kXdgBin = QStringLiteral(
        "(os.getenv(\"XDG_BIN_HOME\") or ((os.getenv(\"HOME\") or \"\") .. \"/.local/bin\"))");

    QList<BuiltinShortcut> list;
    auto add = [&](const char *id, const char *cat, const char *title,
                   const char *chord, const QString &lua, bool defEn = true) {
        list.append({
            QString::fromLatin1(id),
            QString::fromLatin1(cat),
            QString::fromLatin1(title),
            QString::fromLatin1(chord),
            lua,
            defEn,
        });
    };

    add("win.menubar", "Dock", "Show / Hide Menu Bar", "SUPER + SHIFT + B",
        QStringLiteral("hl.dsp.global(\"lerp:bar-toggle\")"));
    add("win.titlebars", "Dock", "Show / Hide Title Bars", "SUPER + SHIFT + W",
        QStringLiteral("hl.dsp.exec_cmd(\"sh '\" .. %1 .. \"/hypr-titlebars'\")").arg(kXdgBin));
    add("shell.wallpapers", "Dock", "Open Wallpaper Picker", "CTRL + ALT + W",
        QStringLiteral("hl.dsp.global(\"lerp:wallpapers\")"));

    add("disp.bright_down", "Display", "Decrease display brightness", "XF86MonBrightnessDown",
        QStringLiteral("hl.dsp.global(\"lerp:hardware-brightness-down\")"));
    add("disp.bright_up", "Display", "Increase display brightness", "XF86MonBrightnessUp",
        QStringLiteral("hl.dsp.global(\"lerp:hardware-brightness-up\")"));

    add("shell.switcher_next", "Mission Control", "Switch to Next App", "ALT + TAB",
        QStringLiteral("hl.dsp.global(\"lerp:switcher-next\")"));
    add("shell.switcher_prev", "Mission Control", "Switch to Previous App", "ALT + SHIFT + TAB",
        QStringLiteral("hl.dsp.global(\"lerp:switcher-prev\")"));
    for (int i = 1; i <= 5; ++i) {
        list.append({
            QStringLiteral("ws.%1").arg(i),
            QStringLiteral("Mission Control"),
            QStringLiteral("Switch to Desktop %1").arg(i),
            QStringLiteral("SUPER + %1").arg(i),
            QStringLiteral("hl.dsp.focus({ workspace = %1 })").arg(i),
            true,
        });
    }
    add("ws.special", "Mission Control", "Toggle Scratchpad Desktop", "SUPER + S",
        QStringLiteral("hl.dsp.workspace.toggle_special(\"magic\")"));
    add("ws.move_special", "Mission Control", "Move Window to Scratchpad", "SUPER + SHIFT + S",
        QStringLiteral("hl.dsp.window.move({ workspace = \"special:magic\" })"));

    add("win.close", "Windows", "Close Window", "SUPER + W",
        QStringLiteral("hl.dsp.window.close()"));
    add("win.close_alt", "Windows", "Close Window (Alternate)", "SUPER + Q",
        QStringLiteral("hl.dsp.window.close()"));
    add("win.float", "Windows", "Toggle Floating Window", "SUPER + CTRL + T",
        QStringLiteral("hl.dsp.window.float({ action = \"toggle\" })"));
    add("win.workspace_mode", "Windows", "Toggle Workspace Tiling", "SUPER + T",
        QStringLiteral("hl.dsp.exec_cmd(\"hyprctl eval 'hl.lerp.decor.toggle_workspace_mode()'\")"));
    add("win.split", "Windows", "Toggle Split Direction", "SUPER + J",
        QStringLiteral("hl.dsp.layout(\"togglesplit\")"));

    add("app.terminal", "Keyboard", "Open Terminal", "SUPER + Return",
        QStringLiteral("hl.dsp.exec_cmd(\"sh -c 'for t in ${LERP_TERMINAL:-} kitty foot alacritty wezterm ghostty konsole; do [ -n \\\"$t\\\" ] && command -v \\\"$t\\\" >/dev/null 2>&1 && exec \\\"$t\\\"; done'\")"));
    add("app.files", "Keyboard", "Open File Manager", "SUPER + E",
        QStringLiteral("hl.dsp.exec_cmd(\"sh -c 'xdg-open \\\"$HOME\\\"'\")"));
    add("app.browser", "Keyboard", "Open Browser", "SUPER + B",
        QStringLiteral("hl.dsp.exec_cmd(\"sh -c 'for b in zen-browser zen firefox chromium google-chrome-stable brave; do command -v \\\"$b\\\" >/dev/null 2>&1 && exec \\\"$b\\\"; done'\")"));
    add("app.settings", "Keyboard", "Open System Settings", "SUPER + comma",
        QStringLiteral("hl.dsp.global(\"lerp:settings\")"));
    add("shell.lock", "Keyboard", "Lock Screen", "SUPER + L",
        cfgSh(QStringLiteral("quickshell/LerpLock/lock-via-ipc.sh")));

    add("shot.region", "Screenshots", "Copy picture of selected area to the clipboard", "PRINT",
        QStringLiteral("hl.dsp.global(\"lerp:screenshot-region\")"));
    add("shot.screen", "Screenshots", "Save picture of screen as a file", "SHIFT + PRINT",
        QStringLiteral("hl.dsp.exec_cmd(\"sh -c 'grim \\\"${XDG_PICTURES_DIR:-$HOME/Pictures}/Screenshot-$(date +%Y%m%d-%H%M%S).png\\\"'\")"),
        false);

    add("shell.spotlight", "Spotlight", "Show Spotlight search", "SUPER + Space",
        QStringLiteral("hl.dsp.global(\"lerp:spotlight\")"));
    add("shell.clipboard", "Spotlight", "Show Clipboard history", "SUPER + V",
        QStringLiteral("hl.dsp.global(\"lerp:clipboard\")"));
    add("shell.emoji", "Spotlight", "Show Emoji & Symbols", "SUPER + period",
        QStringLiteral("hl.dsp.global(\"lerp:emoji\")"));

    add("a11y.invert", "Accessibility", "Invert colours", "CTRL + ALT + SUPER + 8",
        assetSh(QStringLiteral("a11y-hypr.sh"), QStringLiteral("invert-toggle")), false);
    add("a11y.zoom_toggle", "Accessibility", "Turn zoom on or off", "ALT + SUPER + 8",
        assetSh(QStringLiteral("a11y-hypr.sh"), QStringLiteral("zoom-toggle")), false);
    add("a11y.zoom_in", "Accessibility", "Zoom in", "ALT + SUPER + equal",
        assetSh(QStringLiteral("a11y-hypr.sh"), QStringLiteral("zoom-step 0.5")), false);
    add("a11y.zoom_out", "Accessibility", "Zoom out", "ALT + SUPER + minus",
        assetSh(QStringLiteral("a11y-hypr.sh"), QStringLiteral("zoom-step -0.5")), false);

    return list;
}

QString stateJsonPath()
{
    return configHome() + QStringLiteral("/lerp/shortcuts.json");
}

QString outLuaPath()
{
    return configHome() + QStringLiteral("/lerp/shortcuts.lua");
}

ShortcutState loadState()
{
    ShortcutState st;
    QFile f(stateJsonPath());
    if (!f.open(QIODevice::ReadOnly))
        return st;
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return st;
    const QJsonObject root = doc.object();

    const QJsonObject ovObj = root.value(QStringLiteral("overrides")).toObject();
    for (auto it = ovObj.constBegin(); it != ovObj.constEnd(); ++it) {
        if (!it.value().isObject())
            continue;
        const QJsonObject o = it.value().toObject();
        ShortcutOverride ov;
        if (o.contains(QStringLiteral("chord"))) {
            ov.hasChord = true;
            ov.chord = o.value(QStringLiteral("chord")).toString();
        }
        if (o.contains(QStringLiteral("enabled"))) {
            ov.hasEnabled = true;
            ov.enabled = o.value(QStringLiteral("enabled")).toBool(true);
        }
        st.overrides.insert(it.key(), ov);
    }

    for (const QJsonValue &v : root.value(QStringLiteral("custom")).toArray()) {
        if (!v.isObject())
            continue;
        const QJsonObject c = v.toObject();
        st.custom.append({
            c.value(QStringLiteral("id")).toString(),
            c.value(QStringLiteral("title")).toString(QStringLiteral("Custom Shortcut")),
            c.value(QStringLiteral("chord")).toString(),
            c.value(QStringLiteral("command")).toString(),
            c.value(QStringLiteral("enabled")).toBool(true),
        });
    }
    return st;
}

bool atomicWriteText(const QString &path,
                     const QByteArray &bytes,
                     QFileDevice::Permissions perms)
{
    const QFileInfo fi(path);
    if (!QDir().mkpath(fi.absolutePath()))
        return false;
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly))
        return false;
    if (!sf.setPermissions(perms) || sf.write(bytes) != bytes.size()) {
        sf.cancelWriting();
        return false;
    }
    return sf.commit();
}

bool writeStateAndLua(const ShortcutState &state, const QList<BuiltinShortcut> &builtins)
{
    constexpr QFileDevice::Permissions kMode0600 =
        QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    constexpr QFileDevice::Permissions kMode0644 =
        kMode0600 | QFileDevice::ReadGroup | QFileDevice::ReadOther;

    QJsonObject ovObj;
    for (auto it = state.overrides.constBegin(); it != state.overrides.constEnd(); ++it) {
        QJsonObject o;
        if (it->hasChord)
            o.insert(QStringLiteral("chord"), it->chord);
        if (it->hasEnabled)
            o.insert(QStringLiteral("enabled"), it->enabled);
        ovObj.insert(it.key(), o);
    }

    QJsonArray cuArr;
    for (const CustomShortcut &c : state.custom) {
        cuArr.append(QJsonObject{
            {QStringLiteral("id"), c.id},
            {QStringLiteral("title"), c.title},
            {QStringLiteral("chord"), c.chord},
            {QStringLiteral("command"), c.command},
            {QStringLiteral("enabled"), c.enabled},
        });
    }

    const QJsonObject root{
        {QStringLiteral("overrides"), ovObj},
        {QStringLiteral("custom"), cuArr},
    };
    if (!atomicWriteText(stateJsonPath(), QJsonDocument(root).toJson(QJsonDocument::Indented), kMode0600))
        return false;

    QStringList lines = {
        QStringLiteral("-- Generated by Lerp Settings -> Keyboard -> Keyboard Shortcuts."),
        QStringLiteral("-- Do not edit by hand; changes here are managed via shortcuts.json."),
    };
    for (const BuiltinShortcut &b : builtins) {
        const auto it = state.overrides.constFind(b.id);
        if (it == state.overrides.constEnd())
            continue;
        const bool enabled = it->hasEnabled ? it->enabled : b.defaultEnabled;
        const QString chord = (it->hasChord ? it->chord : b.defaultChord).trimmed();
        if (chord != b.defaultChord || !enabled)
            lines.append(luaUnbind(b.defaultChord));
        if (enabled && !chord.isEmpty()) {
            lines.append(luaUnbind(chord));
            lines.append(luaBind(chord, b.lua));
        }
    }
    for (const CustomShortcut &c : state.custom) {
        const QString chord = c.chord.trimmed();
        const QString cmd = c.command.trimmed();
        if (c.enabled && !chord.isEmpty() && !cmd.isEmpty()) {
            lines.append(luaUnbind(chord));
            lines.append(luaBind(chord, luaExecCmd(cmd)));
        }
    }
    return atomicWriteText(outLuaPath(), (lines.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8(), kMode0644);
}

bool saveOrFail(const ShortcutState &state, const QList<BuiltinShortcut> &builtins)
{
    if (writeStateAndLua(state, builtins))
        return true;
    err() << "shortcuts: failed to write state\n";
    return false;
}

void hyprEval(const QString &code)
{
    if (code.isEmpty() || qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE").isEmpty())
        return;
    QProcess proc;
    proc.setStandardOutputFile(QProcess::nullDevice());
    proc.setStandardErrorFile(QProcess::nullDevice());
    proc.start(QStringLiteral("hyprctl"), {QStringLiteral("eval"), code});
    if (proc.waitForStarted(2000) && !proc.waitForFinished(2000)) {
        proc.kill();
        proc.waitForFinished(200);
    }
}

void rebindLive(const QString &oldChord,
                const QString &newChord,
                const QString &luaAction,
                bool enabled)
{
    QStringList live;
    if (!oldChord.isEmpty())
        live.append(luaUnbind(oldChord));
    if (enabled && !newChord.isEmpty() && !luaAction.isEmpty()) {
        live.append(luaUnbind(newChord));
        live.append(luaBind(newChord, luaAction));
    }
    hyprEval(live.join(QStringLiteral("; ")));
}

QJsonArray buildList(const ShortcutState &state, const QList<BuiltinShortcut> &builtins)
{
    QJsonArray arr;
    for (const BuiltinShortcut &b : builtins) {
        const auto it = state.overrides.constFind(b.id);
        const bool hasOv = (it != state.overrides.constEnd());
        const bool enabled = (hasOv && it->hasEnabled) ? it->enabled : b.defaultEnabled;
        const QString chord = ((hasOv && it->hasChord) ? it->chord : b.defaultChord).trimmed();

        arr.append(QJsonObject{
            {QStringLiteral("id"), b.id},
            {QStringLiteral("category"), b.category},
            {QStringLiteral("title"), b.title},
            {QStringLiteral("action"), b.title},
            {QStringLiteral("defaultChord"), b.defaultChord},
            {QStringLiteral("chord"), chord},
            {QStringLiteral("enabled"), enabled},
            {QStringLiteral("modified"), (chord != b.defaultChord) || (enabled != b.defaultEnabled)},
            {QStringLiteral("custom"), false},
            {QStringLiteral("command"), QString()},
        });
    }

    for (const CustomShortcut &c : state.custom) {
        const QString cid = c.id.trimmed();
        if (cid.isEmpty())
            continue;
        QString title = c.title.trimmed();
        if (title.isEmpty())
            title = QStringLiteral("Custom Shortcut");
        const QString chord = c.chord.trimmed();

        arr.append(QJsonObject{
            {QStringLiteral("id"), cid},
            {QStringLiteral("category"), QStringLiteral("App Shortcuts")},
            {QStringLiteral("title"), title},
            {QStringLiteral("action"), title},
            {QStringLiteral("defaultChord"), chord},
            {QStringLiteral("chord"), chord},
            {QStringLiteral("enabled"), c.enabled},
            {QStringLiteral("modified"), false},
            {QStringLiteral("custom"), true},
            {QStringLiteral("command"), c.command.trimmed()},
        });
    }
    return arr;
}

void printList(const ShortcutState &state, const QList<BuiltinShortcut> &builtins)
{
    out() << QString::fromUtf8(QJsonDocument(buildList(state, builtins)).toJson(QJsonDocument::Compact)) << '\n';
}

} // namespace

int shortcutsMain(const QStringList &args)
{
    const QList<BuiltinShortcut> builtins = buildBuiltins();
    QMap<QString, int> builtinIdx;
    for (int i = 0; i < builtins.size(); ++i)
        builtinIdx.insert(builtins.at(i).id, i);

    const QString cmd = args.isEmpty() ? QStringLiteral("list") : args.first();
    ShortcutState state = loadState();

    if (cmd == QLatin1String("list")) {
        printList(state, builtins);
        return 0;
    }

    if (cmd == QLatin1String("set")) {
        if (args.size() < 4) {
            err() << "usage: set <id> <chord> <enabled>\n";
            return 1;
        }
        const QString sid = args.at(1);
        const QString newChord = args.at(2).trimmed();
        const QString enLow = args.at(3).toLower();
        const bool newEnabled = (enLow == QLatin1String("1") || enLow == QLatin1String("true")
                                 || enLow == QLatin1String("yes") || enLow == QLatin1String("on"));

        const auto bit = builtinIdx.constFind(sid);
        if (bit != builtinIdx.constEnd()) {
            const BuiltinShortcut &b = builtins.at(bit.value());
            const auto prevIt = state.overrides.constFind(sid);
            const QString oldChord = (prevIt != state.overrides.constEnd() && prevIt->hasChord)
                ? prevIt->chord.trimmed()
                : b.defaultChord;
            if (newChord == b.defaultChord && newEnabled == b.defaultEnabled)
                state.overrides.remove(sid);
            else
                state.overrides.insert(sid, {true, newChord, true, newEnabled});
            if (!saveOrFail(state, builtins))
                return 1;
            rebindLive(oldChord, newChord, b.lua, newEnabled);
        } else {
            for (CustomShortcut &c : state.custom) {
                if (c.id == sid) {
                    const QString oldChord = c.chord.trimmed();
                    c.chord = newChord;
                    c.enabled = newEnabled;
                    if (!saveOrFail(state, builtins))
                        return 1;
                    const QString trimmedCmd = c.command.trimmed();
                    rebindLive(oldChord, newChord,
                               trimmedCmd.isEmpty() ? QString() : luaExecCmd(trimmedCmd),
                               newEnabled);
                    break;
                }
            }
        }
        printList(state, builtins);
        return 0;
    }

    if (cmd == QLatin1String("add")) {
        if (args.size() < 4) {
            err() << "usage: add <title> <chord> <command>\n";
            return 1;
        }
        const QString title = args.at(1).trimmed();
        const QString chord = args.at(2).trimmed();
        const QString execCmd = args.at(3).trimmed();
        if (title.isEmpty() || execCmd.isEmpty()) {
            err() << "title and command are required\n";
            return 1;
        }
        state.custom.append({
            QStringLiteral("custom.%1").arg(QDateTime::currentMSecsSinceEpoch()),
            title,
            chord,
            execCmd,
            true,
        });
        if (!saveOrFail(state, builtins))
            return 1;
        rebindLive(QString(), chord, luaExecCmd(execCmd), true);
        printList(state, builtins);
        return 0;
    }

    if (cmd == QLatin1String("remove")) {
        if (args.size() < 2) {
            err() << "usage: remove <id>\n";
            return 1;
        }
        const QString sid = args.at(1);
        QList<CustomShortcut> kept;
        QString removedChord;
        for (const CustomShortcut &c : std::as_const(state.custom)) {
            if (c.id == sid)
                removedChord = c.chord.trimmed();
            else
                kept.append(c);
        }
        state.custom = std::move(kept);
        if (!saveOrFail(state, builtins))
            return 1;
        if (!removedChord.isEmpty())
            hyprEval(luaUnbind(removedChord));
        printList(state, builtins);
        return 0;
    }

    if (cmd == QLatin1String("restore")) {
        QStringList live;
        for (auto it = state.overrides.constBegin(); it != state.overrides.constEnd(); ++it) {
            const auto bit = builtinIdx.constFind(it.key());
            if (bit == builtinIdx.constEnd())
                continue;
            const BuiltinShortcut &b = builtins.at(bit.value());
            const QString oldChord = (it->hasChord ? it->chord : b.defaultChord).trimmed();
            if (!oldChord.isEmpty() && oldChord != b.defaultChord)
                live.append(luaUnbind(oldChord));
            live.append(luaUnbind(b.defaultChord));
            if (b.defaultEnabled)
                live.append(luaBind(b.defaultChord, b.lua));
        }
        state.overrides.clear();
        if (!saveOrFail(state, builtins))
            return 1;
        hyprEval(live.join(QStringLiteral("; ")));
        printList(state, builtins);
        return 0;
    }

    err() << "unknown command: " << cmd << '\n';
    return 1;
}
