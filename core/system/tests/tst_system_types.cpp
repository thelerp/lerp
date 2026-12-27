#include "PowerBridge.h"
#include "SystemTypes.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace lerp::core;

namespace {

bool writeTextFile(const QString &path, const QString &text)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return file.write(text.toUtf8()) >= 0;
}

} // namespace

class SystemTypesTest : public QObject
{
    Q_OBJECT

private slots:
    void testDefaultsOnEmptyMaps()
    {
        const AudioStateInfo audio = AudioStateInfo::fromVariantMap({});
        QCOMPARE(audio.available, false);
        QCOMPARE(audio.balance, 0.0);
        QVERIFY(audio.outputs.isEmpty());
        QVERIFY(audio.inputs.isEmpty());
        QVERIFY(audio.sounds.isEmpty());

        const WifiStateInfo wifi = WifiStateInfo::fromVariantMap({});
        QCOMPARE(wifi.available, false);
        QCOMPARE(wifi.enabled, false);
        QCOMPARE(wifi.autoconnect, true);
        QCOMPARE(wifi.signal, 0);

        const WifiAccessPointInfo ap = WifiAccessPointInfo::fromVariantMap({});
        QCOMPARE(ap.signal, 0);
        QCOMPARE(ap.secure, false);
        QCOMPARE(ap.active, false);

        const NetworkServiceInfo svc = NetworkServiceInfo::fromVariantMap({});
        QCOMPARE(svc.metric, -1LL);
        QCOMPARE(svc.autoconnect, true);
        QCOMPARE(svc.isVirtual, false);

        const BluetoothDeviceInfo bt = BluetoothDeviceInfo::fromVariantMap({});
        QCOMPARE(bt.available, false);
        QCOMPARE(bt.found, false);
        QCOMPARE(bt.battery, -1);
        QCOMPARE(bt.hasRssi, false);

        const BatteryInfo bat = BatteryInfo::fromVariantMap({});
        QCOMPARE(bat.present, false);
        QCOMPARE(bat.health, -1);
        QCOMPARE(bat.limit, -1);
        QCOMPARE(bat.chargeStartThreshold, -1);
        QCOMPARE(bat.chargeEndThreshold, -1);

        const PowerProfileInfo prof = PowerProfileInfo::fromVariantMap({});
        QCOMPARE(prof.available, false);
        QVERIFY(prof.profiles.isEmpty());
    }

    void testAudioRoundTripAndEquality()
    {
        QVariantMap raw{
            {QStringLiteral("pulseAvailable"), true},
            {QStringLiteral("player"), QStringLiteral("pw-play")},
            {QStringLiteral("sinkName"), QStringLiteral("alsa_output.pci")},
            {QStringLiteral("sinkDescription"), QStringLiteral("Built-in Audio")},
            {QStringLiteral("volume"), 0.75},
            {QStringLiteral("muted"), false},
            {QStringLiteral("balance"), -0.25},
            {QStringLiteral("leftVolume"), 0.8},
            {QStringLiteral("rightVolume"), 0.6},
            {QStringLiteral("sourceName"), QStringLiteral("alsa_input.pci")},
            {QStringLiteral("sourceDescription"), QStringLiteral("Internal Mic")},
            {QStringLiteral("sourceVolume"), 0.5},
            {QStringLiteral("sourceMuted"), true},
            {QStringLiteral("outputs"), QVariantList{
                QVariantMap{
                    {QStringLiteral("name"), QStringLiteral("alsa_output.pci")},
                    {QStringLiteral("description"), QStringLiteral("Built-in Audio")},
                    {QStringLiteral("displayName"), QStringLiteral("Speakers")},
                    {QStringLiteral("icon"), QStringLiteral("audio-speakers")},
                    {QStringLiteral("isDefault"), true},
                    {QStringLiteral("muted"), false},
                    {QStringLiteral("volume"), 0.75},
                    {QStringLiteral("isSource"), false},
                },
            }},
            {QStringLiteral("sounds"), QVariantList{
                QVariantMap{
                    {QStringLiteral("label"), QStringLiteral("Bell")},
                    {QStringLiteral("path"), QStringLiteral("/usr/share/sounds/bell.oga")},
                },
            }},
        };

        const AudioStateInfo a = AudioStateInfo::fromVariantMap(raw);
        const AudioStateInfo b = AudioStateInfo::fromVariantMap(raw);
        QCOMPARE(a, b);
        QCOMPARE(a.available, true);
        QCOMPARE(a.player, QStringLiteral("pw-play"));
        QCOMPARE(a.balance, -0.25);
        QCOMPARE(a.outputs.size(), 1);
        QCOMPARE(a.outputs.at(0).displayName, QStringLiteral("Speakers"));
        QCOMPARE(a.outputs.at(0).isDefault, true);
        QCOMPARE(a.sounds.size(), 1);
        QCOMPARE(a.sounds.at(0).label, QStringLiteral("Bell"));

        AudioStateInfo c = a;
        c.muted = true;
        QVERIFY(a != c);

        const QVector<AudioStreamInfo> streams = AudioStreamInfo::fromVariantList(QVariantList{
            QVariantMap{
                {QStringLiteral("index"), 42U},
                {QStringLiteral("name"), QStringLiteral("Playback")},
                {QStringLiteral("appName"), QStringLiteral("Firefox")},
                {QStringLiteral("iconName"), QStringLiteral("firefox")},
                {QStringLiteral("volume"), 0.85},
                {QStringLiteral("muted"), false},
                {QStringLiteral("isInput"), false},
            },
            QVariantMap{
                {QStringLiteral("index"), 77U},
                {QStringLiteral("name"), QStringLiteral("Mic Capture")},
                {QStringLiteral("appName"), QStringLiteral("OBS")},
                {QStringLiteral("iconName"), QStringLiteral("obs")},
                {QStringLiteral("volume"), 1.0},
                {QStringLiteral("muted"), true},
                {QStringLiteral("isInput"), true},
            },
        });
        QCOMPARE(streams.size(), 2);
        QCOMPARE(streams.at(0).index, 42U);
        QCOMPARE(streams.at(0).appName, QStringLiteral("Firefox"));
        QCOMPARE(streams.at(0).volume, 0.85);
        QCOMPARE(streams.at(0).isInput, false);
        QCOMPARE(streams.at(1).index, 77U);
        QCOMPARE(streams.at(1).muted, true);
        QCOMPARE(streams.at(1).isInput, true);
        AudioStreamInfo sCopy = streams.at(0);
        QCOMPARE(sCopy, streams.at(0));
        sCopy.muted = true;
        QVERIFY(sCopy != streams.at(0));
    }

