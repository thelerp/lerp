#include "core/GreetdClient.hpp"
#include "core/GreeterDiscovery.hpp"
#include "core/GreeterSettings.hpp"
#include "core/GreeterState.hpp"
#include "lock/InstanceLock.hpp"
#include "lock/PamAuthenticator.hpp"

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace lerp::greeter;

class TestGreeterCore final : public QObject {
  Q_OBJECT

private slots:
  void stateMachineDirectSubmit();
  void stateMachineVisible2fa();
  void stateMachineAuthFailure();
  void stateMachineUserSwitchCancelsSession();
  void sessionDiscoveryExecAndDesktopEntries();
  void userDiscoveryPasswdAndProfileMerge();
  void settingsConfigStateAndDebugGating();
  void keyboardLayoutCatalogAndEnsure();
  void greetdClientFramingAndLiveSocket();
  void greetdClientPreviewMockMode();
  void pamAuthenticatorPreviewAndServiceResolution();
  void instanceLockAndAwwwCacheParsing();
};

void TestGreeterCore::stateMachineDirectSubmit() {
  AuthState st = createState(QStringLiteral("alice"));
  QCOMPARE(st.phase, AuthPhase::Idle);
  QVERIFY(!st.isBusy());

  auto r = submitInput(st, QStringLiteral("s3cr3t"));
  st = r.state;
  QCOMPARE(r.action.type, AuthActionType::CreateSession);
  QCOMPARE(r.action.user, QStringLiteral("alice"));
  QCOMPARE(st.phase, AuthPhase::Creating);
  QVERIFY(st.isBusy());

  r = onAuthMessage(st, QStringLiteral("Password:"), false, true, false);
  st = r.state;
  QCOMPARE(r.action.type, AuthActionType::Respond);
  QCOMPARE(r.action.response, QStringLiteral("s3cr3t"));
  QCOMPARE(st.phase, AuthPhase::Responding);
  QVERIFY(!st.queuedResponse.has_value());

  r = onReadyToLaunch(st);
  st = r.state;
  QCOMPARE(r.action.type, AuthActionType::Launch);
  QCOMPARE(st.phase, AuthPhase::Launching);

  r = onLaunched(st);
  st = r.state;
  QCOMPARE(st.phase, AuthPhase::Launched);
  QVERIFY(!st.sessionActive);
}

void TestGreeterCore::stateMachineVisible2fa() {
  AuthState st = createState(QStringLiteral("alice"));
  st = submitInput(st, QStringLiteral("pw1")).state;
  auto r = onAuthMessage(st, QStringLiteral("Password:"), false, true, false);
  st = r.state;
  QCOMPARE(r.action.type, AuthActionType::Respond);
  QCOMPARE(r.action.response, QStringLiteral("pw1"));

  r = onAuthMessage(st, QStringLiteral("Verification code:"), false, true, true);
  st = r.state;
  QCOMPARE(r.action.type, AuthActionType::None);
  QCOMPARE(st.phase, AuthPhase::Prompting);
  QVERIFY(st.echoInput);
  QCOMPARE(st.promptMessage, QStringLiteral("Verification code:"));

  r = onAuthMessage(st, QStringLiteral("Touch key"), false, false, false);
  st = r.state;
  QCOMPARE(r.action.type, AuthActionType::None);
  QCOMPARE(st.infoMessage, QStringLiteral("Touch key"));

  r = submitInput(st, QStringLiteral("123456"));
  st = r.state;
  QCOMPARE(r.action.type, AuthActionType::Respond);
  QCOMPARE(r.action.response, QStringLiteral("123456"));
  QCOMPARE(st.phase, AuthPhase::Responding);
}

void TestGreeterCore::stateMachineAuthFailure() {
  AuthState st = createState(QStringLiteral("alice"));
  st = submitInput(st, QStringLiteral("bad")).state;
  auto r = onAuthFailure(st, QStringLiteral("Incorrect password"));
  st = r.state;
  QCOMPARE(st.phase, AuthPhase::Idle);
  QVERIFY(!st.sessionActive);
  QVERIFY(!st.queuedResponse.has_value());
  QCOMPARE(st.failureCount, 1);
  QCOMPARE(st.errorMessage, QStringLiteral("Incorrect password"));
}

