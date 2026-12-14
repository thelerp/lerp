#include "DBusHelpers.h"
#include "tst_system_common.h"

class TestSystem : public QObject
{
    Q_OBJECT

private slots:
    void systemInfoHelpersAndReadOnlyQueries();
    void systemdBridgeHelpersAndReadOnlyQueries();
    void accountsBridgeHelpersAndReadOnlyQueries();
    void networkBridgeHelpersAndReadOnlyQueries();
    void securityValidatorsAndRejectionGuards();
    void mockDBusWritePathsAndPolkitAuth();
    void updatesBridgeHelpersAndNativeProbes();
    void shortcutsBridgePersistenceAndHyprSocket();
};

void TestSystem::systemInfoHelpersAndReadOnlyQueries()
{
    QVERIFY(SystemInfo::isJunkDmi(QString()));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("   ")));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("None")));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("Not Applicable")));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("Not Specified")));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("N/A")));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("-")));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("Unknown Product")));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("To be filled by O.E.M.")));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("Default string")));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("System Product Name")));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("System Version")));
    QVERIFY(SystemInfo::isJunkDmi(QStringLiteral("Type1ProductConfigId")));
    QVERIFY(!SystemInfo::isJunkDmi(QStringLiteral("ThinkPad X1 Carbon")));
    QVERIFY(!SystemInfo::isJunkDmi(QStringLiteral("Framework Laptop 13")));

    QCOMPARE(SystemInfo::cleanVendor(QStringLiteral("Dell Inc.")), QStringLiteral("Dell"));
    QCOMPARE(SystemInfo::cleanVendor(QStringLiteral("ASUSTeK Computer Inc.")),
             QStringLiteral("ASUSTeK"));
    QCOMPARE(SystemInfo::cleanVendor(QStringLiteral("Intel Corporation")),
             QStringLiteral("Intel"));
    QCOMPARE(SystemInfo::cleanVendor(QStringLiteral("Gigabyte Corp.")),
             QStringLiteral("Gigabyte"));
    QCOMPARE(SystemInfo::cleanVendor(QStringLiteral("Micro-Star International Co., Ltd.")),
             QStringLiteral("Micro-Star International"));
    QCOMPARE(SystemInfo::cleanVendor(QStringLiteral("Lenovo")), QStringLiteral("Lenovo"));

    QCOMPARE(SystemInfo::cleanCpuName(QStringLiteral("Intel(R) Core(TM) i7-13700K CPU @ 3.40GHz")),
             QStringLiteral("Intel Core i7-13700K"));
    QCOMPARE(SystemInfo::cleanCpuName(QStringLiteral("AMD Ryzen 7 7840U w/ Radeon 780M Graphics")),
             QStringLiteral("AMD Ryzen 7 7840U"));
    QCOMPARE(SystemInfo::cleanCpuName(QStringLiteral("AMD Ryzen 5 5600G with Radeon Graphics")),
             QStringLiteral("AMD Ryzen 5 5600G"));
    QCOMPARE(SystemInfo::cleanCpuName(QStringLiteral("Custom   Chip CPU")),
             QStringLiteral("Custom Chip"));

    QCOMPARE(SystemInfo::roundMemTotalGb(0), 0);
    QCOMPARE(SystemInfo::roundMemTotalGb(1048576ULL), 1);
    QCOMPARE(SystemInfo::roundMemTotalGb(8000000ULL), 8);
    QCOMPARE(SystemInfo::roundMemTotalGb(16000000ULL), 16);
    QCOMPARE(SystemInfo::roundMemTotalGb(32500000ULL), 32);
    QCOMPARE(SystemInfo::roundMemTotalGb(65000000ULL), 64);

    QCOMPARE(SystemInfo::formatStorageBytes(-10.0), QStringLiteral("0 GB"));
    QCOMPARE(SystemInfo::formatStorageBytes(std::numeric_limits<double>::quiet_NaN()),
             QStringLiteral("0 GB"));
    QCOMPARE(SystemInfo::formatStorageBytes(0.0), QStringLiteral("0 GB"));
    QCOMPARE(SystemInfo::formatStorageBytes(512e9), QStringLiteral("512 GB"));
    QCOMPARE(SystemInfo::formatStorageBytes(1.5e12), QStringLiteral("1.5 TB"));
    QCOMPARE(SystemInfo::formatStorageBytes(2.0e12), QStringLiteral("2.0 TB"));

    const QHash<QString, QString> os = SystemInfo::parseOsRelease(QStringLiteral(
        "# os-release fixture\n"
        "\n"
        "NAME=\"Arch \\\"Custom\\\" Linux\"\n"
        "ID='arch'\n"
        "BUILD_ID=rolling\n"
        "MALFORMED_LINE\n"));
    QCOMPARE(os.value(QStringLiteral("NAME")), QStringLiteral("Arch \"Custom\" Linux"));
    QCOMPARE(os.value(QStringLiteral("ID")), QStringLiteral("arch"));
    QCOMPARE(os.value(QStringLiteral("BUILD_ID")), QStringLiteral("rolling"));
    QVERIFY(!os.contains(QStringLiteral("MALFORMED_LINE")));

    QCOMPARE(AudioBridge::formatSoundLabel(QStringLiteral("message-new-instant.oga")),
             QStringLiteral("Message New Instant"));
    QCOMPARE(AudioBridge::formatSoundLabel(QStringLiteral("bell_chime.wav")),
             QStringLiteral("Bell Chime"));
    QCOMPARE(AudioBridge::formatSoundLabel(QStringLiteral("ping")), QStringLiteral("Ping"));

    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    const QString dir1 = temp.filePath(QStringLiteral("sounds1"));
    const QString dir2 = temp.filePath(QStringLiteral("sounds2"));
    QVERIFY(QDir().mkpath(dir1));
    QVERIFY(QDir().mkpath(dir2));
    writeFile(dir1 + QStringLiteral("/bell-drip.wav"), "wav");
    writeFile(dir1 + QStringLiteral("/message-new.oga"), "oga");
    writeFile(dir1 + QStringLiteral("/audio-channel-front.oga"), "skip");
    writeFile(dir1 + QStringLiteral("/service-login.ogg"), "skip");
    writeFile(dir1 + QStringLiteral("/trash-empty.wav"), "skip");
    writeFile(dir1 + QStringLiteral("/readme.txt"), "skip");
    writeFile(dir2 + QStringLiteral("/bell-drip.ogg"), "dup");
    writeFile(dir2 + QStringLiteral("/crystal_ping.ogg"), "ogg");

    const QVariantList sounds = AudioBridge::scanAlertSounds(
        {dir1, dir2, temp.filePath(QStringLiteral("missing"))});
    QCOMPARE(sounds.size(), 3);
    QHash<QString, QString> soundPaths;
    for (const QVariant &entry : sounds) {
        const QVariantMap map = entry.toMap();
        soundPaths.insert(map.value(QStringLiteral("label")).toString(),
                          map.value(QStringLiteral("path")).toString());
    }
    QCOMPARE(soundPaths.value(QStringLiteral("Bell Drip")),
             dir1 + QStringLiteral("/bell-drip.wav"));
    QCOMPARE(soundPaths.value(QStringLiteral("Message New")),
             dir1 + QStringLiteral("/message-new.oga"));
    QCOMPARE(soundPaths.value(QStringLiteral("Crystal Ping")),
             dir2 + QStringLiteral("/crystal_ping.ogg"));

    SystemInfo info;
    AudioBridge audioBridge;
    const QVariantMap about = info.aboutInfo();
    const QStringList aboutKeys = {
        QStringLiteral("model"),         QStringLiteral("sub"),
        QStringLiteral("kind"),          QStringLiteral("hostname"),
        QStringLiteral("serial"),        QStringLiteral("cpu"),
        QStringLiteral("cpusub"),        QStringLiteral("gpu"),
        QStringLiteral("mem"),           QStringLiteral("disk"),
        QStringLiteral("diskused"),      QStringLiteral("disksub"),
        QStringLiteral("kernel"),        QStringLiteral("hyprland"),
        QStringLiteral("quickshell"),    QStringLiteral("osname"),
        QStringLiteral("osver"),         QStringLiteral("pretty"),
        QStringLiteral("logo"),          QStringLiteral("osid"),
        QStringLiteral("home"),          QStringLiteral("uptimeSeconds"),
    };
    for (const QString &key : aboutKeys)
        QVERIFY2(about.contains(key), qPrintable(key));
    QVERIFY(!about.value(QStringLiteral("kernel")).toString().isEmpty());
    QVERIFY(!about.value(QStringLiteral("mem")).toString().isEmpty());
    QVERIFY(!about.value(QStringLiteral("hostname")).toString().isEmpty());
    QVERIFY(about.value(QStringLiteral("uptimeSeconds")).toLongLong() >= 0);

    const QVariantMap sound = audioBridge.soundInfo();
    QVERIFY(sound.contains(QStringLiteral("player")));
    QVERIFY(sound.contains(QStringLiteral("pulseAvailable")));
    QVERIFY(sound.contains(QStringLiteral("pactl")));
    QVERIFY(sound.contains(QStringLiteral("balance")));
    QVERIFY(sound.contains(QStringLiteral("sounds")));
    QVERIFY(!sound.value(QStringLiteral("player")).toString().isEmpty());
    QCOMPARE(sound.value(QStringLiteral("pulseAvailable")).typeId(), QMetaType::Bool);
    QCOMPARE(sound.value(QStringLiteral("pactl")).toString(),
             sound.value(QStringLiteral("pulseAvailable")).toBool() ? QStringLiteral("1")
                                                                    : QStringLiteral("0"));
    const double balance = sound.value(QStringLiteral("balance")).toDouble();
    QVERIFY(balance >= -1.0 && balance <= 1.0);
    QCOMPARE(sound.value(QStringLiteral("sounds")).typeId(), QMetaType::QVariantList);

    const QVariantMap audioA11y = audioBridge.audioA11yStatus();
    QVERIFY(audioA11y.contains(QStringLiteral("audio")));
    QVERIFY(audioA11y.contains(QStringLiteral("audioAvailable")));
    QVERIFY(audioA11y.contains(QStringLiteral("mono")));
    QVERIFY(audioA11y.contains(QStringLiteral("monoActive")));
    QVERIFY(audioA11y.contains(QStringLiteral("default_sink")));
}

