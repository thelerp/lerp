#pragma once

#include "AsyncTask.h"

#include <QByteArray>
#include <QDBusMessage>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>

// LerpSystem.SecurityBridge: native D-Bus and POSIX bridge for desktop portal
// permissions, LUKS encryption detection, UEFI Secure Boot state and fprintd
// fingerprint management.
// LERP_SECURITY_BUS=session routes system-bus queries to the session bus for tests.
// LERP_PERMISSION_STORE_SERVICE overrides the privacy-store service name for tests.
// LERP_EFIVARS_ROOT, LERP_PAM_DIR, and LERP_ETC_ROOT override filesystem paths for tests.
class SecurityBridge : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit SecurityBridge(QObject *parent = nullptr);
    ~SecurityBridge() override;

    Q_INVOKABLE void subscribe();

    // Privacy & security facts
    Q_INVOKABLE QVariantMap privacyInfo() const;
    Q_INVOKABLE void refreshPrivacy();
    Q_INVOKABLE void revokePortalPermission(const QString &table,
                                            const QString &permId,
                                            const QString &appId);

    // Password, PAM, and fingerprint reader state
    Q_INVOKABLE QVariantMap fingerprintInfo() const;
    Q_INVOKABLE void refreshFingerprint();
    Q_INVOKABLE void deleteFingerprints(const QString &user = QString());

    Q_INVOKABLE void cancelPending();

    // Pure parsing and scanning helpers exposed for unit tests.
    static QString parseSecureBootBytes(const QByteArray &data);
    static bool scanPamForFprintd(const QString &pamDir = QStringLiteral("/etc/pam.d"));
    static QString mapPortalCategory(const QString &table, const QString &permId);

signals:
    void privacyChanged();
    void privacyReady(const QVariantMap &info);
    void fingerprintChanged();
    void fingerprintReady(const QVariantMap &info);
    void operationFinished(const QString &op, bool ok, const QString &error);

private slots:
    void onPermissionStoreChanged(const QDBusMessage &msg);

private:
    void ensureEventsSubscribed();

    LerpAsync::Runner m_async{this};
    bool m_eventsSubscribed = false;
};