void TestGreeterCore::stateMachineUserSwitchCancelsSession() {
  AuthState st = createState(QStringLiteral("alice"));
  st = beginAuth(st, QStringLiteral("alice"), std::nullopt).state;
  auto r = selectUser(st, QStringLiteral("bob"));
  QCOMPARE(r.action.type, AuthActionType::CancelSession);
  QCOMPARE(r.state.username, QStringLiteral("bob"));
  QCOMPARE(r.state.phase, AuthPhase::Idle);
  QVERIFY(!r.state.sessionActive);

  AuthState prompting = beginAuth(createState(QStringLiteral("alice")), QStringLiteral("alice"), std::nullopt).state;
  prompting = onAuthMessage(prompting, QStringLiteral("Verification code:"), false, true, true).state;
  QCOMPARE(prompting.phase, AuthPhase::Prompting);
  QVERIFY(!prompting.isBusy());
  auto edited = selectUser(prompting, QStringLiteral("charlie"));
  QCOMPARE(edited.action.type, AuthActionType::CancelSession);
  QCOMPARE(edited.state.username, QStringLiteral("charlie"));
  QCOMPARE(edited.state.phase, AuthPhase::Idle);
  QVERIFY(!edited.state.sessionActive);

  auto empty = beginAuth(createState(), QString{}, QStringLiteral("pw"));
  QCOMPARE(empty.action.type, AuthActionType::None);
  QVERIFY(!empty.state.errorMessage.isEmpty());
}