void TestSystem::systemdBridgeHelpersAndReadOnlyQueries()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    const QString tzZiPath = temp.filePath(QStringLiteral("tzdata.zi"));
    writeFile(tzZiPath,
              "# tzdata.zi fixture\n"
              "Z Europe/Berlin 1:00 - CET\n"
              "Zone America/New_York -5:00 US EST\n"
              "L Europe/Berlin Europe/Zurich\n"
              "Link America/New_York US/Eastern\n"
              "Z Factory 0 - -00\n"
              "Z Etc/UTC 0 - UTC\n"
              "L UTC posix/UTC\n"
              "L UTC right/UTC\n"
              "Z Europe/Berlin 1:00 - CET\n");
    const QStringList parsedZones = SystemdBridge::parseTzDataZi(tzZiPath);
    QCOMPARE(parsedZones,
             (QStringList{QStringLiteral("America/New_York"), QStringLiteral("Etc/UTC"),
                          QStringLiteral("Europe/Berlin"), QStringLiteral("Europe/Zurich"),
                          QStringLiteral("US/Eastern")}));
    QVERIFY(parsedZones.contains(QStringLiteral("Etc/UTC")));
    QVERIFY(!parsedZones.contains(QStringLiteral("Factory")));
    QVERIFY(!parsedZones.contains(QStringLiteral("posix/UTC")));
    QVERIFY(!parsedZones.contains(QStringLiteral("right/UTC")));
    QVERIFY(SystemdBridge::parseTzDataZi(temp.filePath(QStringLiteral("missing.zi"))).isEmpty());

    const QString zoneRoot = temp.filePath(QStringLiteral("zoneinfo"));
    QVERIFY(QDir().mkpath(zoneRoot + QStringLiteral("/America")));
    QVERIFY(QDir().mkpath(zoneRoot + QStringLiteral("/Etc")));
    QVERIFY(QDir().mkpath(zoneRoot + QStringLiteral("/posix")));
    QVERIFY(QDir().mkpath(zoneRoot + QStringLiteral("/right")));
    const QByteArray tzifBytes("TZif2\0\0\0", 8);
    writeFile(zoneRoot + QStringLiteral("/America/Chicago"), tzifBytes);
    writeFile(zoneRoot + QStringLiteral("/UTC"), tzifBytes);
    writeFile(zoneRoot + QStringLiteral("/Etc/UTC"), tzifBytes);
    writeFile(zoneRoot + QStringLiteral("/posix/UTC"), tzifBytes);
    writeFile(zoneRoot + QStringLiteral("/right/UTC"), tzifBytes);
    writeFile(zoneRoot + QStringLiteral("/Factory"), tzifBytes);
    writeFile(zoneRoot + QStringLiteral("/.hidden"), tzifBytes);
    writeFile(zoneRoot + QStringLiteral("/America/Invalid"), "not-a-tzif");
    writeFile(zoneRoot + QStringLiteral("/iso3166.tab"), tzifBytes);

    const QStringList scannedZones = SystemdBridge::scanZoneinfoDir(zoneRoot);
    QCOMPARE(scannedZones,
             (QStringList{QStringLiteral("America/Chicago"), QStringLiteral("Etc/UTC"),
                          QStringLiteral("UTC")}));
    QVERIFY(scannedZones.contains(QStringLiteral("Etc/UTC")));
    QVERIFY(!scannedZones.contains(QStringLiteral("Factory")));
    QVERIFY(!scannedZones.contains(QStringLiteral("posix/UTC")));
    QVERIFY(!scannedZones.contains(QStringLiteral("right/UTC")));
    QVERIFY(SystemdBridge::scanZoneinfoDir(temp.filePath(QStringLiteral("no-zoneinfo"))).isEmpty());

    const QString tzTarget = zoneRoot + QStringLiteral("/Europe/Paris");
    QVERIFY(QDir().mkpath(zoneRoot + QStringLiteral("/Europe")));
    writeFile(tzTarget, tzifBytes);
    const QString localtimeLink = temp.filePath(QStringLiteral("localtime"));
    QVERIFY(QFile::link(tzTarget, localtimeLink));
    const QString timezoneFile = temp.filePath(QStringLiteral("timezone"));
    writeFile(timezoneFile, "Asia/Tokyo\n");
    QCOMPARE(SystemdBridge::readLocalTimezone(localtimeLink, timezoneFile),
             QStringLiteral("Europe/Paris"));
    QCOMPARE(SystemdBridge::readLocalTimezone(temp.filePath(QStringLiteral("no-link")),
                                              timezoneFile),
             QStringLiteral("Asia/Tokyo"));
    QCOMPARE(SystemdBridge::readLocalTimezone(temp.filePath(QStringLiteral("no-link")),
                                              temp.filePath(QStringLiteral("no-file"))),
             QString());

    const QString localePath = temp.filePath(QStringLiteral("locale.conf"));
    writeFile(localePath,
              "# locale fixture\n"
              "LANG=\"en_US.UTF-8\"\n"
              "LC_TIME='de_DE.UTF-8'\n"
              "LC_NUMERIC=C\n"
              "brokenline\n");
    const QVariantMap parsedLocale = SystemdBridge::parseLocaleConf(localePath);
    QCOMPARE(parsedLocale.value(QStringLiteral("lang")).toString(), QStringLiteral("en_US.UTF-8"));
    QCOMPARE(parsedLocale.value(QStringLiteral("localeList")).toStringList(),
             (QStringList{QStringLiteral("LANG=en_US.UTF-8"), QStringLiteral("LC_TIME=de_DE.UTF-8"),
                          QStringLiteral("LC_NUMERIC=C")}));
    const QVariantMap missingLocale =
        SystemdBridge::parseLocaleConf(temp.filePath(QStringLiteral("missing.conf")));
    QCOMPARE(missingLocale.value(QStringLiteral("lang")).toString(), QString());
    QVERIFY(missingLocale.value(QStringLiteral("localeList")).toStringList().isEmpty());

    SystemdBridge bridge;
    {
        ScopedEnvVar envZone("LERP_ZONEINFO_DIR", zoneRoot.toUtf8());
        QCOMPARE(bridge.listTimezones(),
                 (QStringList{QStringLiteral("America/Chicago"), QStringLiteral("Etc/UTC"),
                              QStringLiteral("Europe/Paris"), QStringLiteral("UTC")}));
    }
    const QStringList systemZones = bridge.listTimezones();
    if (QDir(QStringLiteral("/usr/share/zoneinfo")).exists())
        QVERIFY(!systemZones.isEmpty());

    const QVariantMap td = bridge.timedateStatus();
    QVERIFY(td.contains(QStringLiteral("available")));
    QVERIFY(td.contains(QStringLiteral("timezone")));
    QVERIFY(td.contains(QStringLiteral("ntp")));
    QVERIFY(td.contains(QStringLiteral("ntpSynchronized")));
    QVERIFY(td.contains(QStringLiteral("canNtp")));
    QCOMPARE(td.value(QStringLiteral("available")).typeId(), QMetaType::Bool);
    QCOMPARE(td.value(QStringLiteral("ntp")).typeId(), QMetaType::Bool);

    const QVariantMap host = bridge.hostnameInfo();
    QVERIFY(host.contains(QStringLiteral("available")));
    QVERIFY(host.contains(QStringLiteral("hostname")));
    QVERIFY(host.contains(QStringLiteral("staticHostname")));
    QVERIFY(host.contains(QStringLiteral("prettyHostname")));
    QVERIFY(host.contains(QStringLiteral("chassis")));
    QVERIFY(host.contains(QStringLiteral("iconName")));
    QVERIFY(!host.value(QStringLiteral("hostname")).toString().isEmpty());

    const QVariantMap loc = bridge.localeStatus();
    QVERIFY(loc.contains(QStringLiteral("available")));
    QVERIFY(loc.contains(QStringLiteral("lang")));
    QVERIFY(loc.contains(QStringLiteral("localeList")));
    QVERIFY(loc.contains(QStringLiteral("vconsoleKeymap")));
    QVERIFY(loc.contains(QStringLiteral("x11Layout")));
    QVERIFY(loc.contains(QStringLiteral("source")));
    QVERIFY(!loc.value(QStringLiteral("lang")).toString().isEmpty());
    QVERIFY(!loc.value(QStringLiteral("source")).toString().isEmpty());

    const QVariantMap sharing = bridge.sharingInfo();
    const QStringList sharingKeys = {
        QStringLiteral("systemdOk"),      QStringLiteral("hostname"),
        QStringLiteral("staticHostname"), QStringLiteral("pretty"),
        QStringLiteral("prettyHostname"), QStringLiteral("user"),
        QStringLiteral("ip"),             QStringLiteral("localIps"),
        QStringLiteral("ssh"),            QStringLiteral("rdp"),
        QStringLiteral("smb"),            QStringLiteral("mdns"),
    };
    for (const QString &key : sharingKeys)
        QVERIFY2(sharing.contains(key), qPrintable(key));
    QVERIFY(!sharing.value(QStringLiteral("hostname")).toString().isEmpty());
    for (const QString &svc : {QStringLiteral("ssh"), QStringLiteral("rdp"),
                               QStringLiteral("smb"), QStringLiteral("mdns")}) {
        QVERIFY(sharing.contains(svc + QStringLiteral("Installed")));
        QVERIFY(sharing.contains(svc + QStringLiteral("Active")));
        QVERIFY(sharing.contains(svc + QStringLiteral("Enabled")));
        QVERIFY(sharing.contains(svc + QStringLiteral("Unit")));
        QCOMPARE(sharing.value(svc).typeId(), QMetaType::QVariantMap);
    }
}

void TestSystem::accountsBridgeHelpersAndReadOnlyQueries()
{
    QTemporaryDir temp;
    QVERIFY(temp.isValid());

    const QString groupPath = temp.filePath(QStringLiteral("group"));
    writeFile(groupPath,
              "# group fixture\n"
              "root:x:0:\n"
              "wheel:x:10:alice, bob\n"
              "sudo:x:27:carol\n"
              "adm:x:4:dave,alice\n"
              "users:x:100:eve\n"
              "malformed\n");
    const QSet<QString> admins = AccountsBridge::readAdminUsersFromGroupFile(groupPath);
    QCOMPARE(admins, (QSet<QString>{QStringLiteral("alice"), QStringLiteral("bob"),
                                    QStringLiteral("carol"), QStringLiteral("dave")}));
    QVERIFY(AccountsBridge::readAdminUsersFromGroupFile(
                temp.filePath(QStringLiteral("missing-group")))
                .isEmpty());

    const QString bobHome = temp.filePath(QStringLiteral("home/bob"));
    const QString iconsDir = temp.filePath(QStringLiteral("icons"));
    QVERIFY(QDir().mkpath(bobHome));
    QVERIFY(QDir().mkpath(iconsDir));
    writeFile(bobHome + QStringLiteral("/.face"), "png");
    writeFile(iconsDir + QStringLiteral("/alice"), "png");

    const QString passwdPath = temp.filePath(QStringLiteral("passwd"));
    writeFile(passwdPath,
              QByteArray("root:x:0:0:root:/root:/bin/bash\n"
                         "daemon:x:1:1:daemon:/usr/sbin:/usr/sbin/nologin\n"
                         "nobody:x:65534:65534:nobody:/:/usr/bin/nologin\n"
                         "nologinuser:x:1005:1005:No Login:/home/user:/usr/bin/nologin\n"
                         "falseuser:x:1006:1006:False Shell:/home/username:/bin/false\n"
                         "charlie:x:1002:1002:Charlie User,Room 1:/home/example:/bin/zsh\n"
                         "bob:x:1001:1001:Bob Admin:")
                  + bobHome.toUtf8()
                  + QByteArray(":/bin/bash\n"
                               "alice:x:1000:1000:Alice Dev:/home/you:/bin/bash\n"));

    const QVariantList parsedUsers = AccountsBridge::parsePasswdUsers(
        passwdPath, {QStringLiteral("bob")}, 1002, QStringLiteral("charlie"), iconsDir);
    QCOMPARE(parsedUsers.size(), 3);
    const QVariantMap first = parsedUsers.at(0).toMap();
    const QVariantMap second = parsedUsers.at(1).toMap();
    const QVariantMap third = parsedUsers.at(2).toMap();
    QCOMPARE(first.value(QStringLiteral("user")).toString(), QStringLiteral("charlie"));
    QCOMPARE(first.value(QStringLiteral("isSelf")).toBool(), true);
    QCOMPARE(first.value(QStringLiteral("isAdmin")).toBool(), false);
    QCOMPARE(first.value(QStringLiteral("accountType")).toInt(), 0);
    QCOMPARE(first.value(QStringLiteral("fullName")).toString(), QStringLiteral("Charlie User"));
    QCOMPARE(second.value(QStringLiteral("user")).toString(), QStringLiteral("alice"));
    QCOMPARE(second.value(QStringLiteral("isSelf")).toBool(), false);
    QCOMPARE(second.value(QStringLiteral("icon")).toString(),
             iconsDir + QStringLiteral("/alice"));
    QCOMPARE(third.value(QStringLiteral("user")).toString(), QStringLiteral("bob"));
    QCOMPARE(third.value(QStringLiteral("isAdmin")).toBool(), true);
    QCOMPARE(third.value(QStringLiteral("accountType")).toInt(), 1);
    QCOMPARE(third.value(QStringLiteral("icon")).toString(),
             bobHome + QStringLiteral("/.face"));

    const QString emptyEtc = temp.filePath(QStringLiteral("etc-empty"));
    QVERIFY(QDir().mkpath(emptyEtc));
    const QVariantMap noAuto = AccountsBridge::detectAutoLogin(emptyEtc);
    QCOMPARE(noAuto.value(QStringLiteral("autoLoginUser")).toString(), QString());
    QCOMPARE(noAuto.value(QStringLiteral("autoLoginSrc")).toString(), QString());

    const QString gdmEtc = temp.filePath(QStringLiteral("etc-gdm"));
    QVERIFY(QDir().mkpath(gdmEtc + QStringLiteral("/gdm")));
    writeFile(gdmEtc + QStringLiteral("/gdm/custom.conf"),
              "[daemon]\nAutomaticLoginEnable=false\nAutomaticLogin=alice\n");
    QCOMPARE(AccountsBridge::detectAutoLogin(gdmEtc)
                 .value(QStringLiteral("autoLoginUser"))
                 .toString(),
             QString());
    writeFile(gdmEtc + QStringLiteral("/gdm/custom.conf"),
              "[daemon]\nAutomaticLoginEnable=true\nAutomaticLogin=alice # comment\n");
    const QVariantMap gdmAuto = AccountsBridge::detectAutoLogin(gdmEtc);
    QCOMPARE(gdmAuto.value(QStringLiteral("autoLoginUser")).toString(), QStringLiteral("alice"));
    QCOMPARE(gdmAuto.value(QStringLiteral("autoLoginSrc")).toString(), QStringLiteral("GDM"));

    const QString sddmEtc = temp.filePath(QStringLiteral("etc-sddm"));
    QVERIFY(QDir().mkpath(sddmEtc + QStringLiteral("/sddm.conf.d")));
    writeFile(sddmEtc + QStringLiteral("/sddm.conf.d/10-autologin.conf"),
              "[Autologin]\nUser=bob\n");
    const QVariantMap sddmAuto = AccountsBridge::detectAutoLogin(sddmEtc);
    QCOMPARE(sddmAuto.value(QStringLiteral("autoLoginUser")).toString(), QStringLiteral("bob"));
    QCOMPARE(sddmAuto.value(QStringLiteral("autoLoginSrc")).toString(), QStringLiteral("SDDM"));

    const QString lightdmEtc = temp.filePath(QStringLiteral("etc-lightdm"));
    QVERIFY(QDir().mkpath(lightdmEtc + QStringLiteral("/lightdm")));
    writeFile(lightdmEtc + QStringLiteral("/lightdm/lightdm.conf"),
              "autologin-user=carol\n");
    const QVariantMap lightdmAuto = AccountsBridge::detectAutoLogin(lightdmEtc);
    QCOMPARE(lightdmAuto.value(QStringLiteral("autoLoginUser")).toString(),
             QStringLiteral("carol"));
    QCOMPARE(lightdmAuto.value(QStringLiteral("autoLoginSrc")).toString(),
             QStringLiteral("LightDM"));

    const QString greetdEtc = temp.filePath(QStringLiteral("etc-greetd"));
    QVERIFY(QDir().mkpath(greetdEtc + QStringLiteral("/greetd")));
    writeFile(greetdEtc + QStringLiteral("/greetd/config.toml"),
              "[initial_session]\nuser = \"dave\"\n");
    const QVariantMap greetdAuto = AccountsBridge::detectAutoLogin(greetdEtc);
    QCOMPARE(greetdAuto.value(QStringLiteral("autoLoginUser")).toString(), QStringLiteral("dave"));
    QCOMPARE(greetdAuto.value(QStringLiteral("autoLoginSrc")).toString(), QStringLiteral("greetd"));

    AccountsBridge bridge;
    const QVariantMap info = bridge.usersInfo();
    QVERIFY(info.contains(QStringLiteral("accountsServiceAvailable")));
    QVERIFY(info.contains(QStringLiteral("self")));
    QVERIFY(info.contains(QStringLiteral("selfUid")));
    QVERIFY(info.contains(QStringLiteral("selfEuid")));
    QVERIFY(info.contains(QStringLiteral("autoLoginUser")));
    QVERIFY(info.contains(QStringLiteral("autoLoginSrc")));
    QVERIFY(info.contains(QStringLiteral("users")));
    QVERIFY(!info.value(QStringLiteral("self")).toString().isEmpty());
    const qint64 selfUid = static_cast<qint64>(::getuid());
    QCOMPARE(info.value(QStringLiteral("selfUid")).toLongLong(), selfUid);
    const QVariantList users = info.value(QStringLiteral("users")).toList();
    if (selfUid >= 1000 && selfUid < 65534) {
        bool foundSelf = false;
        for (const QVariant &entry : users) {
            const QVariantMap u = entry.toMap();
            if (u.value(QStringLiteral("isSelf")).toBool()) {
                foundSelf = true;
                QCOMPARE(u.value(QStringLiteral("user")).toString(),
                         info.value(QStringLiteral("self")).toString());
                break;
            }
        }
        QVERIFY(foundSelf);
    }
}

