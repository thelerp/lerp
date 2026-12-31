#pragma once

#include "AsyncTask.h"

#include <QDBusObjectPath>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

// AccountsBridge: native D-Bus bridge for org.freedesktop.Accounts
// with /etc/passwd and /etc/group fallback and display-manager auto-login
// detection. All privileged mutations run asynchronously with interactive
// Polkit authorization enabled.
class AccountsBridge : public QObject
{
    Q_OBJECT

public:
    explicit AccountsBridge(QObject *parent = nullptr);

    void subscribe();
    QVariantMap usersInfo();
    void refreshUsers();
    void cancelPending();

    void createUser(const QString &username, const QString &fullName, bool isAdmin);
    void deleteUser(qint64 uid, bool removeFiles);
    void setRealName(qint64 uid, const QString &fullName);
    void setAccountType(qint64 uid, bool isAdmin);
    void setIconFile(qint64 uid, const QString &iconPath);
    void setLanguage(qint64 uid, const QString &language);
    void setPassword(qint64 uid, const QString &password, const QString &hint = QString());

    // Pure parsing and validation helpers exposed for unit tests.
    static bool isValidUsername(const QString &username);
    static bool isValidFullName(const QString &fullName);
    static bool isValidLanguage(const QString &language);
    static bool validateIconPath(const QString &iconPath,
                                 QString *canonicalOut = nullptr,
                                 QString *errorOut = nullptr);
    static QSet<QString> readAdminUsersFromGroupFile(
        const QString &groupFile = QStringLiteral("/etc/group"));
    static QVariantList parsePasswdUsers(
        const QString &passwdFile, const QSet<QString> &adminUsers,
        qint64 selfUid, const QString &selfUser,
        const QString &iconsDir = QStringLiteral("/var/lib/AccountsService/icons"));
    static QVariantMap detectAutoLogin(const QString &etcRoot = QStringLiteral("/etc"));

signals:
    void usersChanged();
    void usersReady(const QVariantMap &info);
    void operationFinished(const QString &op, bool ok, const QString &error);

private slots:
    void onUserAdded(const QDBusObjectPath &path);
    void onUserDeleted(const QDBusObjectPath &path);
    void onUserChanged();

private:
    void ensureSubscribed();
    void sendInteractiveCall(const QString &path, const QString &interface,
                             const QString &method, const QVariantList &args,
                             const QString &op);
    void withUserPath(qint64 uid, const QString &op,
                      const std::function<void(const QString &userPath)> &callback);

    bool m_subscribed = false;
    lerp::core::async::Runner m_async{this};
};