void TestGreeterCore::sessionDiscoveryExecAndDesktopEntries() {
  QCOMPARE(parseExec(QStringLiteral(R"(sh -c "if command -v uwsm >/dev/null 2>&1; then exec Hyprland; fi" %U)")),
           (QStringList{QStringLiteral("sh"), QStringLiteral("-c"),
                        QStringLiteral("if command -v uwsm >/dev/null 2>&1; then exec Hyprland; fi")}));
  QCOMPARE(parseExec(QStringLiteral(R"(/usr/bin/start-hyprland --flag "a\"b" 100%% %f)")),
           (QStringList{QStringLiteral("/usr/bin/start-hyprland"), QStringLiteral("--flag"),
                        QStringLiteral("a\"b"), QStringLiteral("100%")}));

  const auto lerpEntry = parseDesktopEntry(
      QStringLiteral("[Desktop Entry]\n"
                     "Name=Lerp\n"
                     "Comment=Lerp desktop session (hyprlerp)\n"
                     "Exec=/usr/local/bin/hyprlerp-session\n"
                     "Type=Application\n"
                     "DesktopNames=Hyprland\n"),
      QStringLiteral("/usr/share/wayland-sessions/hyprlerp.desktop"),
      QStringLiteral("wayland"));
  QVERIFY(lerpEntry.has_value());
  QCOMPARE(lerpEntry->id, QStringLiteral("hyprlerp"));
  QCOMPARE(lerpEntry->command, QStringList{QStringLiteral("/usr/local/bin/hyprlerp-session")});
  QCOMPARE(lerpEntry->environment,
           (QStringList{QStringLiteral("XDG_SESSION_TYPE=wayland"),
                        QStringLiteral("XDG_SESSION_CLASS=user"),
                        QStringLiteral("XDG_CURRENT_DESKTOP=Hyprland"),
                        QStringLiteral("XDG_SESSION_DESKTOP=Hyprland"),
                        QStringLiteral("DESKTOP_SESSION=hyprlerp")}));
  QCOMPARE(resolveLaunchCommand(lerpEntry, QStringLiteral("startx")),
           QStringList{QStringLiteral("/usr/local/bin/hyprlerp-session")});

  const auto hidden = parseDesktopEntry(
      QStringLiteral("[Desktop Entry]\nName=Hidden\nExec=foo\nHidden=true\n"),
      QStringLiteral("/usr/share/wayland-sessions/hidden.desktop"),
      QStringLiteral("wayland"));
  QVERIFY(!hidden.has_value());

  const auto hypr = parseDesktopEntry(
      QStringLiteral("[Desktop Entry]\nName=Hyprland\nExec=Hyprland\nDesktopNames=Hyprland\n"),
      QStringLiteral("/usr/share/wayland-sessions/hyprland.desktop"),
      QStringLiteral("wayland"));
  const auto x11 = parseDesktopEntry(
      QStringLiteral("[Desktop Entry]\nName=Awesome\nExec=awesome\n"),
      QStringLiteral("/usr/share/xsessions/awesome.desktop"),
      QStringLiteral("x11"));
  QVERIFY(hypr.has_value());
  QVERIFY(x11.has_value());

  const QStringList x11Startx = resolveLaunchCommand(x11, QStringLiteral("startx"));
  QCOMPARE(x11Startx.size(), 6);
  QCOMPARE(x11Startx[0], QStringLiteral("/bin/sh"));
  QCOMPARE(x11Startx[4], QStringLiteral("startx"));
  QCOMPARE(x11Startx[5], QStringLiteral("awesome"));
  QCOMPARE(resolveLaunchCommand(x11, QStringLiteral("xinit")),
           (QStringList{QStringLiteral("xinit"), QStringLiteral("awesome")}));

  QVERIFY(supportsSeamlessHandover(*lerpEntry, lerpEntry->environment));
  QVERIFY(supportsSeamlessHandover(*hypr, hypr->environment));
  QVERIFY(!supportsSeamlessHandover(*x11, x11->environment));

  const auto plasmaWl = parseDesktopEntry(
      QStringLiteral("[Desktop Entry]\nName=Plasma (Wayland)\nExec=/usr/bin/startplasma-wayland\nDesktopNames=KDE\n"),
      QStringLiteral("/usr/share/wayland-sessions/plasma.desktop"),
      QStringLiteral("wayland"));
  QVERIFY(plasmaWl.has_value());
  QVERIFY(!supportsSeamlessHandover(*plasmaWl, plasmaWl->environment));

  const auto sorted = sortSessions({*x11, *hypr, *lerpEntry, *lerpEntry});
  QCOMPARE(sorted.size(), std::size_t{3});
  QCOMPARE(sorted[0].id, QStringLiteral("hyprlerp"));
  QCOMPARE(sorted[1].id, QStringLiteral("hyprland"));
  QCOMPARE(sorted[2].id, QStringLiteral("awesome"));
  QCOMPARE(resolveDefaultSessionIndex(sorted, QStringLiteral("hyprland")), 1);
  QCOMPARE(resolveDefaultSessionIndex(sorted, QStringLiteral("missing")), 0);
}

void TestGreeterCore::userDiscoveryPasswdAndProfileMerge() {
  const QString passwd = QStringLiteral(
      "root:x:0:0:root:/root:/bin/bash\n"
      "greeter:x:970:970:Greeter:/var/lib/greeter:/sbin/nologin\n"
      "nobody:x:65534:65534:Nobody:/:/usr/bin/nologin\n"
      "charlie:x:1002:1002:Charlie Day,Room 4:/var/users/charlie:/bin/zsh\n"
      "alice:x:1000:1000:Alice:/var/users/alice:/usr/bin/fish\n"
      "svc:x:1005:1005:Service:/srv:/bin/false\n");

  const auto users = parsePasswd(passwd, QStringLiteral("charlie"));
  QCOMPARE(users.size(), std::size_t{2});
  QCOMPARE(users[0].username, QStringLiteral("charlie"));
  QCOMPARE(users[1].username, QStringLiteral("alice"));
  QCOMPARE(users[0].displayName, QStringLiteral("Charlie Day"));
  QCOMPARE(users[0].initials, QStringLiteral("CD"));
  QCOMPARE(users[1].initials, QStringLiteral("AL"));

  const QByteArray profJson = R"({
    "displayName": "Charlie",
    "wallpaper": "/var/cache/lerp-greeter/users/charlie/wallpaper",
    "avatar": "../etc/shadow",
    "darkMode": false,
    "variant": "lerp",
    "use24h": false
  })";
  const UserEntry merged = mergeUserProfile(users[0], profJson);
  QCOMPARE(merged.displayName, QStringLiteral("Charlie"));
  QCOMPARE(merged.wallpaper, QStringLiteral("/var/cache/lerp-greeter/users/charlie/wallpaper"));
  QVERIFY(merged.avatar.isEmpty());
  QCOMPARE(merged.darkMode, false);
  QCOMPARE(merged.variant, QStringLiteral("lerp"));
  QCOMPARE(merged.use24h, false);
}