void TestSystem::networkBridgeHelpersAndReadOnlyQueries()
{
    QCOMPARE(NetworkBridge::prefixToMask(0), QStringLiteral("0.0.0.0"));
    QCOMPARE(NetworkBridge::prefixToMask(8), QStringLiteral("255.0.0.0"));
    QCOMPARE(NetworkBridge::prefixToMask(16), QStringLiteral("255.255.0.0"));
    QCOMPARE(NetworkBridge::prefixToMask(24), QStringLiteral("255.255.255.0"));
    QCOMPARE(NetworkBridge::prefixToMask(32), QStringLiteral("255.255.255.255"));
    QCOMPARE(NetworkBridge::prefixToMask(-1), QString());
    QCOMPARE(NetworkBridge::prefixToMask(33), QString());

    QCOMPARE(NetworkBridge::maskToPrefix(QStringLiteral("0.0.0.0")), 0);
    QCOMPARE(NetworkBridge::maskToPrefix(QStringLiteral("255.0.0.0")), 8);
    QCOMPARE(NetworkBridge::maskToPrefix(QStringLiteral("255.255.0.0")), 16);
    QCOMPARE(NetworkBridge::maskToPrefix(QStringLiteral("255.255.252.0")), 22);
    QCOMPARE(NetworkBridge::maskToPrefix(QStringLiteral("255.255.255.0")), 24);
    QCOMPARE(NetworkBridge::maskToPrefix(QStringLiteral("255.255.255.255")), 32);
    QCOMPARE(NetworkBridge::maskToPrefix(QStringLiteral("255.0.255.0")), 24);
    QCOMPARE(NetworkBridge::maskToPrefix(QStringLiteral("invalid")), 24);
    QCOMPARE(NetworkBridge::maskToPrefix(QStringLiteral("::1")), 24);

    QCOMPARE(NetworkBridge::securityLabel(QString()), QStringLiteral("Open"));
    QCOMPARE(NetworkBridge::securityLabel(QStringLiteral("sae")),
             QStringLiteral("WPA3 Personal"));
    QCOMPARE(NetworkBridge::securityLabel(QStringLiteral("wpa-psk")),
             QStringLiteral("WPA2 Personal"));
    QCOMPARE(NetworkBridge::securityLabel(QStringLiteral("wpa-eap")),
             QStringLiteral("WPA Enterprise"));
    QCOMPARE(NetworkBridge::securityLabel(QStringLiteral("wpa-eap-suite-b-192")),
             QStringLiteral("WPA Enterprise"));
    QCOMPARE(NetworkBridge::securityLabel(QStringLiteral("none")), QStringLiteral("WEP"));
    QCOMPARE(NetworkBridge::securityLabel(QStringLiteral("owe")),
             QStringLiteral("Enhanced Open (OWE)"));

    bool ok = false;
    const quint32 ipNet = NetworkBridge::ipv4ToNetworkOrder(QStringLiteral("192.168.1.42"), &ok);
    QVERIFY(ok);
    QCOMPARE(NetworkBridge::ipv4FromNetworkOrder(ipNet), QStringLiteral("192.168.1.42"));
    const quint32 ipNet2 = NetworkBridge::ipv4ToNetworkOrder(QStringLiteral("10.20.30.40"), &ok);
    QVERIFY(ok);
    QCOMPARE(NetworkBridge::ipv4FromNetworkOrder(ipNet2), QStringLiteral("10.20.30.40"));
    QCOMPARE(NetworkBridge::ipv4FromNetworkOrder(0u), QString());
    QCOMPARE(NetworkBridge::ipv4ToNetworkOrder(QStringLiteral("not-an-ip"), &ok), 0u);
    QVERIFY(!ok);
    QCOMPARE(NetworkBridge::ipv4ToNetworkOrder(QStringLiteral("::1"), &ok), 0u);
    QVERIFY(!ok);

    NetworkBridge bridge;
    const QVariantMap wifi = bridge.wifiState();
    const QStringList wifiKeys = {
        QStringLiteral("available"),        QStringLiteral("enabled"),
        QStringLiteral("hardwareEnabled"),  QStringLiteral("device"),
        QStringLiteral("devicePath"),       QStringLiteral("mac"),
        QStringLiteral("permMac"),          QStringLiteral("autoconnect"),
        QStringLiteral("active"),           QStringLiteral("ssid"),
        QStringLiteral("activeConnection"), QStringLiteral("activeUuid"),
        QStringLiteral("state"),            QStringLiteral("bitrate"),
        QStringLiteral("signal"),
    };
    for (const QString &key : wifiKeys)
        QVERIFY2(wifi.contains(key), qPrintable(key));
    QCOMPARE(wifi.value(QStringLiteral("available")).typeId(), QMetaType::Bool);
    QCOMPARE(wifi.value(QStringLiteral("enabled")).typeId(), QMetaType::Bool);

    const QVariantList services = bridge.services();
    for (const QVariant &entry : services) {
        const QVariantMap m = entry.toMap();
        QVERIFY(m.contains(QStringLiteral("name")));
        QVERIFY(m.contains(QStringLiteral("con")));
        QVERIFY(m.contains(QStringLiteral("uuid")));
        QVERIFY(m.contains(QStringLiteral("type")));
        QVERIFY(m.contains(QStringLiteral("state")));
        QVERIFY(m.contains(QStringLiteral("active")));
        QVERIFY(m.contains(QStringLiteral("autoconnect")));
        QVERIFY(m.contains(QStringLiteral("virtual")));
    }

    const QVariantList vpns = bridge.vpnList();
    for (const QVariant &entry : vpns) {
        const QVariantMap m = entry.toMap();
        QVERIFY(m.contains(QStringLiteral("name")));
        QVERIFY(m.contains(QStringLiteral("uuid")));
        QVERIFY(m.contains(QStringLiteral("type")));
        QVERIFY(m.contains(QStringLiteral("serviceType")));
        QVERIFY(m.contains(QStringLiteral("active")));
        QVERIFY(m.contains(QStringLiteral("autoconnect")));
    }

    BluetoothBridge btBridge;
    const QVariantMap bt = btBridge.btInfo(QStringLiteral("00:00:00:00:00:00"));
    QVERIFY(bt.contains(QStringLiteral("available")));
    QVERIFY(bt.contains(QStringLiteral("found")));
    QCOMPARE(bt.value(QStringLiteral("available")).typeId(), QMetaType::Bool);
    QCOMPARE(bt.value(QStringLiteral("found")).toBool(), false);
}

