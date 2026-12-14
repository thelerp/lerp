#include "plugin_internal.h"

#include "io.h"
#include "jsonutil.h"
#include "manifest.h"
#include "util.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QUrl>

namespace plugin_detail {

namespace {

QString findQmlRuntime()
{
    for (const QString &name : {QStringLiteral("qml6"), QStringLiteral("/usr/lib/qt6/bin/qml6"),
                                QStringLiteral("/usr/lib/x86_64-linux-gnu/qt6/bin/qml6"),
                                QStringLiteral("qml"), QStringLiteral("/usr/lib/qt6/bin/qml"),
                                QStringLiteral("/usr/lib/x86_64-linux-gnu/qt6/bin/qml")}) {
        if (name.contains(QLatin1Char('/'))) {
            if (QFileInfo(name).isExecutable())
                return name;
            continue;
        }
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty())
            return found;
    }
    return {};
}

QString findUiDir()
{
    QStringList candidates = {
        shellDir() + QStringLiteral("/ui"),
    };
    const QString lookEnv = qEnvironmentVariable("LERP_LOOK_DIR");
    if (!lookEnv.isEmpty()) {
        candidates << lookEnv + QStringLiteral("/desktop/ui");
        candidates << lookEnv + QStringLiteral("/config/quickshell/Mac/ui");
    }
    candidates << configHome() + QStringLiteral("/quickshell/Lerp/ui")
               << dataHome() + QStringLiteral("/lerp/qml/UI");
    for (const QString &cand : candidates) {
        if (QFileInfo(cand + QStringLiteral("/qmldir")).isFile())
            return QFileInfo(cand).canonicalFilePath();
    }
    return {};
}

QJsonValue parseOverrideValue(const QString &raw)
{
    const QByteArray bytes = raw.toUtf8();
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &pe);
    if (pe.error == QJsonParseError::NoError) {
        if (doc.isObject()) return doc.object();
        if (doc.isArray()) return doc.array();
    }
    if (raw == QLatin1String("true")) return true;
    if (raw == QLatin1String("false")) return false;
    if (raw == QLatin1String("null")) return QJsonValue::Null;
    bool ok = false;
    const double num = raw.toDouble(&ok);
    if (ok && !raw.trimmed().isEmpty())
        return num;
    return raw;
}

QString pickVisualKind(const QJsonObject &manifest, const QString &requested)
{
    static const QStringList visualOrder = {
        QStringLiteral("bar-widget"), QStringLiteral("panel"),
        QStringLiteral("desktop-widget"), QStringLiteral("control-tile"),
        QStringLiteral("dock-item"), QStringLiteral("overlay"), QStringLiteral("menu"),
    };
    const QStringList declared = stringArray(manifest.value(QStringLiteral("kinds")));
    if (!requested.isEmpty())
        return declared.contains(requested) ? requested : QString();
    for (const QString &cand : visualOrder)
        if (declared.contains(cand))
            return cand;
    return {};
}