void TestGreeterCore::settingsConfigStateAndDebugGating() {
  const GreeterConfig cfg = parseConfig(R"({"variant":"lerp","use24h":false,"showHostname":false})");
  QCOMPARE(cfg.variant, QStringLiteral("lerp"));
  QCOMPARE(cfg.use24h, false);
  QCOMPARE(cfg.showHostname, false);
  QCOMPARE(cfg.allowPowerActions, true);

  const PersistedState st = parseState(
      R"({"lastUser":"alice","lastSessions":{"alice":"hyprlerp"},"highContrast":true,"largeText":true,"darkModeOverride":false,"kbLayoutCode":"fr"})");
  const PersistedState rt = parseState(serializeState(st));
  QCOMPARE(rt, st);
  QCOMPARE(rt.largeText, true);
  QVERIFY(rt.darkModeOverride.has_value());
  QCOMPARE(*rt.darkModeOverride, false);
  QCOMPARE(rt.kbLayoutCode, QStringLiteral("fr"));

  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  QVERIFY(saveStateFileAtomic(tmp.path(), st));
  QCOMPARE(loadStateFile(tmp.path()), st);

  const auto lockedEnv = [](const QString& k) -> QString {
    if (k == QStringLiteral("LERP_GREETER_PREVIEW")) return QStringLiteral("1");
    if (k == QStringLiteral("LERP_GREETER_MOCK_2FA")) return QStringLiteral("1");
    if (k == QStringLiteral("LERP_GREETER_CLOCK")) return QStringLiteral("09:41");
    return {};
  };
  const DebugFlags noDbg = parseDebugFlags(lockedEnv);
  QVERIFY(!noDbg.debug);
  QVERIFY(!noDbg.preview);
  QVERIFY(!noDbg.mock2fa);
  QVERIFY(noDbg.clockText.isEmpty());

  const DebugFlags withDbg = parseDebugFlags([&](const QString& k) -> QString {
    if (k == QStringLiteral("LERP_GREETER_DEBUG")) return QStringLiteral("1");
    return lockedEnv(k);
  });
  QVERIFY(withDbg.debug);
  QVERIFY(withDbg.preview);
  QVERIFY(withDbg.mock2fa);
  QCOMPARE(withDbg.clockText, QStringLiteral("09:41"));
}

void TestGreeterCore::keyboardLayoutCatalogAndEnsure() {
  QCOMPARE(shortCodeForLayout(QStringLiteral("English (US)")), QStringLiteral("U.S."));
  QCOMPARE(shortCodeForLayout(QStringLiteral("French")), QStringLiteral("FR"));
  QCOMPARE(shortCodeForLayout(QStringLiteral("Arabic")), QStringLiteral("AR"));
  QCOMPARE(shortCodeForLayout(QStringLiteral("de")), QStringLiteral("DE"));

  const auto cfgKbs = parseLayoutSpec(QStringLiteral("us,fr"), QStringLiteral(",azerty"));
  QCOMPARE(cfgKbs.size(), std::size_t{2});
  QCOMPARE(cfgKbs[0].code, QStringLiteral("us"));
  QCOMPARE(cfgKbs[1].code, QStringLiteral("fr"));
  QCOMPARE(cfgKbs[1].variant, QStringLiteral("azerty"));

  const auto merged = ensureLayoutInList(cfgKbs, QStringLiteral("de"), {});
  QCOMPARE(merged.index, 2);
  QCOMPARE(merged.layoutCsv, QStringLiteral("us,fr,de"));
  QCOMPARE(merged.variantCsv, QStringLiteral(",azerty,"));

  const auto existing = ensureLayoutInList(merged.list, QStringLiteral("us"), {});
  QCOMPARE(existing.index, 0);
  QCOMPARE(existing.list.size(), std::size_t{3});

  const auto catalog = buildLayoutCatalog(cfgKbs);
  QVERIFY(catalog.size() > 2);
  QVERIFY(catalog[0].configured);
  QVERIFY(catalog[1].configured);
  const bool hasUnconfiguredAr = std::ranges::any_of(catalog, [](const KeyboardLayout& k) {
    return k.code == QStringLiteral("ar") && !k.configured;
  });
  QVERIFY(hasUnconfiguredAr);
}