void TestSystem::securityValidatorsAndRejectionGuards()
{
    // GSettingsBridge write allowlist
    QVERIFY(!GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.gnome.desktop.lockdown"),
                                                QStringLiteral("disable-command-line")));
    QVERIFY(!GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.gnome.desktop.screensaver"),
                                                QStringLiteral("lock-enabled")));
    QVERIFY(!GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.example.arbitrary"),
                                                QStringLiteral("any-key")));
    QVERIFY(!GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.gnome.desktop.interface"),
                                                QStringLiteral("clock-format")));
    QVERIFY(!GSettingsBridge::isAllowedWriteKey(QString(), QStringLiteral("mode")));
    QVERIFY(!GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.gnome.system.proxy"), QString()));

    QVERIFY(GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.gnome.desktop.interface"),
                                               QStringLiteral("color-scheme")));
    QVERIFY(GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.gnome.desktop.interface"),
                                               QStringLiteral("gtk-theme")));
    QVERIFY(GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.gnome.desktop.interface"),
                                               QStringLiteral("icon-theme")));
    QVERIFY(GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.gnome.desktop.interface"),
                                               QStringLiteral("font-name")));
    QVERIFY(GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.gnome.desktop.interface"),
                                               QStringLiteral("overlay-scrolling")));
    QVERIFY(GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.gnome.desktop.a11y.interface"),
                                               QStringLiteral("reduced-motion")));
    QVERIFY(GSettingsBridge::isAllowedWriteKey(QStringLiteral("org.gnome.system.proxy"),
                                               QStringLiteral("mode")));

    GSettingsBridge gs;
    QCOMPARE(gs.set(QStringLiteral("org.gnome.desktop.lockdown"),
                    QStringLiteral("disable-command-line"), true),
             false);

    // SystemInfo PulseAudio sink name validation
    QVERIFY(AudioBridge::isValidPulseSinkName(
        QStringLiteral("alsa_output.pci-0000_00_1f.3.analog-stereo")));
    QVERIFY(!AudioBridge::isValidPulseSinkName(QStringLiteral("foo bar")));
    QVERIFY(!AudioBridge::isValidPulseSinkName(QStringLiteral("foo\"bar")));
    QVERIFY(!AudioBridge::isValidPulseSinkName(QStringLiteral("foo\\bar")));
    QVERIFY(!AudioBridge::isValidPulseSinkName(QStringLiteral("foo\nbar")));
    QVERIFY(!AudioBridge::isValidPulseSinkName(QString()));

    // SystemdBridge validators
    QVERIFY(!SystemdBridge::isValidUnitName(QStringLiteral("/tmp/evil.service")));
    QVERIFY(!SystemdBridge::isValidUnitName(QStringLiteral("../sshd.service")));
    QVERIFY(SystemdBridge::isValidUnitName(QStringLiteral("sshd.service")));
    QVERIFY(SystemdBridge::isValidUnitName(QStringLiteral("pacman-sync.timer")));

    QVERIFY(!SystemdBridge::isAllowedManagedUnit(QStringLiteral("/tmp/evil.service")));
    QVERIFY(!SystemdBridge::isAllowedManagedUnit(QStringLiteral("../sshd.service")));
    QVERIFY(!SystemdBridge::isAllowedManagedUnit(QStringLiteral("systemd-journald.service")));
    QVERIFY(!SystemdBridge::isAllowedManagedUnit(QStringLiteral("dbus.service")));
    QVERIFY(!SystemdBridge::isAllowedManagedUnit(QStringLiteral("polkit.service")));
    QVERIFY(SystemdBridge::isAllowedManagedUnit(QStringLiteral("sshd.service")));
    QVERIFY(SystemdBridge::isAllowedManagedUnit(QStringLiteral("pacman-sync.timer")));

    QVERIFY(SystemdBridge::isValidStaticHostname(QStringLiteral("desktop")));
    QVERIFY(SystemdBridge::isValidStaticHostname(QStringLiteral("my-host-1")));
    QVERIFY(!SystemdBridge::isValidStaticHostname(QStringLiteral("-bad")));
    QVERIFY(!SystemdBridge::isValidStaticHostname(QStringLiteral("bad-")));
    QVERIFY(!SystemdBridge::isValidStaticHostname(QStringLiteral("bad host")));
    QVERIFY(!SystemdBridge::isValidStaticHostname(QString(64, QLatin1Char('a'))));
    QVERIFY(!SystemdBridge::isValidStaticHostname(QString()));

    QVERIFY(SystemdBridge::isValidPrettyHostname(QStringLiteral("My Desktop")));
    QVERIFY(!SystemdBridge::isValidPrettyHostname(QStringLiteral("bad\nhost")));
    QVERIFY(!SystemdBridge::isValidPrettyHostname(QStringLiteral("bad\x07host")));
    QVERIFY(!SystemdBridge::isValidPrettyHostname(QString(65, QLatin1Char('a'))));

    QVERIFY(SystemdBridge::isValidLocale(QStringLiteral("en_US.UTF-8")));
    QVERIFY(SystemdBridge::isValidLocale(QStringLiteral("fr_FR.UTF-8@euro")));
    QVERIFY(!SystemdBridge::isValidLocale(QStringLiteral("en_US\nLC_ALL=C")));
    QVERIFY(!SystemdBridge::isValidLocale(QStringLiteral("en US")));
    QVERIFY(!SystemdBridge::isValidLocale(QString()));

    QVERIFY(!SystemdBridge::isValidTimezoneName(QStringLiteral("../etc/passwd")));
    QVERIFY(!SystemdBridge::isValidTimezoneName(QStringLiteral("/UTC")));
    QVERIFY(!SystemdBridge::isValidTimezoneName(QStringLiteral("Africa/Algiers\n")));
    QVERIFY(!SystemdBridge::isValidTimezoneName(QString()));
    QVERIFY(SystemdBridge::isValidTimezoneName(QStringLiteral("UTC")));
    QVERIFY(SystemdBridge::isValidTimezoneName(QStringLiteral("Etc/UTC")));
    QVERIFY(SystemdBridge::isValidTimezoneName(QStringLiteral("Africa/Algiers")));
    QVERIFY(SystemdBridge::isValidTimezoneName(QStringLiteral("America/Argentina/Buenos_Aires")));

    // AccountsBridge validators
    QVERIFY(AccountsBridge::isValidUsername(QStringLiteral("alice")));
    QVERIFY(AccountsBridge::isValidUsername(QStringLiteral("dev_1")));
    QVERIFY(!AccountsBridge::isValidUsername(QStringLiteral("root")));
    QVERIFY(!AccountsBridge::isValidUsername(QStringLiteral("nobody")));
    QVERIFY(!AccountsBridge::isValidUsername(QStringLiteral("systemd-journal")));
    QVERIFY(!AccountsBridge::isValidUsername(QStringLiteral("Alice")));
    QVERIFY(!AccountsBridge::isValidUsername(QStringLiteral("1bad")));
    QVERIFY(!AccountsBridge::isValidUsername(QString(33, QLatin1Char('a'))));
    QVERIFY(!AccountsBridge::isValidUsername(QString()));

    QVERIFY(AccountsBridge::isValidFullName(QStringLiteral("Jane Doe")));
    QVERIFY(!AccountsBridge::isValidFullName(QStringLiteral("a:b")));
    QVERIFY(!AccountsBridge::isValidFullName(QStringLiteral("a,b")));
    QVERIFY(!AccountsBridge::isValidFullName(QStringLiteral("a=b")));
    QVERIFY(!AccountsBridge::isValidFullName(QStringLiteral("a\nb")));

    QTemporaryDir temp;
    QVERIFY(temp.isValid());
    QString canonical;
    QString iconErr;

    QVERIFY(!AccountsBridge::validateIconPath(QStringLiteral("/etc/passwd"), &canonical, &iconErr));
    QVERIFY(!iconErr.isEmpty());

    if (QFileInfo::exists(QStringLiteral("/etc/hostname"))) {
        const QString hostLink = temp.filePath(QStringLiteral("host-link.png"));
        QVERIFY(QFile::link(QStringLiteral("/etc/hostname"), hostLink));
        QVERIFY(!AccountsBridge::validateIconPath(hostLink, &canonical, &iconErr));
        QVERIFY(!iconErr.isEmpty());
    }

    const QString textFile = temp.filePath(QStringLiteral("not-image.txt"));
    writeFile(textFile, "plain text content\n");
    QVERIFY(!AccountsBridge::validateIconPath(textFile, &canonical, &iconErr));
    QVERIFY(!iconErr.isEmpty());

    const QString emptyFile = temp.filePath(QStringLiteral("empty.png"));
    writeFile(emptyFile, QByteArray());
    QVERIFY(!AccountsBridge::validateIconPath(emptyFile, &canonical, &iconErr));
    QVERIFY(!iconErr.isEmpty());

    const QString faceIcon = temp.filePath(QStringLiteral(".face.icon"));
    writeFile(faceIcon, QByteArray("\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDR", 16));
    QVERIFY(AccountsBridge::validateIconPath(faceIcon, &canonical, &iconErr));
    QCOMPARE(canonical, QFileInfo(faceIcon).canonicalFilePath());
    QVERIFY(iconErr.isEmpty());

    // AccountsBridge write-guard rejections must emit synchronously without D-Bus calls
    AccountsBridge accounts;
    QSignalSpy accountsOpSpy(&accounts, &AccountsBridge::operationFinished);

    accounts.deleteUser(0, false);
    QCOMPARE(accountsOpSpy.count(), 1);
    QCOMPARE(accountsOpSpy.at(0).at(0).toString(), QStringLiteral("deleteUser"));
    QCOMPARE(accountsOpSpy.at(0).at(1).toBool(), false);
    QVERIFY(!accountsOpSpy.at(0).at(2).toString().isEmpty());

    accountsOpSpy.clear();
    accounts.deleteUser(500, false);
    QCOMPARE(accountsOpSpy.count(), 1);
    QCOMPARE(accountsOpSpy.at(0).at(0).toString(), QStringLiteral("deleteUser"));
    QCOMPARE(accountsOpSpy.at(0).at(1).toBool(), false);
    QVERIFY(!accountsOpSpy.at(0).at(2).toString().isEmpty());

    accountsOpSpy.clear();
    accounts.deleteUser(static_cast<qint64>(::getuid()), false);
    QCOMPARE(accountsOpSpy.count(), 1);
    QCOMPARE(accountsOpSpy.at(0).at(0).toString(), QStringLiteral("deleteUser"));
    QCOMPARE(accountsOpSpy.at(0).at(1).toBool(), false);
    QVERIFY(!accountsOpSpy.at(0).at(2).toString().isEmpty());

    accountsOpSpy.clear();
    accounts.createUser(QStringLiteral("root"), QStringLiteral("Root"), true);
    QCOMPARE(accountsOpSpy.count(), 1);
    QCOMPARE(accountsOpSpy.at(0).at(0).toString(), QStringLiteral("createUser"));
    QCOMPARE(accountsOpSpy.at(0).at(1).toBool(), false);
    QVERIFY(!accountsOpSpy.at(0).at(2).toString().isEmpty());

    accountsOpSpy.clear();
    accounts.setIconFile(static_cast<qint64>(::getuid()), QStringLiteral("/etc/passwd"));
    QCOMPARE(accountsOpSpy.count(), 1);
    QCOMPARE(accountsOpSpy.at(0).at(0).toString(), QStringLiteral("setIconFile"));
    QCOMPARE(accountsOpSpy.at(0).at(1).toBool(), false);
    QVERIFY(!accountsOpSpy.at(0).at(2).toString().isEmpty());

    // NetworkBridge validators
    QVERIFY(LerpDBus::isValidMac(QStringLiteral("AA:BB:CC:DD:EE:FF")));
    QVERIFY(!LerpDBus::isValidMac(QStringLiteral("AA:BB")));
    QVERIFY(!LerpDBus::isValidMac(QStringLiteral("ZZ:00:00:00:00:00")));

    QVERIFY(NetworkBridge::isValidIfname(QStringLiteral("eth0")));
    QVERIFY(NetworkBridge::isValidIfname(QStringLiteral("wlan0.10")));
    QVERIFY(!NetworkBridge::isValidIfname(QStringLiteral("../eth0")));
    QVERIFY(!NetworkBridge::isValidIfname(QStringLiteral("a/b")));
    QVERIFY(!NetworkBridge::isValidIfname(QString(16, QLatin1Char('a'))));

    QVERIFY(NetworkBridge::isValidPacUrl(QStringLiteral("https://proxy.example.com/wpad.dat")));
    QVERIFY(!NetworkBridge::isValidPacUrl(QStringLiteral("javascript:alert(1)")));
    QVERIFY(!NetworkBridge::isValidPacUrl(QStringLiteral("file:///etc/passwd")));
    QVERIFY(!NetworkBridge::isValidPacUrl(QStringLiteral("http://a\nb")));
}