QString harnessQmlSource()
{
    return QStringLiteral(R"QML(
import QtQuick
import QtQuick.Window

Window {
    id: win
    visible: true
    width: __LERP_LOOK_WIDTH__
    height: __LERP_LOOK_HEIGHT__
    color: __LERP_LOOK_BG__

    property string outPath: __LERP_LOOK_OUT__
    property string pluginDir: __LERP_LOOK_DIR__
    property string pluginId: __LERP_LOOK_ID__
    property string lookKind: __LERP_LOOK_KIND__
    property var manifestObj: JSON.parse(__LERP_LOOK_MANIFEST__)
    property var settingsData: JSON.parse(__LERP_LOOK_SETTINGS__)
    property var trData: JSON.parse(__LERP_LOOK_TR__)
    property bool darkMode: __LERP_LOOK_DARK__

    QtObject {
        id: mockSettings
        property var data: win.settingsData
        property int generation: 0
        function get(k) { return Object.prototype.hasOwnProperty.call(data, k) ? data[k] : undefined; }
        function set(k, v) { var n = Object.assign({}, data); n[k] = v; data = n; generation++; return true; }
        function reset() { data = ({}); generation++; }
    }

    QtObject {
        id: mockState
        property var data: ({})
        property int generation: 0
        function get(k, fb) { return Object.prototype.hasOwnProperty.call(data, k) ? data[k] : fb; }
        function set(k, v) { var n = Object.assign({}, data); n[k] = v; data = n; generation++; return true; }
        function clear() { data = ({}); generation++; }
    }

    QtObject {
        id: mockCtx
        property string pluginId: win.pluginId
        property string pluginDir: win.pluginDir
        property var manifest: win.manifestObj
        property bool firstParty: false
        property bool live: true
        property int sharedGeneration: 0
        property int trGeneration: 0
        property var _shared: ({})
        property var capabilities: (manifest && Array.isArray(manifest.capabilities)) ? manifest.capabilities : []
        property var settings: mockSettings
        property var state: mockState
        property var surface: ({
            kind: win.lookKind,
            location: win.lookKind === "bar-widget" ? "top" : "floating",
            orientation: "horizontal",
            thickness: win.height,
            screen: "look-0",
            instanceId: "preview"
        })
        property var theme: ({
            dark: win.darkMode,
            accent: "#0A84FF",
            fontFamily: "Inter",
            reduceMotion: false,
            highContrast: false,
            reduceTransparency: false
        })
        property var system: ({
            audio: can("audio") ? { volume: 0.65, muted: false } : null,
            network: can("network") ? { wifiOn: true, connected: true, ssid: "LerpNet" } : null,
            bluetooth: can("bluetooth") ? { powered: true } : null,
            capture: can("capture") ? { recording: false, recSecs: 0 } : null
        })
        function can(name) { return capabilities.indexOf(name) >= 0; }
        function log(msg) { console.log("[plugin " + pluginId + "]", msg); }
        function notify(t, b) { console.log("[notify]", t, b); }
        function osd(i, l, v) { console.log("[osd]", i, l, v); }
        function getSetting(k) { return mockSettings.get(k); }
        function setSetting(k, v) { return mockSettings.set(k, v); }
        function resetSettings() { mockSettings.reset(); }
        function getState(k, fb) { return mockState.get(k, fb); }
        function setState(k, v) { return mockState.set(k, v); }
        function clearState() { mockState.clear(); }
        function getShared(k, fb) { return Object.prototype.hasOwnProperty.call(_shared, k) ? _shared[k] : fb; }
        function setShared(k, v) { var n = Object.assign({}, _shared); n[k] = v; _shared = n; sharedGeneration++; return true; }
        function clearShared() { _shared = ({}); sharedGeneration++; }
        function tr(k, vars) {
            var s = (win.trData && typeof win.trData[k] === "string") ? win.trData[k] : String(k || "");
            if (vars && typeof vars === "object") {
                for (var n in vars)
                    if (Object.prototype.hasOwnProperty.call(vars, n))
                        s = s.split("{" + n + "}").join(String(vars[n]));
            }
            return s;
        }
        function reportError(d) { console.warn("[plugin-error]", d); }
        function openPanel() {}
        function closePanel() {}
        function openOverlay() {}
        function closeOverlay() {}
        function openMenu() {}
        function closeMenu() {}
    }

    Rectangle {
        id: frame
        anchors.fill: parent
        color: win.color

        Loader {
            id: entryLoader
            anchors.centerIn: win.lookKind === "bar-widget" || win.lookKind === "dock-item" ? parent : undefined
            anchors.fill: win.lookKind === "panel" || win.lookKind === "desktop-widget" || win.lookKind === "overlay" ? parent : undefined
            source: __LERP_LOOK_ENTRY__
            onLoaded: {
                if (!item) return;
                try { item.ctx = mockCtx; } catch (e) { console.warn("ctx-inject:", e); }
                if (win.lookKind === "panel" || win.lookKind === "desktop-widget" || win.lookKind === "overlay") {
                    if (item.width !== undefined) item.width = Qt.binding(function() { return frame.width; });
                    if (item.height !== undefined) item.height = Qt.binding(function() { return frame.height; });
                }
            }
        }
    }

    Timer {
        id: captureTimer
        interval: 180
        running: true
        repeat: false
        onTriggered: {
            var it = entryLoader.item;
            var statusStr = entryLoader.status === Loader.Ready ? "ready"
                : (entryLoader.status === Loader.Error ? "error" : "loading");
            var iw = (it && it.implicitWidth !== undefined) ? Number(it.implicitWidth) : 0;
            var ih = (it && it.implicitHeight !== undefined) ? Number(it.implicitHeight) : 0;
            var rw = (it && it.width !== undefined) ? Number(it.width) : 0;
            var rh = (it && it.height !== undefined) ? Number(it.height) : 0;
            var tileInfo = null;
            if (win.lookKind === "control-tile" && it && typeof it.tile === "function") {
                try { tileInfo = it.tile(); } catch (e) { console.warn("tile():", e); }
            }
            console.log("LOOK_METRICS:" + JSON.stringify({
                status: statusStr,
                implicitWidth: iw,
                implicitHeight: ih,
                width: rw,
                height: rh,
                tile: tileInfo
            }));
            frame.grabToImage(function(result) {
                var saved = result.saveToFile(win.outPath);
                console.log("LOOK_SAVED:" + (saved ? "true" : "false"));
                Qt.quit();
            });
        }
    }
}
)QML");
}

} // namespace