void TestGreeterCore::greetdClientFramingAndLiveSocket() {
  QJsonObject sample;
  sample.insert(QStringLiteral("type"), QStringLiteral("success"));
  QByteArray wire = GreetdClient::encodeFrame(sample);
  wire.append(GreetdClient::encodeFrame(sample));

  bool err = false;
  const auto decoded = GreetdClient::decodeFrames(wire, &err);
  QVERIFY(!err);
  QCOMPARE(decoded.size(), std::size_t{2});
  QVERIFY(wire.isEmpty());

  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  const QString sockPath = tmp.filePath(QStringLiteral("greetd.sock"));

  QLocalServer server;
  QVERIFY(server.listen(sockPath));

  QByteArray serverBuf;
  connect(&server, &QLocalServer::newConnection, &server, [&]() {
    QLocalSocket* conn = server.nextPendingConnection();
    connect(conn, &QLocalSocket::readyRead, conn, [conn, &serverBuf]() {
      serverBuf.append(conn->readAll());
      const auto reqs = GreetdClient::decodeFrames(serverBuf);
      for (const QJsonObject& req : reqs) {
        const QString type = req.value(QStringLiteral("type")).toString();
        QJsonObject resp;
        if (type == QStringLiteral("create_session")) {
          resp.insert(QStringLiteral("type"), QStringLiteral("auth_message"));
          resp.insert(QStringLiteral("auth_message_type"), QStringLiteral("secret"));
          resp.insert(QStringLiteral("auth_message"), QStringLiteral("Password:"));
        } else if (type == QStringLiteral("post_auth_message_response")) {
          if (req.value(QStringLiteral("response")).toString() == QStringLiteral("secret")) {
            resp.insert(QStringLiteral("type"), QStringLiteral("success"));
          } else {
            resp.insert(QStringLiteral("type"), QStringLiteral("error"));
            resp.insert(QStringLiteral("error_type"), QStringLiteral("auth_error"));
            resp.insert(QStringLiteral("description"), QStringLiteral("Bad password"));
          }
        } else if (type == QStringLiteral("start_session")) {
          resp.insert(QStringLiteral("type"), QStringLiteral("success"));
        }
        conn->write(GreetdClient::encodeFrame(resp));
        conn->flush();
      }
    });
  });

  GreetdClient client;
  client.setSocketPath(sockPath);
  QVERIFY(client.isLiveAvailable());

  QSignalSpy msgSpy(&client, &GreetdClient::authMessage);
  QSignalSpy readySpy(&client, &GreetdClient::readyToLaunch);
  QSignalSpy launchSpy(&client, &GreetdClient::launched);

  client.createSession(QStringLiteral("alice"));
  QTRY_COMPARE(msgSpy.count(), 1);
  QCOMPARE(msgSpy.first().at(0).toString(), QStringLiteral("Password:"));

  client.postAuthResponse(QStringLiteral("secret"));
  QTRY_COMPARE(readySpy.count(), 1);

  client.startSession({QStringLiteral("hyprlerp-session")}, {QStringLiteral("XDG_SESSION_TYPE=wayland")});
  QTRY_COMPARE(launchSpy.count(), 1);
}