void TestSystem::mockDBusWritePathsAndPolkitAuth()
{
    if (!QDBusConnection::sessionBus().isConnected())
        QSKIP("session D-Bus is unavailable");

    qDBusRegisterMetaType<QMap<QString, QVariantMap>>();
    qRegisterMetaType<QMap<QString, QVariantMap>>("QMap<QString,QVariantMap>");
    qRegisterMetaType<QMap<QString, QMap<QString, QVariant>>>("QMap<QString,QMap<QString,QVariant>>");
    qDBusRegisterMetaType<QList<QDBusObjectPath>>();
    qDBusRegisterMetaType<QList<quint32>>();

    const QString pidPrefix =
        QStringLiteral("org.lerp.test.p%1").arg(QCoreApplication::applicationPid());
    const QString timedateSvc = pidPrefix + QStringLiteral(".timedate1");
    const QString hostnameSvc = pidPrefix + QStringLiteral(".hostname1");
    const QString localeSvc = pidPrefix + QStringLiteral(".locale1");
    const QString systemdSvc = pidPrefix + QStringLiteral(".systemd1");
    const QString accountsSvc = pidPrefix + QStringLiteral(".accounts");
    const QString nmSvc = pidPrefix + QStringLiteral(".nm");

    const qint64 testUid = (static_cast<qint64>(::getuid()) == 2001) ? 2002 : 2001;
    const QString userObjPath = QStringLiteral("/org/freedesktop/Accounts/User%1").arg(testUid);
    const QString nmConPath = QStringLiteral("/org/freedesktop/NetworkManager/Settings/1");

    bool dnsOk = false;
    const quint32 initialDns = NetworkBridge::ipv4ToNetworkOrder(QStringLiteral("1.1.1.1"), &dnsOk);
    QVERIFY(dnsOk);
    const QMap<QString, QVariantMap> initialNmSettings = {
        {QStringLiteral("connection"),
         QVariantMap{
             {QStringLiteral("id"), QStringLiteral("TestWifi")},
             {QStringLiteral("uuid"), QStringLiteral("11111111-2222-3333-4444-555555555555")},
             {QStringLiteral("type"), QStringLiteral("802-11-wireless")},
             {QStringLiteral("autoconnect"), true},
             {QStringLiteral("metered"), static_cast<qint32>(0)},
         }},
        {QStringLiteral("802-11-wireless"),
         QVariantMap{
             {QStringLiteral("ssid"), QByteArrayLiteral("TestWifi")},
         }},
        {QStringLiteral("ipv4"),
         QVariantMap{
             {QStringLiteral("method"), QStringLiteral("auto")},
             {QStringLiteral("dns"), QVariant::fromValue(QList<quint32>{initialDns})},
             {QStringLiteral("dns-search"), QStringList{QStringLiteral("example.com")}},
             {QStringLiteral("ignore-auto-dns"), true},
         }},
        {QStringLiteral("ipv6"),
         QVariantMap{
             {QStringLiteral("method"), QStringLiteral("auto")},
         }},
    };

    // Host mocks on a dedicated session-bus connection in a worker thread so every call
    // crosses the real dbus-daemon wire (preserving Polkit interactive-auth header flags
    // and allowing synchronous queries without same-thread deadlock).
    struct MockServerThread : QThread
    {
        QString connName;
        QString timedateSvc;
        QString hostnameSvc;
        QString localeSvc;
        QString systemdSvc;
        QString accountsSvc;
        QString nmSvc;
        QString userObjPath;
        QString nmConPath;
        QMap<QString, QVariantMap> initialNmSettings;

        QMutex readyMutex;
        QWaitCondition readyCond;
        bool initialized = false;
        bool ready = false;

        MockTimedate1 *timedate = nullptr;
        MockHostname1 *hostname = nullptr;
        MockLocale1 *locale = nullptr;
        MockSystemd1 *systemd = nullptr;
        MockAccounts *accounts = nullptr;
        MockAccountsUser *accountsUser = nullptr;
        MockNmSettings *nmSettings = nullptr;
        MockNmConnection *nmCon = nullptr;

        void run() override
        {
            QDBusConnection bus =
                QDBusConnection::connectToBus(QDBusConnection::SessionBus, connName);
            MockTimedate1 mockTimedate;
            MockHostname1 mockHostname;
            MockLocale1 mockLocale;
            MockSystemd1 mockSystemd;
            mockSystemd.busConnectionName = connName;
            MockAccounts mockAccounts;
            mockAccounts.userObjectPath = userObjPath;
            MockAccountsUser mockAccountsUser;
            MockNmSettings mockNmSettings;
            mockNmSettings.connections = {QDBusObjectPath(nmConPath)};
            MockNmConnection mockNmCon;
            mockNmCon.initialSettings = initialNmSettings;

            timedate = &mockTimedate;
            hostname = &mockHostname;
            locale = &mockLocale;
            systemd = &mockSystemd;
            accounts = &mockAccounts;
            accountsUser = &mockAccountsUser;
            nmSettings = &mockNmSettings;
            nmCon = &mockNmCon;

            QStringList regObjects;
            QStringList regServices;
            auto cleanup = qScopeGuard([&]() {
                if (bus.isConnected()) {
                    for (const QString &svc : regServices)
                        bus.unregisterService(svc);
                    for (const QString &path : regObjects)
                        bus.unregisterObject(path);
                }
                timedate = nullptr;
                hostname = nullptr;
                locale = nullptr;
                systemd = nullptr;
                accounts = nullptr;
                accountsUser = nullptr;
                nmSettings = nullptr;
                nmCon = nullptr;
                bus = QDBusConnection(QString());
                QDBusConnection::disconnectFromBus(connName);
            });

            auto regObj = [&](const QString &path, QObject *obj) -> bool {
                if (!bus.registerObject(path, obj, QDBusConnection::ExportAllSlots))
                    return false;
                regObjects.append(path);
                return true;
            };
            auto regSvc = [&](const QString &svc) -> bool {
                if (!bus.registerService(svc))
                    return false;
                regServices.append(svc);
                return true;
            };

            const bool ok = bus.isConnected()
                && regObj(QStringLiteral("/org/freedesktop/timedate1"), &mockTimedate)
                && regObj(QStringLiteral("/org/freedesktop/hostname1"), &mockHostname)
                && regObj(QStringLiteral("/org/freedesktop/locale1"), &mockLocale)
                && regObj(QStringLiteral("/org/freedesktop/systemd1"), &mockSystemd)
                && regObj(QStringLiteral("/org/freedesktop/Accounts"), &mockAccounts)
                && regObj(userObjPath, &mockAccountsUser)
                && regObj(QStringLiteral("/org/freedesktop/NetworkManager/Settings"), &mockNmSettings)
                && regObj(nmConPath, &mockNmCon)
                && regSvc(timedateSvc)
                && regSvc(hostnameSvc)
                && regSvc(localeSvc)
                && regSvc(systemdSvc)
                && regSvc(accountsSvc)
                && regSvc(nmSvc);

            {
                QMutexLocker lock(&readyMutex);
                ready = ok;
                initialized = true;
                readyCond.wakeAll();
            }

            if (ok)
                exec();
        }
    };

    MockServerThread server;
    server.connName =
        QStringLiteral("lerp-mock-dbus-p%1").arg(QCoreApplication::applicationPid());
    server.timedateSvc = timedateSvc;
    server.hostnameSvc = hostnameSvc;
    server.localeSvc = localeSvc;
    server.systemdSvc = systemdSvc;
    server.accountsSvc = accountsSvc;
    server.nmSvc = nmSvc;
    server.userObjPath = userObjPath;
    server.nmConPath = nmConPath;
    server.initialNmSettings = initialNmSettings;

    server.start();
    auto stopServer = qScopeGuard([&]() {
        server.quit();
        server.wait(3000);
    });

    {
        QMutexLocker lock(&server.readyMutex);
        while (!server.initialized)
            server.readyCond.wait(&server.readyMutex, 3000);
    }
    QVERIFY(server.ready);

    auto readOnServer = [&](auto fn) {
        QMetaObject::invokeMethod(server.timedate, std::move(fn), Qt::BlockingQueuedConnection);
    };

    ScopedEnvVar envSystemdBus("LERP_SYSTEMD_BUS", "session");
    ScopedEnvVar envTimedate("LERP_TIMEDATE_SERVICE", timedateSvc.toUtf8());
    ScopedEnvVar envHostname("LERP_HOSTNAME_SERVICE", hostnameSvc.toUtf8());
    ScopedEnvVar envLocale("LERP_LOCALE_SERVICE", localeSvc.toUtf8());
    ScopedEnvVar envSystemd("LERP_SYSTEMD_SERVICE", systemdSvc.toUtf8());
    ScopedEnvVar envZoneinfo("LERP_ZONEINFO_DIR", QByteArray());
    ScopedEnvVar envAccountsBus("LERP_ACCOUNTS_BUS", "session");
    ScopedEnvVar envAccounts("LERP_ACCOUNTS_SERVICE", accountsSvc.toUtf8());
    ScopedEnvVar envNetworkBus("LERP_NETWORK_BUS", "session");
    ScopedEnvVar envNm("LERP_NM_SERVICE", nmSvc.toUtf8());

    // 1. SystemdBridge: timedate1, hostname1, locale1, systemd1
    {
        SystemdBridge sysBridge;
        QSignalSpy opSpy(&sysBridge, &SystemdBridge::operationFinished);

        QStringList expectedZones;
        readOnServer([&]() { expectedZones = server.timedate->timezones; });
        QCOMPARE(sysBridge.listTimezones(), expectedZones);
        int listCalls = 0;
        readOnServer([&]() { listCalls = server.timedate->listCalls; });
        QCOMPARE(listCalls, 1);

        sysBridge.setTimezone(QStringLiteral("Etc/UTC"));
        QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
        QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setTimezone"));
        QCOMPARE(opSpy.at(0).at(1).toBool(), true);
        QCOMPARE(opSpy.at(0).at(2).toString(), QString());
        int tzCalls = 0;
        QString lastTz;
        bool lastTzInteractive = false;
        bool lastTzPolkit = false;
        readOnServer([&]() {
            tzCalls = server.timedate->setTimezoneCalls;
            lastTz = server.timedate->lastTimezone;
            lastTzInteractive = server.timedate->lastTimezoneInteractive;
            lastTzPolkit = server.timedate->lastTimezonePolkit;
        });
        QCOMPARE(tzCalls, 1);
        QCOMPARE(lastTz, QStringLiteral("Etc/UTC"));
        QCOMPARE(lastTzInteractive, true);
        QCOMPARE(lastTzPolkit, true);

        opSpy.clear();
        sysBridge.setNtp(true);
        QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
        QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setNtp"));
        QCOMPARE(opSpy.at(0).at(1).toBool(), true);
        QCOMPARE(opSpy.at(0).at(2).toString(), QString());
        int ntpCalls = 0;
        bool lastNtp = false;
        bool lastNtpInteractive = false;
        bool lastNtpPolkit = false;
        readOnServer([&]() {
            ntpCalls = server.timedate->setNtpCalls;
            lastNtp = server.timedate->lastNtp;
            lastNtpInteractive = server.timedate->lastNtpInteractive;
            lastNtpPolkit = server.timedate->lastNtpPolkit;
        });
        QCOMPARE(ntpCalls, 1);
        QCOMPARE(lastNtp, true);
        QCOMPARE(lastNtpInteractive, true);
        QCOMPARE(lastNtpPolkit, true);

        opSpy.clear();
        sysBridge.setHostname(QStringLiteral("lerp-box"), QStringLiteral("Lerp Workstation"));
        QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
        QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setHostname"));
        QCOMPARE(opSpy.at(0).at(1).toBool(), true);
        QCOMPARE(opSpy.at(0).at(2).toString(), QString());
        int staticCalls = 0;
        QString lastStatic;
        bool lastStaticInteractive = false;
        bool lastStaticPolkit = false;
        int prettyCalls = 0;
        QString lastPretty;
        bool lastPrettyInteractive = false;
        bool lastPrettyPolkit = false;
        readOnServer([&]() {
            staticCalls = server.hostname->setStaticCalls;
            lastStatic = server.hostname->lastStatic;
            lastStaticInteractive = server.hostname->lastStaticInteractive;
            lastStaticPolkit = server.hostname->lastStaticPolkit;
            prettyCalls = server.hostname->setPrettyCalls;
            lastPretty = server.hostname->lastPretty;
            lastPrettyInteractive = server.hostname->lastPrettyInteractive;
            lastPrettyPolkit = server.hostname->lastPrettyPolkit;
        });
        QCOMPARE(staticCalls, 1);
        QCOMPARE(lastStatic, QStringLiteral("lerp-box"));
        QCOMPARE(lastStaticInteractive, true);
        QCOMPARE(lastStaticPolkit, true);
        QCOMPARE(prettyCalls, 1);
        QCOMPARE(lastPretty, QStringLiteral("Lerp Workstation"));
        QCOMPARE(lastPrettyInteractive, true);
        QCOMPARE(lastPrettyPolkit, true);

        opSpy.clear();
        sysBridge.setLocale(QStringLiteral("en_US.UTF-8"));
        QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
        QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setLocale"));
        QCOMPARE(opSpy.at(0).at(1).toBool(), true);
        QCOMPARE(opSpy.at(0).at(2).toString(), QString());
        int localeCalls = 0;
        QStringList lastLocales;
        bool lastLocaleInteractive = false;
        bool lastLocalePolkit = false;
        readOnServer([&]() {
            localeCalls = server.locale->setLocaleCalls;
            lastLocales = server.locale->lastLocales;
            lastLocaleInteractive = server.locale->lastInteractive;
            lastLocalePolkit = server.locale->lastPolkit;
        });
        QCOMPARE(localeCalls, 1);
        QCOMPARE(lastLocales, QStringList{QStringLiteral("LANG=en_US.UTF-8")});
        QCOMPARE(lastLocaleInteractive, true);
        QCOMPARE(lastLocalePolkit, true);

        opSpy.clear();
        sysBridge.setUnitEnabled(QStringLiteral("sshd.service"), true, true);
        QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
        QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setUnitEnabled"));
        QCOMPARE(opSpy.at(0).at(1).toBool(), true);
        QCOMPARE(opSpy.at(0).at(2).toString(), QString());
        QStringList callOrder;
        QStringList enabledFiles;
        bool enableRuntime = true;
        bool enableForce = false;
        QString startedUnit;
        QString startMode;
        QList<bool> polkitFlags;
        readOnServer([&]() {
            callOrder = server.systemd->callOrder;
            enabledFiles = server.systemd->enabledFiles;
            enableRuntime = server.systemd->enableRuntime;
            enableForce = server.systemd->enableForce;
            startedUnit = server.systemd->startedUnit;
            startMode = server.systemd->startMode;
            polkitFlags = server.systemd->polkitFlags;
        });
        QCOMPARE(callOrder,
                 (QStringList{QStringLiteral("EnableUnitFiles"), QStringLiteral("Reload"),
                              QStringLiteral("StartUnit")}));
        QCOMPARE(enabledFiles, QStringList{QStringLiteral("sshd.service")});
        QCOMPARE(enableRuntime, false);
        QCOMPARE(enableForce, true);
        QCOMPARE(startedUnit, QStringLiteral("sshd.service"));
        QCOMPARE(startMode, QStringLiteral("replace"));
        QCOMPARE(polkitFlags, (QList<bool>{true, true, true}));
    }

    // 2. AccountsBridge: Accounts + Accounts.User
    {
        QTemporaryDir iconDir;
        QVERIFY(iconDir.isValid());
        const QString iconPath = iconDir.filePath(QStringLiteral(".face.icon"));
        writeFile(iconPath, QByteArray("\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDR", 16));
        const QString canonicalIcon = QFileInfo(iconPath).canonicalFilePath();

        AccountsBridge accBridge;
        QSignalSpy opSpy(&accBridge, &AccountsBridge::operationFinished);

        accBridge.createUser(QStringLiteral("alice"), QStringLiteral("Alice Smith"), true);
        QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
        QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("createUser"));
        QCOMPARE(opSpy.at(0).at(1).toBool(), true);
        QCOMPARE(opSpy.at(0).at(2).toString(), QString());
        int createCalls = 0;
        QString createdUser;
        QString createdName;
        int createdType = -1;
        bool createPolkit = false;
        QString createSig;
        readOnServer([&]() {
            createCalls = server.accounts->createCalls;
            createdUser = server.accounts->createdUsername;
            createdName = server.accounts->createdFullName;
            createdType = server.accounts->createdAccountType;
            createPolkit = server.accounts->createPolkit;
            createSig = server.accounts->createSignature;
        });
        QCOMPARE(createCalls, 1);
        QCOMPARE(createdUser, QStringLiteral("alice"));
        QCOMPARE(createdName, QStringLiteral("Alice Smith"));
        QCOMPARE(createdType, 1);
        QCOMPARE(createPolkit, true);
        QCOMPARE(createSig, QStringLiteral("ssi"));

        opSpy.clear();
        accBridge.deleteUser(testUid, true);
        QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
        QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("deleteUser"));
        QCOMPARE(opSpy.at(0).at(1).toBool(), true);
        QCOMPARE(opSpy.at(0).at(2).toString(), QString());
        int deleteCalls = 0;
        qint64 deletedUid = -1;
        bool deletedRemove = false;
        bool deletePolkit = false;
        QString deleteSig;
        readOnServer([&]() {
            deleteCalls = server.accounts->deleteCalls;
            deletedUid = server.accounts->deletedUid;
            deletedRemove = server.accounts->deletedRemoveFiles;
            deletePolkit = server.accounts->deletePolkit;
            deleteSig = server.accounts->deleteSignature;
        });
        QCOMPARE(deleteCalls, 1);
        QCOMPARE(deletedUid, testUid);
        QCOMPARE(deletedRemove, true);
        QCOMPARE(deletePolkit, true);
        QCOMPARE(deleteSig, QStringLiteral("xb"));

        opSpy.clear();
        accBridge.setRealName(testUid, QStringLiteral("Bob Jones"));
        QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
        QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setRealName"));
        QCOMPARE(opSpy.at(0).at(1).toBool(), true);
        QCOMPARE(opSpy.at(0).at(2).toString(), QString());
        qint64 foundUid = -1;
        QString findSig;
        int realNameCalls = 0;
        QString lastRealName;
        bool realNamePolkit = false;
        QString realNameSig;
        readOnServer([&]() {
            foundUid = server.accounts->lastFoundUid;
            findSig = server.accounts->findSignature;
            realNameCalls = server.accountsUser->setRealNameCalls;
            lastRealName = server.accountsUser->lastRealName;
            realNamePolkit = server.accountsUser->lastRealNamePolkit;
            realNameSig = server.accountsUser->lastRealNameSignature;
        });
        QCOMPARE(foundUid, testUid);
        QCOMPARE(findSig, QStringLiteral("x"));
        QCOMPARE(realNameCalls, 1);
        QCOMPARE(lastRealName, QStringLiteral("Bob Jones"));
        QCOMPARE(realNamePolkit, true);
        QCOMPARE(realNameSig, QStringLiteral("s"));

        opSpy.clear();
        accBridge.setAccountType(testUid, true);
        QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
        QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setAccountType"));
        QCOMPARE(opSpy.at(0).at(1).toBool(), true);
        QCOMPARE(opSpy.at(0).at(2).toString(), QString());
        int accountTypeCalls = 0;
        int lastAccountType = -1;
        bool accountTypePolkit = false;
        QString accountTypeSig;
        readOnServer([&]() {
            accountTypeCalls = server.accountsUser->setAccountTypeCalls;
            lastAccountType = server.accountsUser->lastAccountType;
            accountTypePolkit = server.accountsUser->lastAccountTypePolkit;
            accountTypeSig = server.accountsUser->lastAccountTypeSignature;
        });
        QCOMPARE(accountTypeCalls, 1);
        QCOMPARE(lastAccountType, 1);
        QCOMPARE(accountTypePolkit, true);
        QCOMPARE(accountTypeSig, QStringLiteral("i"));

        opSpy.clear();
        accBridge.setIconFile(testUid, iconPath);
        QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
        QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("setIconFile"));
        QCOMPARE(opSpy.at(0).at(1).toBool(), true);
        QCOMPARE(opSpy.at(0).at(2).toString(), QString());
        int iconCalls = 0;
        QString lastIconFile;
        bool iconPolkit = false;
        QString iconSig;
        readOnServer([&]() {
            iconCalls = server.accountsUser->setIconFileCalls;
            lastIconFile = server.accountsUser->lastIconFile;
            iconPolkit = server.accountsUser->lastIconFilePolkit;
            iconSig = server.accountsUser->lastIconFileSignature;
        });
        QCOMPARE(iconCalls, 1);
        QCOMPARE(lastIconFile, canonicalIcon);
        QCOMPARE(iconPolkit, true);
        QCOMPARE(iconSig, QStringLiteral("s"));
    }

    // 3. NetworkBridge: Settings.ListConnections, Connection.GetSettings, Connection.Update2
    {
        NetworkBridge netBridge;
        QSignalSpy opSpy(&netBridge, &NetworkBridge::operationFinished);

        netBridge.applyWifiDetails(
            QStringLiteral("TestWifi"),
            QVariantMap{
                {QStringLiteral("lowDataMode"), true},
                {QStringLiteral("ipv4Method"), QStringLiteral("disabled")},
            });
        QTRY_COMPARE_WITH_TIMEOUT(opSpy.count(), 1, 2000);
        QCOMPARE(opSpy.at(0).at(0).toString(), QStringLiteral("applyWifiDetails"));
        QVERIFY2(opSpy.at(0).at(1).toBool(), qPrintable(opSpy.at(0).at(2).toString()));
        QCOMPARE(opSpy.at(0).at(2).toString(), QString());

        int update2Calls = 0;
        bool update2Polkit = false;
        QMap<QString, QVariantMap> updatedSettings;
        readOnServer([&]() {
            update2Calls = server.nmCon->update2Calls;
            update2Polkit = server.nmCon->lastPolkit;
            updatedSettings = server.nmCon->updatedSettings;
        });

        QCOMPARE(update2Calls, 1);
        QCOMPARE(update2Polkit, true);

        const QVariantMap updatedCon = updatedSettings.value(QStringLiteral("connection"));
        QVERIFY(updatedCon.contains(QStringLiteral("metered")));
        QCOMPARE(updatedCon.value(QStringLiteral("metered")).typeId(), QMetaType::Int);
        QCOMPARE(updatedCon.value(QStringLiteral("metered")).toInt(), 1);

        const QVariantMap updatedIpv4 = updatedSettings.value(QStringLiteral("ipv4"));
        QCOMPARE(updatedIpv4.value(QStringLiteral("method")).toString(),
                 QStringLiteral("disabled"));
        QVERIFY(!updatedIpv4.contains(QStringLiteral("dns")));
        QVERIFY(!updatedIpv4.contains(QStringLiteral("dns-data")));
        QVERIFY(!updatedIpv4.contains(QStringLiteral("dns-search")));
        QVERIFY(!updatedIpv4.contains(QStringLiteral("ignore-auto-dns")));
    }
}