    void testNetworkAndBluetoothRoundTrip()
    {
        const WifiStateInfo wifi = WifiStateInfo::fromVariantMap(QVariantMap{
            {QStringLiteral("available"), true},
            {QStringLiteral("enabled"), true},
            {QStringLiteral("hardwareEnabled"), true},
            {QStringLiteral("device"), QStringLiteral("wlan0")},
            {QStringLiteral("active"), true},
            {QStringLiteral("ssid"), QStringLiteral("Office")},
            {QStringLiteral("signal"), 82},
            {QStringLiteral("bitrate"), 866000},
            {QStringLiteral("state"), 100},
        });
        QCOMPARE(wifi.available, true);
        QCOMPARE(wifi.device, QStringLiteral("wlan0"));
        QCOMPARE(wifi.ssid, QStringLiteral("Office"));
        QCOMPARE(wifi.signal, 82);

        const QVector<WifiAccessPointInfo> aps = WifiAccessPointInfo::fromVariantList(QVariantList{
            QVariantMap{
                {QStringLiteral("ssid"), QStringLiteral("Office")},
                {QStringLiteral("signal"), 82},
                {QStringLiteral("security"), QStringLiteral("WPA3 Personal")},
                {QStringLiteral("secure"), true},
                {QStringLiteral("active"), true},
                {QStringLiteral("known"), true},
                {QStringLiteral("frequency"), 5180},
                {QStringLiteral("bssid"), QStringLiteral("AA:BB:CC:DD:EE:FF")},
            },
        });
        QCOMPARE(aps.size(), 1);
        QCOMPARE(aps.at(0).ssid, QStringLiteral("Office"));
        QCOMPARE(aps.at(0).secure, true);
        QCOMPARE(aps.at(0).frequency, 5180);

        const QVector<NetworkServiceInfo> svcs = NetworkServiceInfo::fromVariantList(QVariantList{
            QVariantMap{
                {QStringLiteral("name"), QStringLiteral("Wired")},
                {QStringLiteral("uuid"), QStringLiteral("1111-2222")},
                {QStringLiteral("type"), QStringLiteral("802-3-ethernet")},
                {QStringLiteral("device"), QStringLiteral("eth0")},
                {QStringLiteral("state"), QStringLiteral("activated")},
                {QStringLiteral("active"), true},
                {QStringLiteral("ip"), QStringLiteral("10.0.0.5")},
                {QStringLiteral("metric"), 100},
                {QStringLiteral("priority"), 5},
                {QStringLiteral("autoconnect"), true},
                {QStringLiteral("virtual"), false},
            },
        });
        QCOMPARE(svcs.size(), 1);
        QCOMPARE(svcs.at(0).name, QStringLiteral("Wired"));
        QCOMPARE(svcs.at(0).metric, 100LL);
        QCOMPARE(svcs.at(0).isVirtual, false);

        const BluetoothDeviceInfo bt = BluetoothDeviceInfo::fromVariantMap(QVariantMap{
            {QStringLiteral("available"), true},
            {QStringLiteral("found"), true},
            {QStringLiteral("mac"), QStringLiteral("AA:BB:CC:11:22:33")},
            {QStringLiteral("name"), QStringLiteral("Headphones")},
            {QStringLiteral("alias"), QStringLiteral("My Headphones")},
            {QStringLiteral("paired"), true},
            {QStringLiteral("trusted"), true},
            {QStringLiteral("connected"), true},
            {QStringLiteral("icon"), QStringLiteral("audio-headphones")},
            {QStringLiteral("battery"), 90},
            {QStringLiteral("rssi"), -48},
            {QStringLiteral("hasRssi"), true},
        });
        QCOMPARE(bt.found, true);
        QCOMPARE(bt.battery, 90);
        QCOMPARE(bt.hasRssi, true);
        QCOMPARE(bt.rssi, -48);
    }