void TestGreeterCore::greetdClientPreviewMockMode() {
  GreetdClient client;
  client.setPreviewMode(true);
  QVERIFY(!client.isLiveAvailable());

  QSignalSpy msgSpy(&client, &GreetdClient::authMessage);
  QSignalSpy failSpy(&client, &GreetdClient::authFailure);
  QSignalSpy readySpy(&client, &GreetdClient::readyToLaunch);

  client.createSession(QStringLiteral("demo"));
  QTRY_COMPARE(msgSpy.count(), 1);

  client.postAuthResponse(QStringLiteral("wrongpass"));
  QTRY_COMPARE(failSpy.count(), 1);

  client.postAuthResponse(QStringLiteral("demo"));
  QTRY_COMPARE(readySpy.count(), 1);
}

void TestGreeterCore::pamAuthenticatorPreviewAndServiceResolution() {
  // Verify SecureString wipes its buffer.
  SecureString sec("top-secret-pass");
  QCOMPARE(sec.size(), std::size_t{15});
  sec.wipe();
  QVERIFY(sec.empty());

  QString qsec = QStringLiteral("another-secret");
  wipeQString(qsec);
  QVERIFY(qsec.isEmpty());

  // Verify PAM service fallback when /etc/pam.d/lerp-lock is missing vs present.
  QTemporaryDir pamDir;
  QVERIFY(pamDir.isValid());
  QCOMPARE(PamAuthenticator::resolvePamService(pamDir.path()), QStringLiteral("login"));

  QFile svcFile(pamDir.filePath(QStringLiteral("lerp-lock")));
  QVERIFY(svcFile.open(QIODevice::WriteOnly));
  svcFile.write("#%PAM-1.0\nauth include system-auth\n");
  svcFile.close();
  QCOMPARE(PamAuthenticator::resolvePamService(pamDir.path()), QStringLiteral("lerp-lock"));

  // Verify async preview-mode PAM authentication on worker jthread.
  PamAuthenticator pam;
  pam.setPreviewMode(true);
  pam.setMinFailureDelayMs(0);

  QSignalSpy okSpy(&pam, &PamAuthenticator::authenticated);
  QSignalSpy failSpy(&pam, &PamAuthenticator::authFailed);

  pam.authenticate(QStringLiteral("wrong-password"));
  QTRY_COMPARE(failSpy.count(), 1);
  QCOMPARE(okSpy.count(), 0);
  QVERIFY(!pam.isBusy());

  pam.authenticate(QStringLiteral("lerp"));
  QTRY_COMPARE(okSpy.count(), 1);
  QCOMPARE(failSpy.count(), 1);
  QVERIFY(!pam.isBusy());
}

void TestGreeterCore::instanceLockAndAwwwCacheParsing() {
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  const QString lockPath = tmp.filePath(QStringLiteral("lerp-lock.lock"));

  InstanceLock first;
  QVERIFY(first.acquire(lockPath));
  QVERIFY(first.isHeld());

  InstanceLock second;
  QVERIFY(!second.acquire(lockPath));
  QVERIFY(!second.isHeld());

  first.release();
  QVERIFY(!first.isHeld());
  QVERIFY(second.acquire(lockPath));
  QVERIFY(second.isHeld());

  // Verify awww NUL-separated cache entry parsing & path traversal rejection.
  const QByteArray validCache("\0crop:center\0Lanczos3\0/var/wallpapers/Golden Gate-dark.png", 58);
  QCOMPARE(parseAwwwCacheFile(validCache), QStringLiteral("/var/wallpapers/Golden Gate-dark.png"));

  const QByteArray traversalCache("\0crop:center\0../etc/shadow", 26);
  QVERIFY(parseAwwwCacheFile(traversalCache).isEmpty());
  QVERIFY(parseAwwwCacheFile(QByteArray()).isEmpty());
}

QTEST_GUILESS_MAIN(TestGreeterCore)
#include "tst_greeter_core.moc"