void TestSystem::updatesBridgeHelpersAndNativeProbes()
{
    // parsePacmanConfRepos: comments, [options] skipped, repos extracted and deduped
    const QString conf = QStringLiteral(
        "# Global configuration\n"
        "# [commented-out]\n"
        "[options]\n"
        "HoldPkg = pacman glibc\n"
        "Architecture = auto\n"
        "\n"
        "[Options]\n"
        "Color\n"
        "\n"
        "  [core]  \n"
        "Include = /etc/pacman.d/mirrorlist\n"
        "\n"
        "[extra] # standard extra repo\n"
        "Include = /etc/pacman.d/mirrorlist\n"
        "\n"
        "[cachyos]\n"
        "Include = /etc/pacman.d/cachyos-mirrorlist\n"
        "\n"
        "# Duplicate and malformed entries\n"
        "[extra]\n"
        "[core] # duplicate\n"
        "[]\n"
        "[bad] trailing\n");

    const QStringList repos = UpdatesBridge::parsePacmanConfRepos(conf);
    QCOMPARE(repos, QStringList({QStringLiteral("core"),
                                 QStringLiteral("extra"),
                                 QStringLiteral("cachyos")}));
    QVERIFY(UpdatesBridge::parsePacmanConfRepos(QString()).isEmpty());

    UpdatesBridge bridge;

    // osAndKernel() returns non-empty os and kernel
    const QVariantMap osKernel = bridge.osAndKernel();
    QVERIFY(osKernel.contains(QStringLiteral("os")));
    QVERIFY(osKernel.contains(QStringLiteral("kernel")));
    QVERIFY(!osKernel.value(QStringLiteral("os")).toString().trimmed().isEmpty());
    QVERIFY(!osKernel.value(QStringLiteral("kernel")).toString().trimmed().isEmpty());

    // systemdAutoTimer() returns valid map with bool systemdOk, string autoUnit, bool autoEnabled
    const QVariantMap timer = bridge.systemdAutoTimer();
    QVERIFY(timer.contains(QStringLiteral("systemdOk")));
    QVERIFY(timer.contains(QStringLiteral("autoUnit")));
    QVERIFY(timer.contains(QStringLiteral("autoEnabled")));
    QCOMPARE(timer.value(QStringLiteral("systemdOk")).typeId(), QMetaType::Bool);
    QCOMPARE(timer.value(QStringLiteral("autoUnit")).typeId(), QMetaType::QString);
    QCOMPARE(timer.value(QStringLiteral("autoEnabled")).typeId(), QMetaType::Bool);
    if (!timer.value(QStringLiteral("systemdOk")).toBool()) {
        QCOMPARE(timer.value(QStringLiteral("autoEnabled")).toBool(), false);
        QVERIFY(timer.value(QStringLiteral("autoUnit")).toString().isEmpty());
    }

    // parseLedgerChannel & parseLedgerVersion
    QCOMPARE(UpdatesBridge::parseLedgerChannel(
                 QByteArrayLiteral("{\"version\":\"nightly-20260417-abc1234\",\"channel\":\"nightly\"}")),
             QStringLiteral("nightly"));
    QCOMPARE(UpdatesBridge::parseLedgerVersion(
                 QByteArrayLiteral("{\"version\":\" nightly-20260417-abc1234\\n\",\"channel\":\"nightly\"}")),
             QStringLiteral("nightly-20260417-abc1234"));
    QCOMPARE(UpdatesBridge::parseLedgerChannel(
                 QByteArrayLiteral("{\"version\":\"1.2.3\",\"channel\":\"stable\"}")),
             QStringLiteral("stable"));
    QCOMPARE(UpdatesBridge::parseLedgerVersion(
                 QByteArrayLiteral("{\"version\":\"1.2.3\",\"channel\":\"stable\"}")),
             QStringLiteral("1.2.3"));
    QCOMPARE(UpdatesBridge::parseLedgerChannel(
                 QByteArrayLiteral("{\"version\":\"1.0.0\"}")),
             QStringLiteral("stable"));
    QCOMPARE(UpdatesBridge::parseLedgerChannel(
                 QByteArrayLiteral("{\"manifest_url\":\"https://github.com/thelerp/lerp/releases/download/nightly/release-manifest.json\"}")),
             QStringLiteral("nightly"));
    QCOMPARE(UpdatesBridge::parseLedgerChannel(QByteArrayLiteral("not-json")),
             QStringLiteral("stable"));
    QCOMPARE(UpdatesBridge::parseLedgerVersion(QByteArrayLiteral("not-json")),
             QString());

    // classifyLerpInstall: lerp-up (stable & nightly, wins precedence over native/git)
    {
        UpdatesBridge::LerpInstallProbe p;
        p.hasLedger = true;
        p.ledgerChannel = QStringLiteral("nightly");
        p.ledgerVersion = QStringLiteral("nightly-20260417-abc1234");
        p.lerpUpPath = QStringLiteral("/usr/local/bin/lerp-up");
        p.hasNativeInstall = true;
        p.pacmanPackage = QStringLiteral("lerp");
        p.lerpUpdatePath = QStringLiteral("/opt/mock-user/bin/lerp-update");

        const QVariantMap res = UpdatesBridge::classifyLerpInstall(p);
        QCOMPARE(res.value(QStringLiteral("lerpInstallMode")).toString(), QStringLiteral("lerp-up"));
        QCOMPARE(res.value(QStringLiteral("lerpMode")).toString(), QStringLiteral("release"));
        QCOMPARE(res.value(QStringLiteral("lerpChannel")).toString(), QStringLiteral("nightly"));
        QCOMPARE(res.value(QStringLiteral("lerpCanSwitchChannel")).toBool(), true);
        QCOMPARE(res.value(QStringLiteral("lerpUpdateCommand")).toString(), QStringLiteral("lerp-up update"));
        QCOMPARE(res.value(QStringLiteral("lerpAvailable")).toBool(), true);
        QCOMPARE(res.value(QStringLiteral("lerpVersion")).toString(), QStringLiteral("nightly-20260417-abc1234"));
    }

    // classifyLerpInstall: native-pacman stable & nightly & no AUR helper
    {
        UpdatesBridge::LerpInstallProbe p;
        p.hasNativeInstall = true;
        p.nativeVersion = QStringLiteral("0.2.0");
        p.pacmanPackage = QStringLiteral("lerp");
        p.preferredAurHelper = QStringLiteral("paru");
        const QVariantMap res = UpdatesBridge::classifyLerpInstall(p);
        QCOMPARE(res.value(QStringLiteral("lerpInstallMode")).toString(), QStringLiteral("native-pacman"));
        QCOMPARE(res.value(QStringLiteral("lerpMode")).toString(), QStringLiteral("native-pacman"));
        QCOMPARE(res.value(QStringLiteral("lerpChannel")).toString(), QStringLiteral("stable"));
        QCOMPARE(res.value(QStringLiteral("lerpCanSwitchChannel")).toBool(), false);
        QCOMPARE(res.value(QStringLiteral("lerpUpdateCommand")).toString(), QStringLiteral("paru -Syu lerp"));
        QCOMPARE(res.value(QStringLiteral("lerpAvailable")).toBool(), true);
        QCOMPARE(res.value(QStringLiteral("lerpVersion")).toString(), QStringLiteral("0.2.0"));

        p.pacmanPackage = QStringLiteral("lerp-git");
        p.preferredAurHelper = QStringLiteral("yay");
        const QVariantMap nightlyRes = UpdatesBridge::classifyLerpInstall(p);
        QCOMPARE(nightlyRes.value(QStringLiteral("lerpChannel")).toString(), QStringLiteral("nightly"));
        QCOMPARE(nightlyRes.value(QStringLiteral("lerpUpdateCommand")).toString(), QStringLiteral("yay -Syu lerp-git"));

        p.preferredAurHelper.clear();
        const QVariantMap bareRes = UpdatesBridge::classifyLerpInstall(p);
        QCOMPARE(bareRes.value(QStringLiteral("lerpUpdateCommand")).toString(), QStringLiteral("sudo pacman -Syu"));
    }

    // classifyLerpInstall: native-dnf stable & nightly
    {
        UpdatesBridge::LerpInstallProbe p;
        p.hasNativeInstall = true;
        p.nativeVersion = QStringLiteral("0.2.0");
        p.rpmRelease = QStringLiteral("0.2.0-1.fc42");
        const QVariantMap stableRes = UpdatesBridge::classifyLerpInstall(p);
        QCOMPARE(stableRes.value(QStringLiteral("lerpInstallMode")).toString(), QStringLiteral("native-dnf"));
        QCOMPARE(stableRes.value(QStringLiteral("lerpMode")).toString(), QStringLiteral("native-dnf"));
        QCOMPARE(stableRes.value(QStringLiteral("lerpChannel")).toString(), QStringLiteral("stable"));
        QCOMPARE(stableRes.value(QStringLiteral("lerpCanSwitchChannel")).toBool(), false);
        QCOMPARE(stableRes.value(QStringLiteral("lerpUpdateCommand")).toString(), QStringLiteral("sudo dnf upgrade lerp"));
        QCOMPARE(stableRes.value(QStringLiteral("lerpAvailable")).toBool(), true);

        p.rpmRelease = QStringLiteral("0.2.0~nightly.20260417-1.fc42");
        const QVariantMap nightlyRes = UpdatesBridge::classifyLerpInstall(p);
        QCOMPARE(nightlyRes.value(QStringLiteral("lerpChannel")).toString(), QStringLiteral("nightly"));

        p.isSuse = true;
        const QVariantMap suseRes = UpdatesBridge::classifyLerpInstall(p);
        QCOMPARE(suseRes.value(QStringLiteral("lerpInstallMode")).toString(), QStringLiteral("native-zypper"));
        QCOMPARE(suseRes.value(QStringLiteral("lerpMode")).toString(), QStringLiteral("native-zypper"));
        QCOMPARE(suseRes.value(QStringLiteral("lerpChannel")).toString(), QStringLiteral("nightly"));
        QCOMPARE(suseRes.value(QStringLiteral("lerpUpdateCommand")).toString(), QStringLiteral("sudo zypper dup"));
    }

    // classifyLerpInstall: native-apt
    {
        UpdatesBridge::LerpInstallProbe p;
        p.hasNativeInstall = true;
        p.nativeVersion = QStringLiteral("0.1.0-1");
        p.debVersion = QStringLiteral("0.1.0-1");
        const QVariantMap debRes = UpdatesBridge::classifyLerpInstall(p);
        QCOMPARE(debRes.value(QStringLiteral("lerpInstallMode")).toString(), QStringLiteral("native-apt"));
        QCOMPARE(debRes.value(QStringLiteral("lerpMode")).toString(), QStringLiteral("native-apt"));
        QCOMPARE(debRes.value(QStringLiteral("lerpChannel")).toString(), QStringLiteral("stable"));
        QCOMPARE(debRes.value(QStringLiteral("lerpUpdateCommand")).toString(), QStringLiteral("sudo apt update && sudo apt upgrade"));

        p.debVersion = QStringLiteral("0.1.0~nightly-1");
        const QVariantMap debNightlyRes = UpdatesBridge::classifyLerpInstall(p);
        QCOMPARE(debNightlyRes.value(QStringLiteral("lerpChannel")).toString(), QStringLiteral("nightly"));
    }

    // classifyLerpInstall: nix, git-checkout & none
    {
        UpdatesBridge::LerpInstallProbe nixProbe;
        nixProbe.isNix = true;
        const QVariantMap nixRes = UpdatesBridge::classifyLerpInstall(nixProbe);
        QCOMPARE(nixRes.value(QStringLiteral("lerpInstallMode")).toString(), QStringLiteral("nix"));
        QCOMPARE(nixRes.value(QStringLiteral("lerpMode")).toString(), QStringLiteral("nix"));
        QCOMPARE(nixRes.value(QStringLiteral("lerpUpdateCommand")).toString(), QStringLiteral("nix flake update"));
        QCOMPARE(nixRes.value(QStringLiteral("lerpAvailable")).toBool(), true);
    }
    {
        UpdatesBridge::LerpInstallProbe p;
        p.lerpUpdatePath = QStringLiteral("/opt/mock-user/bin/lerp-update");
        const QVariantMap gitRes = UpdatesBridge::classifyLerpInstall(p);
        QCOMPARE(gitRes.value(QStringLiteral("lerpInstallMode")).toString(), QStringLiteral("git-checkout"));
        QCOMPARE(gitRes.value(QStringLiteral("lerpMode")).toString(), QStringLiteral("checkout"));
        QCOMPARE(gitRes.value(QStringLiteral("lerpChannel")).toString(), QString());
        QCOMPARE(gitRes.value(QStringLiteral("lerpCanSwitchChannel")).toBool(), false);
        QCOMPARE(gitRes.value(QStringLiteral("lerpUpdateCommand")).toString(), QStringLiteral("lerp update"));
        QCOMPARE(gitRes.value(QStringLiteral("lerpAvailable")).toBool(), true);

        const QVariantMap noneRes = UpdatesBridge::classifyLerpInstall(UpdatesBridge::LerpInstallProbe{});
        QCOMPARE(noneRes.value(QStringLiteral("lerpInstallMode")).toString(), QStringLiteral("none"));
        QCOMPARE(noneRes.value(QStringLiteral("lerpMode")).toString(), QStringLiteral("none"));
        QCOMPARE(noneRes.value(QStringLiteral("lerpAvailable")).toBool(), false);
    }

    // live lerpStatus() always includes the extended schema keys with expected types
    const QVariantMap liveLerp = bridge.lerpStatus();
    QVERIFY(liveLerp.contains(QStringLiteral("lerpInstallMode")));
    QVERIFY(liveLerp.contains(QStringLiteral("lerpChannel")));
    QVERIFY(liveLerp.contains(QStringLiteral("lerpCanSwitchChannel")));
    QVERIFY(liveLerp.contains(QStringLiteral("lerpUpdateCommand")));
    QCOMPARE(liveLerp.value(QStringLiteral("lerpInstallMode")).typeId(), QMetaType::QString);
    QCOMPARE(liveLerp.value(QStringLiteral("lerpChannel")).typeId(), QMetaType::QString);
    QCOMPARE(liveLerp.value(QStringLiteral("lerpCanSwitchChannel")).typeId(), QMetaType::Bool);
    QCOMPARE(liveLerp.value(QStringLiteral("lerpUpdateCommand")).typeId(), QMetaType::QString);
}

