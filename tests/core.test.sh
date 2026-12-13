#!/bin/sh
# Unit tests for LerpGreeter pure-JS logic modules (state machine, session/user
# discovery, settings, and debug flag gating).
set -eu

ROOT=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
GREETER_DIR="$ROOT/qml/LerpGreeterBackend"

command -v node >/dev/null 2>&1 || { echo "greeter-core: node not found (skipped)"; exit 0; }

node - "$GREETER_DIR" <<'NODE'
const fs = require("fs");
const path = require("path");
const vm = require("vm");
const assert = require("assert");

const dir = process.argv[2];
const plain = v => JSON.parse(JSON.stringify(v));
const eq = (a, b) => assert.deepStrictEqual(plain(a), b);

function loadQmlLib(file) {
    const src = fs.readFileSync(path.join(dir, file), "utf8")
        .replace(/^\s*\.pragma\s+library\s*/m, "");
    const sandbox = {};
    vm.createContext(sandbox);
    vm.runInContext(src, sandbox, { filename: file });
    return sandbox;
}

const GreeterState = loadQmlLib("GreeterState.js");
const SessionDiscovery = loadQmlLib("SessionDiscovery.js");
const UserDiscovery = loadQmlLib("UserDiscovery.js");
const GreeterSettings = loadQmlLib("GreeterSettings.js");
const KeyboardLayouts = loadQmlLib("KeyboardLayouts.js");

// Direct password submit from idle queues the secret and auto-responds.
{
    let st = GreeterState.createState("alice");
    assert.strictEqual(st.phase, "idle");
    assert.strictEqual(GreeterState.isBusy(st), false);

    let r = GreeterState.submitInput(st, "s3cr3t");
    st = r.state;
    eq(r.action, { type: "createSession", user: "alice" });
    assert.strictEqual(st.phase, "authenticating");
    assert.strictEqual(GreeterState.isBusy(st), true);

    r = GreeterState.onAuthMessage(st, "Password:", false, true, false);
    st = r.state;
    eq(r.action, { type: "respond", response: "s3cr3t" });
    assert.strictEqual(st.phase, "submitting");
    assert.strictEqual(st.queuedResponse, null);

    r = GreeterState.onReadyToLaunch(st);
    st = r.state;
    eq(r.action, { type: "launch" });
    assert.strictEqual(st.phase, "launching");

    r = GreeterState.onLaunched(st);
    st = r.state;
    assert.strictEqual(st.phase, "launched");
    assert.strictEqual(st.sessionActive, false);
}

// Visible 2FA prompt must not consume a queued secret password.
{
    let st = GreeterState.createState("alice");
    let r = GreeterState.submitInput(st, "pw1");
    st = r.state;
    r = GreeterState.onAuthMessage(st, "Password:", false, true, false);
    st = r.state;
    eq(r.action, { type: "respond", response: "pw1" });

    r = GreeterState.onAuthMessage(st, "Verification code:", false, true, true);
    st = r.state;
    assert.strictEqual(r.action, null);
    assert.strictEqual(st.phase, "prompting");
    assert.strictEqual(st.echoResponse, true);
    assert.strictEqual(st.promptMessage, "Verification code:");

    r = GreeterState.onAuthMessage(st, "Touch key", false, false, false);
    st = r.state;
    assert.strictEqual(r.action, null);
    assert.strictEqual(st.infoMessage, "Touch key");

    r = GreeterState.submitInput(st, "123456");
    st = r.state;
    eq(r.action, { type: "respond", response: "123456" });
    assert.strictEqual(st.phase, "submitting");
}

// Auth failure resets to idle and bumps failureCount.
{
    let st = GreeterState.createState("alice");
    st = GreeterState.submitInput(st, "bad").state;
    const r = GreeterState.onAuthFailure(st, "Incorrect password");
    st = r.state;
    assert.strictEqual(st.phase, "idle");
    assert.strictEqual(st.sessionActive, false);
    assert.strictEqual(st.queuedResponse, null);
    assert.strictEqual(st.failureCount, 1);
    assert.strictEqual(st.errorMessage, "Incorrect password");
}