int pluginLook(const QStringList &arguments)
{
    QString dirArg;
    QString kindArg;
    QString outPath;
    bool json = false;
    bool dark = true;
    bool unsafe = false;
    int width = 0;
    int height = 0;
    QJsonObject overrides;

    for (int i = 0; i < arguments.size(); ++i) {
        const QString &arg = arguments.at(i);
        if (arg == QLatin1String("--json")) {
            json = true;
        } else if (arg == QLatin1String("--light")) {
            dark = false;
        } else if (arg == QLatin1String("--dark")) {
            dark = true;
        } else if (arg == QLatin1String("--unsafe")) {
            unsafe = true;
        } else if (i + 1 < arguments.size() && arg == QLatin1String("--kind")) {
            kindArg = arguments.at(++i);
        } else if (i + 1 < arguments.size() && arg == QLatin1String("--out")) {
            outPath = arguments.at(++i);
        } else if (i + 1 < arguments.size() && arg == QLatin1String("--width")) {
            width = arguments.at(++i).toInt();
        } else if (i + 1 < arguments.size() && arg == QLatin1String("--height")) {
            height = arguments.at(++i).toInt();
        } else if (i + 1 < arguments.size() && arg == QLatin1String("--set")) {
            const QString kv = arguments.at(++i);
            const int eq = kv.indexOf(QLatin1Char('='));
            if (eq <= 0) {
                err() << "lerp-plugin look: --set expects key=value\n";
                return 2;
            }
            overrides.insert(kv.left(eq), parseOverrideValue(kv.mid(eq + 1)));
        } else if (!arg.startsWith(QLatin1Char('-')) && dirArg.isEmpty()) {
            dirArg = arg;
        } else {
            err() << "lerp-plugin look: unknown argument: " << arg << '\n';
            return 2;
        }
    }

    if (dirArg.isEmpty()) {
        err() << "usage: lerp-plugin look <plugin-dir> [--kind KIND] [--set key=val]... [--out PNG] [--dark|--light] [--json]\n";
        return 2;
    }

    const QString pluginDir = QFileInfo(dirArg).absoluteFilePath();
    QJsonValue raw;
    QString manifestError;
    const QJsonObject manifest = readManifest(pluginDir, &raw, &manifestError);
    if (!manifestError.isEmpty()) {
        err() << "lerp-plugin look: cannot read manifest.json: " << manifestError << '\n';
        return 1;
    }

    if (!unsafe) {
        const QString builtinRoot = QFileInfo(builtinDir()).canonicalFilePath();
        const QString canonPlugin = QFileInfo(pluginDir).canonicalFilePath();
        const bool isBuiltin = !builtinRoot.isEmpty()
            && (canonPlugin == builtinRoot || canonPlugin.startsWith(builtinRoot + QLatin1Char('/')));
        QStringList lintErrors;
        for (const QJsonObject &diag : lintPluginDir(pluginDir, isBuiltin)) {
            if (diag.value(QStringLiteral("severity")).toString() == QLatin1String("error"))
                lintErrors << QStringLiteral("[%1] %2:%3: %4")
                                  .arg(diag.value(QStringLiteral("code")).toString(),
                                       QDir(pluginDir).relativeFilePath(diag.value(QStringLiteral("file")).toString()))
                                  .arg(diag.value(QStringLiteral("line")).toInt())
                                  .arg(diag.value(QStringLiteral("message")).toString());
        }
        if (!lintErrors.isEmpty()) {
            err() << "lerp-plugin look: refusing to execute plugin with lint errors (pass --unsafe to override):\n  "
                  << lintErrors.join(QStringLiteral("\n  ")) << '\n';
            return 1;
        }
    }

    const QString id = manifest.value(QStringLiteral("id")).toString(QFileInfo(pluginDir).fileName());
    const QString kind = pickVisualKind(manifest, kindArg);
    if (kind.isEmpty()) {
        err() << "lerp-plugin look: plugin has no renderable visual kind"
              << (kindArg.isEmpty() ? QString() : (QStringLiteral(" matching ") + kindArg)) << '\n';
        return 1;
    }

    const QString entryKey = entryKeys().value(kind);
    const QString entryRel = manifest.value(QStringLiteral("entryPoints")).toObject().value(entryKey).toString();
    const QString entryAbs = pluginDir + QLatin1Char('/') + entryRel;
    if (entryRel.isEmpty() || !safeRelative(entryRel) || !QFileInfo(entryAbs).isFile()) {
        err() << "lerp-plugin look: entry point missing: " << entryRel << '\n';
        return 1;
    }

    const QString qmlBin = findQmlRuntime();
    if (qmlBin.isEmpty()) {
        err() << "lerp-plugin look: qml6/qml runtime not found in PATH\n";
        return 1;
    }

    if (width <= 0 || height <= 0) {
        if (kind == QLatin1String("bar-widget")) {
            if (width <= 0) width = 360;
            if (height <= 0) height = 34;
        } else if (kind == QLatin1String("panel")) {
            const QJsonObject p = manifest.value(QStringLiteral("panel")).toObject();
            if (width <= 0) width = p.value(QStringLiteral("width")).toInt(420);
            if (height <= 0) height = p.value(QStringLiteral("height")).toInt(320);
        } else if (kind == QLatin1String("desktop-widget")) {
            const QJsonObject dw = manifest.value(QStringLiteral("desktopWidget")).toObject();
            if (width <= 0) width = dw.value(QStringLiteral("width")).toInt(280);
            if (height <= 0) height = dw.value(QStringLiteral("height")).toInt(180);
        } else {
            if (width <= 0) width = 240;
            if (height <= 0) height = 120;
        }
    }

    struct TempFileGuard {
        QString path;
        bool active = false;
        ~TempFileGuard() { if (active) QFile::remove(path); }
    } tempOutGuard;
    if (outPath.isEmpty()) {
        QString safeId = id;
        safeId.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9._-]")), QStringLiteral("_"));
        QTemporaryFile tmpOut(QDir::temp().filePath(
            QStringLiteral("lerp-plugin-look-") + safeId + QStringLiteral("-XXXXXX.png")));
        tmpOut.setAutoRemove(false);
        if (!tmpOut.open()) {
            err() << "lerp-plugin look: cannot create temporary output file\n";
            return 1;
        }
        outPath = tmpOut.fileName();
        tmpOut.close();
        tempOutGuard = {outPath, true};
    } else {
        outPath = QFileInfo(outPath).absoluteFilePath();
    }

    // Merge manifest settings defaults with --set overrides.
    QJsonObject settingsObj = manifest.value(QStringLiteral("settings")).toObject()
                                  .value(QStringLiteral("defaults")).toObject();
    for (auto it = overrides.begin(); it != overrides.end(); ++it)
        settingsObj.insert(it.key(), it.value());

    // Load translations/en.json if present.
    QJsonObject trObj;
    QFile trFile(pluginDir + QStringLiteral("/translations/en.json"));
    if (trFile.open(QIODevice::ReadOnly))
        trObj = QJsonDocument::fromJson(trFile.readAll()).object();

    QTemporaryDir workDir;
    if (!workDir.isValid()) {
        err() << "lerp-plugin look: cannot create temporary directory\n";
        return 1;
    }

    const QString importDir = workDir.filePath(QStringLiteral("imports"));
    const QString sandboxOutDir = workDir.filePath(QStringLiteral("out"));
    const QString sandboxOutPath = sandboxOutDir + QStringLiteral("/preview.png");
    QDir().mkpath(importDir);
    QDir().mkpath(sandboxOutDir);
    const QString uiDir = findUiDir();
    if (!uiDir.isEmpty())
        QFile::link(uiDir, importDir + QStringLiteral("/UI"));

    auto strLit = [](const QString &s) {
        const QByteArray arr = QJsonDocument(QJsonArray{s}).toJson(QJsonDocument::Compact);
        QString lit = QString::fromUtf8(arr.mid(1, arr.size() - 2));
        lit.replace(QChar(0x2028), QStringLiteral("\\u2028"));
        lit.replace(QChar(0x2029), QStringLiteral("\\u2029"));
        return lit;
    };
    auto jsonStrLit = [&strLit](const QJsonObject &obj) {
        return strLit(QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact)));
    };

    const QHash<QString, QString> subs = {
        {QStringLiteral("__LERP_LOOK_WIDTH__"), QString::number(width)},
        {QStringLiteral("__LERP_LOOK_HEIGHT__"), QString::number(height)},
        {QStringLiteral("__LERP_LOOK_BG__"), strLit(dark ? QStringLiteral("#1c1c1e") : QStringLiteral("#f2f2f7"))},
        {QStringLiteral("__LERP_LOOK_OUT__"), strLit(sandboxOutPath)},
        {QStringLiteral("__LERP_LOOK_DIR__"), strLit(pluginDir)},
        {QStringLiteral("__LERP_LOOK_ID__"), strLit(id)},
        {QStringLiteral("__LERP_LOOK_KIND__"), strLit(kind)},
        {QStringLiteral("__LERP_LOOK_MANIFEST__"), jsonStrLit(manifest)},
        {QStringLiteral("__LERP_LOOK_SETTINGS__"), jsonStrLit(settingsObj)},
        {QStringLiteral("__LERP_LOOK_TR__"), jsonStrLit(trObj)},
        {QStringLiteral("__LERP_LOOK_DARK__"), dark ? QStringLiteral("true") : QStringLiteral("false")},
        {QStringLiteral("__LERP_LOOK_ENTRY__"), strLit(QUrl::fromLocalFile(entryAbs).toString())},
    };
    // Single-pass substitution prevents manifest/settings values from matching later placeholders.
    const QString tmpl = harnessQmlSource();
    static const QRegularExpression tokenRe(QStringLiteral("__LERP_LOOK_[A-Z_]+__"));
    QString qml;
    qml.reserve(tmpl.size() + 2048);
    int lastPos = 0;
    auto it = tokenRe.globalMatch(tmpl);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        qml.append(tmpl.mid(lastPos, m.capturedStart() - lastPos));
        const QString key = m.captured(0);
        qml.append(subs.contains(key) ? subs.value(key) : key);
        lastPos = m.capturedEnd();
    }
    qml.append(tmpl.mid(lastPos));

    const QString harnessPath = workDir.filePath(QStringLiteral("LookHarness.qml"));
    QFile hf(harnessPath);
    if (!hf.open(QIODevice::WriteOnly)) {
        err() << "lerp-plugin look: cannot write harness QML\n";
        return 1;
    }
    hf.write(qml.toUtf8());
    hf.close();

    QStringList importPaths = {importDir};
    const QString runtimePrefix = qEnvironmentVariable("LERP_RUNTIME_PREFIX");
    if (!runtimePrefix.isEmpty()) {
        const QString rtQml = runtimePrefix + QStringLiteral("/qml");
        if (QFileInfo(rtQml).isDir())
            importPaths << rtQml;
    }
    const QString userQml = dataHome() + QStringLiteral("/lerp/qml");
    if (QFileInfo(userQml).isDir())
        importPaths << userQml;
    for (const QString &sysQml : {QStringLiteral("/usr/lib/lerp/qml"),
                                   QStringLiteral("/usr/share/lerp/qml"),
                                   QStringLiteral("/opt/lerp/current/qml")}) {
        if (QFileInfo(sysQml).isDir())
            importPaths << sysQml;
    }

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    for (const QString &secretKey : {QStringLiteral("SSH_AUTH_SOCK"),
                                     QStringLiteral("SSH_AGENT_PID"),
                                     QStringLiteral("DBUS_SESSION_BUS_ADDRESS"),
                                     QStringLiteral("HYPRLAND_INSTANCE_SIGNATURE"),
                                     QStringLiteral("GPG_AGENT_INFO"),
                                     QStringLiteral("GITHUB_TOKEN"),
                                     QStringLiteral("GH_TOKEN"),
                                     QStringLiteral("OPENAI_API_KEY"),
                                     QStringLiteral("ANTHROPIC_API_KEY"),
                                     QStringLiteral("AWS_ACCESS_KEY_ID"),
                                     QStringLiteral("AWS_SECRET_ACCESS_KEY"),
                                     QStringLiteral("AWS_SESSION_TOKEN")}) {
        env.remove(secretKey);
    }
    env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("offscreen"));
    env.insert(QStringLiteral("QT_QUICK_BACKEND"), QStringLiteral("software"));
    env.insert(QStringLiteral("QSG_RHI_BACKEND"), QStringLiteral("software"));
    env.insert(QStringLiteral("QT_ASSUME_STDERR_HAS_CONSOLE"), QStringLiteral("1"));
    env.insert(QStringLiteral("QML_IMPORT_PATH"), importPaths.join(QLatin1Char(':')));

    QStringList procArgs;
    for (const QString &imp : importPaths)
        procArgs << QStringLiteral("-I") << imp;
    procArgs << harnessPath;

    // Require bubblewrap sandbox (isolated net, /tmp, $HOME, writable sandboxOutDir) unless --unsafe.
    QString execBin = qmlBin;
    QStringList execArgs = procArgs;
    bool sandboxed = false;
    const QString bwrapBin = QStandardPaths::findExecutable(QStringLiteral("bwrap"));
    if (!bwrapBin.isEmpty()) {
        QProcess probe;
        probe.start(bwrapBin, {QStringLiteral("--unshare-net"), QStringLiteral("--ro-bind"),
                               QStringLiteral("/"), QStringLiteral("/"), QStringLiteral("true")});
        if (probe.waitForFinished(3000) && probe.exitCode() == 0) {
            sandboxed = true;
            QStringList bwArgs = {
                QStringLiteral("--unshare-net"),
                QStringLiteral("--die-with-parent"),
                QStringLiteral("--ro-bind"), QStringLiteral("/usr"), QStringLiteral("/usr"),
                QStringLiteral("--ro-bind-try"), QStringLiteral("/lib"), QStringLiteral("/lib"),
                QStringLiteral("--ro-bind-try"), QStringLiteral("/lib64"), QStringLiteral("/lib64"),
                QStringLiteral("--ro-bind-try"), QStringLiteral("/bin"), QStringLiteral("/bin"),
                QStringLiteral("--ro-bind-try"), QStringLiteral("/etc"), QStringLiteral("/etc"),
                QStringLiteral("--ro-bind-try"), QStringLiteral("/opt"), QStringLiteral("/opt"),
                QStringLiteral("--proc"), QStringLiteral("/proc"),
                QStringLiteral("--dev"), QStringLiteral("/dev"),
                QStringLiteral("--tmpfs"), QStringLiteral("/tmp"),
                QStringLiteral("--tmpfs"), homeDir(),
                QStringLiteral("--ro-bind"), pluginDir, pluginDir,
                QStringLiteral("--ro-bind"), workDir.path(), workDir.path(),
                QStringLiteral("--bind"), sandboxOutDir, sandboxOutDir,
            };
            if (!uiDir.isEmpty())
                bwArgs << QStringLiteral("--ro-bind") << uiDir << uiDir;
            for (const QString &imp : importPaths) {
                if (imp != importDir && QFileInfo(imp).isDir())
                    bwArgs << QStringLiteral("--ro-bind") << imp << imp;
            }
            bwArgs << QStringLiteral("--") << qmlBin;
            bwArgs += procArgs;
            execBin = bwrapBin;
            execArgs = bwArgs;
        }
    }
    if (!sandboxed && !unsafe) {
        err() << "lerp-plugin look: bubblewrap (bwrap) sandbox is unavailable or blocked; "
                 "install bubblewrap or pass --unsafe to run unsandboxed\n";
        return 1;
    }

    QProcess proc;
    proc.setProcessEnvironment(env);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(execBin, execArgs);
    if (!proc.waitForFinished(12000)) {
        proc.kill();
        err() << "lerp-plugin look: qml preview timed out\n";
        return 1;
    }

    const QString output = QString::fromUtf8(proc.readAllStandardOutput());
    QJsonObject metrics;
    bool saved = false;
    QStringList qmlErrors;
    QStringList qmlWarnings;

    for (const QString &rawLine : output.split(QLatin1Char('\n'))) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty())
            continue;
        if (const int idx = line.indexOf(QLatin1String("LOOK_METRICS:")); idx >= 0) {
            metrics = QJsonDocument::fromJson(line.mid(idx + 13).toUtf8()).object();
            continue;
        }
        if (line.contains(QLatin1String("LOOK_SAVED:true"))) {
            saved = true;
            continue;
        }
        if (line.contains(QLatin1String("TypeError"))
            || line.contains(QLatin1String("ReferenceError"))
            || line.contains(QLatin1String("SyntaxError"))
            || line.contains(QLatin1String("is not a type"))
            || line.contains(QLatin1String("is not installed"))
            || line.contains(QLatin1String("Unable to assign"))
            || line.contains(QLatin1String("Error:"))
            || line.contains(QLatin1String("Cannot assign"))) {
            qmlErrors << line;
        } else if (line.contains(entryRel) || line.contains(QLatin1String("QML "))) {
            qmlWarnings << line;
        }
    }

    bool copiedOut = false;
    const QFileInfo sandboxOutInfo(sandboxOutPath);
    if (saved && sandboxOutInfo.isFile() && !sandboxOutInfo.isSymLink()) {
        QFile inFile(sandboxOutPath);
        if (inFile.open(QIODevice::ReadOnly)) {
            const QByteArray pngBytes = inFile.readAll();
            inFile.close();
            QDir().mkpath(QFileInfo(outPath).absolutePath());
            QSaveFile outFile(outPath);
            if (outFile.open(QIODevice::WriteOnly)
                && outFile.write(pngBytes) == pngBytes.size()
                && outFile.commit()) {
                copiedOut = true;
            }
        }
    }
    if (copiedOut)
        tempOutGuard.active = false;

    const QString status = metrics.value(QStringLiteral("status")).toString(QStringLiteral("unknown"));
    const double iw = metrics.value(QStringLiteral("implicitWidth")).toDouble(0);
    const double ih = metrics.value(QStringLiteral("implicitHeight")).toDouble(0);
    const double rw = metrics.value(QStringLiteral("width")).toDouble(0);
    const double rh = metrics.value(QStringLiteral("height")).toDouble(0);

    if (status != QLatin1String("ready"))
        qmlErrors << QStringLiteral("plugin entry did not reach Loader.Ready (status=%1)").arg(status);
    if (!saved || !copiedOut || !QFileInfo(outPath).isFile())
        qmlErrors << QStringLiteral("screenshot was not saved to ") + outPath;
    if (kind == QLatin1String("bar-widget") && (iw <= 0 || ih <= 0))
        qmlErrors << QStringLiteral("bar-widget has non-positive implicit size (%1x%2); set implicitWidth and implicitHeight")
                         .arg(iw)
                         .arg(ih);

    const bool ok = qmlErrors.isEmpty();
    if (json) {
        QJsonObject report{
            {QStringLiteral("ok"), ok},
            {QStringLiteral("id"), id},
            {QStringLiteral("kind"), kind},
            {QStringLiteral("entry"), entryRel},
            {QStringLiteral("status"), status},
            {QStringLiteral("sandboxed"), sandboxed},
            {QStringLiteral("screenshot"), outPath},
            {QStringLiteral("implicitWidth"), iw},
            {QStringLiteral("implicitHeight"), ih},
            {QStringLiteral("width"), rw},
            {QStringLiteral("height"), rh},
            {QStringLiteral("errors"), QJsonArray::fromStringList(qmlErrors)},
            {QStringLiteral("warnings"), QJsonArray::fromStringList(qmlWarnings)},
        };
        if (!metrics.value(QStringLiteral("tile")).isNull())
            report.insert(QStringLiteral("tile"), metrics.value(QStringLiteral("tile")));
        out() << jsonPretty(report) << '\n';
    } else {
        out() << "plugin:     " << id << " (" << kind << ")\n";
        out() << "status:     " << status << '\n';
        out() << "implicit:   " << iw << "x" << ih << "  rendered: " << rw << "x" << rh << '\n';
        out() << "screenshot: " << outPath << '\n';
        for (const QString &w : qmlWarnings)
            out() << "warn: " << w << '\n';
        for (const QString &e : qmlErrors)
            out() << "error: " << e << '\n';
    }
    return ok ? 0 : 1;
}

} // namespace plugin_detail