void TestSystem::shortcutsBridgePersistenceAndHyprSocket()
{
    QTemporaryDir cfgDir;
    QVERIFY(cfgDir.isValid());
    QTemporaryDir sockDir;
    QVERIFY(sockDir.isValid());
    const QString sockPath = sockDir.filePath(QStringLiteral("shortcuts-hypr.sock"));

    MockA11yHyprServer server;
    server.path = sockPath;
    server.start();
    auto stopServer = qScopeGuard([&]() {
        server.quit();
        server.wait(3000);
    });

    {
        QMutexLocker lock(&server.readyMutex);
        while (!server.initialized)
            server.readyCond.wait(&server.readyMutex, 3000);
    }
    QVERIFY(server.ready);

    ScopedEnvVar envCfg("XDG_CONFIG_HOME", cfgDir.path().toUtf8());
    ScopedEnvVar envSock("LERP_HYPR_SOCKET", sockPath.toUtf8());

    ShortcutsBridge bridge;
    QSignalSpy changedSpy(&bridge, &ShortcutsBridge::shortcutsChanged);
    QSignalSpy errorSpy(&bridge, &ShortcutsBridge::errorOccurred);

    auto findById = [](const QVariantList &items, const QString &id) -> QVariantMap {
        for (const QVariant &v : items) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("id")).toString() == id)
                return m;
        }
        return {};
    };

    auto takeServerCmds = [&server]() -> QStringList {
        QMutexLocker lock(&server.mutex);
        QStringList out = server.receivedCommands;
        server.receivedCommands.clear();
        return out;
    };

    // Initial list returns 33 builtins
    const QVariantList initial = bridge.list();
    QCOMPARE(initial.size(), 33);
    const QVariantMap initialWinClose = findById(initial, QStringLiteral("win.close"));
    QVERIFY(!initialWinClose.isEmpty());
    QCOMPARE(initialWinClose.value(QStringLiteral("chord")).toString(),
             QStringLiteral("SUPER + W"));
    QCOMPARE(initialWinClose.value(QStringLiteral("defaultChord")).toString(),
             QStringLiteral("SUPER + W"));
    QCOMPARE(initialWinClose.value(QStringLiteral("enabled")).toBool(), true);
    QCOMPARE(initialWinClose.value(QStringLiteral("modified")).toBool(), false);
    QCOMPARE(initialWinClose.value(QStringLiteral("custom")).toBool(), false);

    // setShortcut("win.close", "SUPER + X", true)
    const QVariantList afterSet =
        bridge.setShortcut(QStringLiteral("win.close"), QStringLiteral("SUPER + X"), true);
    QCOMPARE(changedSpy.count(), 1);
    QCOMPARE(errorSpy.count(), 0);
    QCOMPARE(afterSet.size(), 33);

    const QVariantMap updatedWinClose = findById(afterSet, QStringLiteral("win.close"));
    QCOMPARE(updatedWinClose.value(QStringLiteral("modified")).toBool(), true);
    QCOMPARE(updatedWinClose.value(QStringLiteral("chord")).toString(),
             QStringLiteral("SUPER + X"));
    QCOMPARE(updatedWinClose.value(QStringLiteral("enabled")).toBool(), true);

    // Verify persisted shortcuts.json (0600) and shortcuts.lua (0644)
    const QString jsonPath = cfgDir.filePath(QStringLiteral("lerp/shortcuts.json"));
    const QString luaPath = cfgDir.filePath(QStringLiteral("lerp/shortcuts.lua"));
    QVERIFY(QFileInfo::exists(jsonPath));
    QVERIFY(QFileInfo::exists(luaPath));

    struct stat jsonSt{};
    QCOMPARE(::stat(QFile::encodeName(jsonPath).constData(), &jsonSt), 0);
    QCOMPARE(static_cast<unsigned int>(jsonSt.st_mode & 0777u), 0600u);

    struct stat luaSt{};
    QCOMPARE(::stat(QFile::encodeName(luaPath).constData(), &luaSt), 0);
    QCOMPARE(static_cast<unsigned int>(luaSt.st_mode & 0777u), 0644u);

    const QJsonDocument persistedDoc =
        QJsonDocument::fromJson(readTextFile(jsonPath).toUtf8());
    QVERIFY(persistedDoc.isObject());
    QCOMPARE(persistedDoc.object()
                 .value(QStringLiteral("overrides"))
                 .toObject()
                 .value(QStringLiteral("win.close"))
                 .toObject()
                 .value(QStringLiteral("chord"))
                 .toString(),
             QStringLiteral("SUPER + X"));

    const QString luaText = readTextFile(luaPath);
    QVERIFY(luaText.contains(QStringLiteral("pcall(hl.unbind, \"SUPER + W\")")));
    QVERIFY(luaText.contains(QStringLiteral("hl.bind(\"SUPER + X\", hl.dsp.window.close())")));

    // Verify Hyprland socket received eval rebind command
    const QStringList setCmds = takeServerCmds();
    QCOMPARE(setCmds.size(), 1);
    QVERIFY(setCmds.at(0).startsWith(QStringLiteral("eval ")));
    QVERIFY(setCmds.at(0).contains(QStringLiteral("pcall(hl.unbind, \"SUPER + W\")")));
    QVERIFY(setCmds.at(0).contains(QStringLiteral("hl.bind(\"SUPER + X\", hl.dsp.window.close())")));

    // addCustom("My App", "SUPER + K", "kitty")
    const QVariantList afterAdd =
        bridge.addCustom(QStringLiteral("My App"), QStringLiteral("SUPER + K"),
                         QStringLiteral("kitty"));
    QCOMPARE(changedSpy.count(), 2);
    QCOMPARE(errorSpy.count(), 0);
    QCOMPARE(afterAdd.size(), 34);

    QVariantMap customItem;
    for (const QVariant &v : afterAdd) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("custom")).toBool()
            && m.value(QStringLiteral("title")).toString() == QLatin1String("My App")) {
            customItem = m;
            break;
        }
    }
    QVERIFY(!customItem.isEmpty());
    const QString customId = customItem.value(QStringLiteral("id")).toString();
    QVERIFY(customId.startsWith(QStringLiteral("custom.")));
    QCOMPARE(customItem.value(QStringLiteral("chord")).toString(), QStringLiteral("SUPER + K"));
    QCOMPARE(customItem.value(QStringLiteral("command")).toString(), QStringLiteral("kitty"));
    QCOMPARE(customItem.value(QStringLiteral("enabled")).toBool(), true);

    const QStringList addCmds = takeServerCmds();
    QCOMPARE(addCmds.size(), 1);
    QVERIFY(addCmds.at(0).startsWith(QStringLiteral("eval ")));
    QVERIFY(addCmds.at(0).contains(
        QStringLiteral("hl.bind(\"SUPER + K\", hl.dsp.exec_cmd(\"kitty\"))")));
    QVERIFY(readTextFile(luaPath).contains(
        QStringLiteral("hl.bind(\"SUPER + K\", hl.dsp.exec_cmd(\"kitty\"))")));

    // removeCustom(id) removes and unbinds it
    const QVariantList afterRemove = bridge.removeCustom(customId);
    QCOMPARE(changedSpy.count(), 3);
    QCOMPARE(errorSpy.count(), 0);
    QCOMPARE(afterRemove.size(), 33);
    QVERIFY(findById(afterRemove, customId).isEmpty());

    const QStringList removeCmds = takeServerCmds();
    QCOMPARE(removeCmds.size(), 1);
    QCOMPARE(removeCmds.at(0), QStringLiteral("eval pcall(hl.unbind, \"SUPER + K\")"));
    QVERIFY(!readTextFile(luaPath).contains(QStringLiteral("hl.dsp.exec_cmd(\"kitty\")")));

    // Add a custom shortcut that must survive restoreDefaults()
    const QVariantList withKeptCustom =
        bridge.addCustom(QStringLiteral("Kept App"), QStringLiteral("SUPER + M"),
                         QStringLiteral("alacritty"));
    QCOMPARE(withKeptCustom.size(), 34);
    QCOMPARE(changedSpy.count(), 4);
    QString keptCustomId;
    for (const QVariant &v : withKeptCustom) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("custom")).toBool()) {
            keptCustomId = m.value(QStringLiteral("id")).toString();
            break;
        }
    }
    QVERIFY(!keptCustomId.isEmpty());
    takeServerCmds();

    // restoreDefaults() clears builtin overrides, keeps remaining custom shortcuts, rebinds defaults
    const QVariantList afterRestore = bridge.restoreDefaults();
    QCOMPARE(changedSpy.count(), 5);
    QCOMPARE(errorSpy.count(), 0);
    QCOMPARE(afterRestore.size(), 34);

    const QVariantMap restoredWinClose = findById(afterRestore, QStringLiteral("win.close"));
    QCOMPARE(restoredWinClose.value(QStringLiteral("modified")).toBool(), false);
    QCOMPARE(restoredWinClose.value(QStringLiteral("chord")).toString(),
             QStringLiteral("SUPER + W"));
    QCOMPARE(restoredWinClose.value(QStringLiteral("enabled")).toBool(), true);
    QVERIFY(!findById(afterRestore, keptCustomId).isEmpty());

    const QStringList restoreCmds = takeServerCmds();
    QCOMPARE(restoreCmds.size(), 1);
    QVERIFY(restoreCmds.at(0).startsWith(QStringLiteral("eval ")));
    QVERIFY(restoreCmds.at(0).contains(QStringLiteral("pcall(hl.unbind, \"SUPER + X\")")));
    QVERIFY(restoreCmds.at(0).contains(
        QStringLiteral("hl.bind(\"SUPER + W\", hl.dsp.window.close())")));

    const QJsonDocument restoredDoc =
        QJsonDocument::fromJson(readTextFile(jsonPath).toUtf8());
    QVERIFY(restoredDoc.object().value(QStringLiteral("overrides")).toObject().isEmpty());
    QCOMPARE(restoredDoc.object().value(QStringLiteral("custom")).toArray().size(), 1);

    // Control-char input is rejected with errorOccurred and does not emit shortcutsChanged
    const int changesBeforeBad = changedSpy.count();
    bridge.setShortcut(QStringLiteral("win.close"), QStringLiteral("SUPER + \nX"), true);
    QCOMPARE(errorSpy.count(), 1);
    QCOMPARE(changedSpy.count(), changesBeforeBad);

    bridge.setShortcut(QStringLiteral("win.close\t"), QStringLiteral("SUPER + X"), true);
    QCOMPARE(errorSpy.count(), 2);
    QCOMPARE(changedSpy.count(), changesBeforeBad);

    bridge.addCustom(QStringLiteral("Bad\nTitle"), QStringLiteral("SUPER + Z"),
                     QStringLiteral("kitty"));
    QCOMPARE(errorSpy.count(), 3);
    QCOMPARE(changedSpy.count(), changesBeforeBad);

    bridge.addCustom(QStringLiteral("Good Title"), QStringLiteral("SUPER + Z"),
                     QStringLiteral("kitty\x01"));
    QCOMPARE(errorSpy.count(), 4);
    QCOMPARE(changedSpy.count(), changesBeforeBad);

    bridge.removeCustom(QStringLiteral("custom.1\n"));
    QCOMPARE(errorSpy.count(), 5);
    QCOMPARE(changedSpy.count(), changesBeforeBad);
    QVERIFY(takeServerCmds().isEmpty());
}

QTEST_MAIN(TestSystem)
#include "tst_system_platform.moc"
