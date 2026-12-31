#pragma once

#include "AsyncTask.h"

#include <QByteArray>
#include <QDBusMessage>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

// SecurityBridge: native D-Bus and POSIX bridge for desktop portal
// permissions, LUKS encryption detection, UEFI Secure Boot state and fprintd
// fingerprint management.
// LERP_SECURITY_BUS=session routes system-bus queries to the session bus for tests.
// LERP_PERMISSION_STORE_SERVICE overrides the privacy-store service name for tests.
// LERP_EFIVARS_ROOT, LERP_PAM_DIR, and LERP_ETC_ROOT override filesystem paths for tests.
class SecurityBridge : public QObject
{
    Q_OBJECT

public:
    explicit SecurityBridge(QObject *parent = nullptr);
    ~SecurityBridge() override;

    void subscribe();

    // Privacy & security facts
    QVariantMap privacyInfo() const;
    void refreshPrivacy();
    void revokePortalPermission(const QString &table,
                                            const QString &permId,
                                            const QString &appId);

    // Password, PAM, and fingerprint reader state
    QVariantMap fingerprintInfo() const;
    void refreshFingerprint();
    void enrollFingerprint(const QString &user = QString(),
                           const QString &finger = QStringLiteral("right-index-finger"));
    void cancelFingerprintEnroll();
    void deleteFingerprints(const QString &user = QString());

    void cancelPending();

    // Pure parsing and scanning helpers exposed for unit tests.
    static QString parseSecureBootBytes(const QByteArray &data);
    static bool scanPamForFprintd(const QString &pamDir = QStringLiteral("/etc/pam.d"));
    static QString mapPortalCategory(const QString &table, const QString &permId);

signals:
    void privacyChanged();
    void privacyReady(const QVariantMap &info);
    void fingerprintChanged();
    void fingerprintReady(const QVariantMap &info);
    void fingerprintEnrollProgress(const QString &stage, bool done);
    void operationFinished(const QString &op, bool ok, const QString &error);

private slots:
    void onPermissionStoreChanged(const QDBusMessage &msg);
    void onFprintEnrollStatus(const QString &result, bool done);

private:
    void ensureEventsSubscribed();
    void withFirstFprintDevice(const QString &op,
                               std::function<void(const QString &devicePath)> onDevice);
    void finishFingerprintEnroll(bool ok, const QString &error, bool emitResult);

    lerp::core::async::Runner m_async{this};
    bool m_eventsSubscribed = false;
    QString m_enrollDevicePath;
    bool m_enrollClaimed = false;
    bool m_enrollStarted = false;
    quint64 m_enrollGen = 0;
};