// Switching user cancels an active greetd session (including while prompting); empty usernames are rejected.
{
    let st = GreeterState.createState("alice");
    st = GreeterState.beginAuth(st, "alice", null).state;
    const r = GreeterState.selectUser(st, "bob");
    eq(r.action, { type: "cancelSession" });
    assert.strictEqual(r.state.username, "bob");
    assert.strictEqual(r.state.phase, "idle");
    assert.strictEqual(r.state.sessionActive, false);

    let prompting = GreeterState.beginAuth(GreeterState.createState("alice"), "alice", null).state;
    prompting = GreeterState.onAuthMessage(prompting, "Verification code:", false, true, true).state;
    assert.strictEqual(prompting.phase, "prompting");
    assert.strictEqual(GreeterState.isBusy(prompting), false);
    const edited = GreeterState.selectUser(prompting, "charlie");
    eq(edited.action, { type: "cancelSession" });
    assert.strictEqual(edited.state.username, "charlie");
    assert.strictEqual(edited.state.phase, "idle");
    assert.strictEqual(edited.state.sessionActive, false);

    // Ensure GreeterBackend.setCustomUsername guards busy and dispatches applyResult().
    const backendSrc = fs.readFileSync(path.join(dir, "GreeterBackend.qml"), "utf8");
    const m = backendSrc.match(/function\s+setCustomUsername\s*\([^)]*\)\s*\{([\s\S]*?)\}/);
    assert.ok(m, "setCustomUsername function not found in GreeterBackend.qml");
    assert.ok(/if\s*\(\s*busy\s*\)\s*return\s*;/.test(m[1]), "setCustomUsername must guard if (busy) return");
    assert.ok(/applyResult\s*\(\s*GreeterState\.selectUser\s*\(/.test(m[1]), "setCustomUsername must dispatch applyResult(GreeterState.selectUser(...))");

    const empty = GreeterState.beginAuth(GreeterState.createState(""), "", "pw");
    assert.strictEqual(empty.action, null);
    assert.ok(empty.state.errorMessage.length > 0);
}

// SessionDiscovery: Exec tokenization, quoting, field codes, sorting.
{
    eq(
        SessionDiscovery.parseExec('sh -c "if command -v uwsm >/dev/null 2>&1; then exec Hyprland; fi" %U'),
        ["sh", "-c", "if command -v uwsm >/dev/null 2>&1; then exec Hyprland; fi"]
    );
    eq(
        SessionDiscovery.parseExec('/usr/bin/start-hyprland --flag "a\\"b" 100%% %f'),
        ["/usr/bin/start-hyprland", "--flag", 'a"b', "100%"]
    );

    const lerpEntry = SessionDiscovery.parseDesktopEntry([
        "[Desktop Entry]",
        "Name=Lerp",
        "Comment=Lerp desktop session (hyprlerp)",
        "Exec=/usr/local/bin/hyprlerp-session",
        "Type=Application",
        "DesktopNames=Hyprland"
    ].join("\n"), "/usr/share/wayland-sessions/hyprlerp.desktop", "wayland");
    assert.strictEqual(lerpEntry.id, "hyprlerp");
    eq(lerpEntry.command, ["/usr/local/bin/hyprlerp-session"]);
    eq(lerpEntry.environment, [
        "XDG_SESSION_TYPE=wayland",
        "XDG_SESSION_CLASS=user",
        "XDG_CURRENT_DESKTOP=Hyprland",
        "XDG_SESSION_DESKTOP=Hyprland",
        "DESKTOP_SESSION=hyprlerp"
    ]);
    eq(SessionDiscovery.resolveLaunchCommand(lerpEntry, "startx"), ["/usr/local/bin/hyprlerp-session"]);

    const hidden = SessionDiscovery.parseDesktopEntry(
        "[Desktop Entry]\nName=Hidden\nExec=foo\nHidden=true\n",
        "/usr/share/wayland-sessions/hidden.desktop",
        "wayland"
    );
    assert.strictEqual(hidden, null);

    const hypr = SessionDiscovery.parseDesktopEntry(
        "[Desktop Entry]\nName=Hyprland\nExec=Hyprland\nDesktopNames=Hyprland\n",
        "/usr/share/wayland-sessions/hyprland.desktop",
        "wayland"
    );
    const x11 = SessionDiscovery.parseDesktopEntry(
        "[Desktop Entry]\nName=Awesome\nExec=awesome\n",
        "/usr/share/xsessions/awesome.desktop",
        "x11"
    );
    eq(SessionDiscovery.resolveLaunchCommand(x11, "startx"), [
        "/bin/sh",
        "-c",
        "w=\"$1\"; shift; if [ -n \"${XDG_VTNR:-}\" ]; then exec \"$w\" \"$@\" -- \"vt${XDG_VTNR}\" -keeptty; else exec \"$w\" \"$@\"; fi",
        "--",
        "startx",
        "awesome"
    ]);
    eq(SessionDiscovery.resolveLaunchCommand(x11, "xinit"), ["xinit", "awesome"]);
    assert.strictEqual(SessionDiscovery.supportsSeamlessHandover(lerpEntry, lerpEntry.environment), true);
    assert.strictEqual(SessionDiscovery.supportsSeamlessHandover(hypr, hypr.environment), true);
    assert.strictEqual(SessionDiscovery.supportsSeamlessHandover(x11, x11.environment), false);
    const plasmaWl = SessionDiscovery.parseDesktopEntry(
        "[Desktop Entry]\nName=Plasma (Wayland)\nExec=/usr/bin/startplasma-wayland\nDesktopNames=KDE\n",
        "/usr/share/wayland-sessions/plasma.desktop",
        "wayland"
    );
    assert.strictEqual(SessionDiscovery.supportsSeamlessHandover(plasmaWl, plasmaWl.environment), false);
    const sorted = SessionDiscovery.sortSessions([x11, hypr, lerpEntry, lerpEntry]);
    eq(sorted.map(s => s.id), ["hyprlerp", "hyprland", "awesome"]);
    assert.strictEqual(SessionDiscovery.resolveDefaultIndex(sorted, "hyprland"), 1);
    assert.strictEqual(SessionDiscovery.resolveDefaultIndex(sorted, "missing"), 0);
}

// UserDiscovery: /etc/passwd filtering, GECOS, initials, safe profile merge.
{
    const passwd = [
        "root:x:0:0:root:/root:/bin/bash",
        "greeter:x:970:970:Greeter:/var/lib/greeter:/sbin/nologin",
        "nobody:x:65534:65534:Nobody:/:/usr/bin/nologin",
        "charlie:x:1002:1002:Charlie Day,Room 4:/var/users/charlie:/bin/zsh",
        "alice:x:1000:1000:Alice:/var/users/alice:/usr/bin/fish",
        "svc:x:1005:1005:Service:/srv:/bin/false"
    ].join("\n");

    const users = UserDiscovery.parsePasswd(passwd, { lastUser: "charlie" });
    eq(users.map(u => u.username), ["charlie", "alice"]);
    assert.strictEqual(users[0].displayName, "Charlie Day");
    assert.strictEqual(users[0].initials, "CD");
    assert.strictEqual(users[1].initials, "AL");

    const merged = UserDiscovery.mergeProfile(users[0], {
        displayName: "Charlie",
        wallpaper: "/var/cache/lerp-greeter/users/charlie/wallpaper",
        avatar: "../etc/shadow",
        darkMode: false,
        variant: "lerp",
        use24h: false
    });
    assert.strictEqual(merged.displayName, "Charlie");
    assert.strictEqual(merged.wallpaper, "/var/cache/lerp-greeter/users/charlie/wallpaper");
    assert.strictEqual(merged.avatar, "");
    assert.strictEqual(merged.darkMode, false);
    assert.strictEqual(merged.variant, "lerp");
    assert.strictEqual(merged.use24h, false);
}

// GreeterSettings: config, state roundtrip, strict debug gating.
{
    const cfg = GreeterSettings.parseConfig('{"variant":"lerp","use24h":false,"showHostname":false}');
    assert.strictEqual(cfg.variant, "lerp");
    assert.strictEqual(cfg.use24h, false);
    assert.strictEqual(cfg.showHostname, false);
    assert.strictEqual(cfg.allowPowerActions, true);

    const state = GreeterSettings.parseState('{"lastUser":"alice","lastSessions":{"alice":"hyprlerp"},"highContrast":true,"largeText":true,"darkModeOverride":false,"kbLayoutCode":"fr"}');
    const roundtrip = GreeterSettings.parseState(GreeterSettings.serializeState(state));
    eq(roundtrip, plain(state));
    assert.strictEqual(roundtrip.largeText, true);
    assert.strictEqual(roundtrip.darkModeOverride, false);
    assert.strictEqual(roundtrip.kbLayoutCode, "fr");

    // KeyboardLayouts: parsing, short codes, catalog merging, and dynamic layout addition.
    {
        assert.strictEqual(KeyboardLayouts.shortCodeFor("English (US)"), "U.S.");
        assert.strictEqual(KeyboardLayouts.shortCodeFor("French"), "FR");
        assert.strictEqual(KeyboardLayouts.shortCodeFor("Arabic"), "AR");
        assert.strictEqual(KeyboardLayouts.shortCodeFor("de"), "DE");

        const cfgKbs = KeyboardLayouts.parseLayoutSpec("us,fr", ",azerty");
        assert.strictEqual(cfgKbs.length, 2);
        assert.strictEqual(cfgKbs[0].code, "us");
        assert.strictEqual(cfgKbs[1].code, "fr");
        assert.strictEqual(cfgKbs[1].variant, "azerty");

        const merged = KeyboardLayouts.ensureLayoutInList(cfgKbs, "de", "");
        assert.strictEqual(merged.index, 2);
        assert.strictEqual(merged.layoutCsv, "us,fr,de");
        assert.strictEqual(merged.variantCsv, ",azerty,");

        const existing = KeyboardLayouts.ensureLayoutInList(merged.list, "us", "");
        assert.strictEqual(existing.index, 0);
        assert.strictEqual(existing.list.length, 3);

        const catalog = KeyboardLayouts.buildCatalog(cfgKbs);
        assert.strictEqual(catalog[0].configured, true);
        assert.strictEqual(catalog[1].configured, true);
        assert.ok(catalog.some(x => x.code === "ar" && x.configured === false));
    }

    const lockedEnv = { LERP_GREETER_PREVIEW: "1", LERP_GREETER_MOCK_2FA: "1", LERP_GREETER_CLOCK: "09:41" };
    const noDebug = GreeterSettings.parseDebugFlags(k => lockedEnv[k] || "");
    assert.strictEqual(noDebug.debug, false);
    assert.strictEqual(noDebug.preview, false);
    assert.strictEqual(noDebug.mock2fa, false);
    assert.strictEqual(noDebug.clockText, "");

    const withDebug = GreeterSettings.parseDebugFlags(k => ({ ...lockedEnv, LERP_GREETER_DEBUG: "1" })[k] || "");
    assert.strictEqual(withDebug.debug, true);
    assert.strictEqual(withDebug.preview, true);
    assert.strictEqual(withDebug.mock2fa, true);
    assert.strictEqual(withDebug.clockText, "09:41");
}

console.log("greeter-core: ok");
NODE