    void testPowerBridgeBatteryStateSyntheticSysfs()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());

        const QString root = temp.path();
        const QString acDir = root + QStringLiteral("/AC");
        const QString batDir = root + QStringLiteral("/BAT0");
        QVERIFY(QDir().mkpath(acDir));
        QVERIFY(QDir().mkpath(batDir));

        QVERIFY(writeTextFile(acDir + QStringLiteral("/type"), QStringLiteral("Mains\n")));
        QVERIFY(writeTextFile(acDir + QStringLiteral("/online"), QStringLiteral("1\n")));

        QVERIFY(writeTextFile(batDir + QStringLiteral("/type"), QStringLiteral("Battery\n")));
        QVERIFY(writeTextFile(batDir + QStringLiteral("/present"), QStringLiteral("1\n")));
        QVERIFY(writeTextFile(batDir + QStringLiteral("/capacity"), QStringLiteral("78\n")));
        QVERIFY(writeTextFile(batDir + QStringLiteral("/status"), QStringLiteral("Charging\n")));
        QVERIFY(writeTextFile(batDir + QStringLiteral("/technology"), QStringLiteral("Li-ion\n")));
        QVERIFY(writeTextFile(batDir + QStringLiteral("/cycle_count"), QStringLiteral("42\n")));
        QVERIFY(writeTextFile(batDir + QStringLiteral("/energy_full"), QStringLiteral("45000000\n")));
        QVERIFY(writeTextFile(batDir + QStringLiteral("/energy_full_design"), QStringLiteral("50000000\n")));
        QVERIFY(writeTextFile(batDir + QStringLiteral("/charge_control_end_threshold"), QStringLiteral("80\n")));

        qputenv("LERP_POWER_SUPPLY_ROOT", root.toUtf8());
        qputenv("LERP_POWER_BUS", "session");

        PowerBridge bridge;
        const BatteryInfo info = bridge.batteryState();

        qunsetenv("LERP_POWER_SUPPLY_ROOT");
        qunsetenv("LERP_POWER_BUS");

        QCOMPARE(info.present, true);
        QCOMPARE(info.ac, true);
        QCOMPARE(info.name, QStringLiteral("BAT0"));
        QCOMPARE(info.percent, 78);
        QCOMPARE(info.status, QStringLiteral("Charging"));
        QCOMPARE(info.technology, QStringLiteral("Li-ion"));
        QCOMPARE(info.cycles, QStringLiteral("42"));
        QCOMPARE(info.health, 90);
        QCOMPARE(info.limit, 80);
        QCOMPARE(info.limitPath, batDir + QStringLiteral("/charge_control_end_threshold"));
    }

    void testPowerProfileInfo()
    {
        const PowerProfileInfo prof = PowerProfileInfo::fromVariantMap(QVariantMap{
            {QStringLiteral("available"), true},
            {QStringLiteral("activeProfile"), QStringLiteral("balanced")},
            {QStringLiteral("profiles"), QStringList{
                QStringLiteral("power-saver"),
                QStringLiteral("balanced"),
                QStringLiteral("performance"),
            }},
        });
        QCOMPARE(prof.available, true);
        QCOMPARE(prof.activeProfile, QStringLiteral("balanced"));
        QCOMPARE(prof.profiles.size(), 3);
    }
};

QTEST_MAIN(SystemTypesTest)
#include "tst_system_types.moc"
