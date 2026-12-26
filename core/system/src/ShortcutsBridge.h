#pragma once

#include "AsyncTask.h"

#include <QObject>
#include <QString>
#include <QVariantList>

// ShortcutsBridge: native keyboard shortcut manager backed by
// $XDG_CONFIG_HOME/lerp/shortcuts.json, generated shortcuts.lua, and direct
// Hyprland IPC (.socket.sock).
class ShortcutsBridge : public QObject
{
    Q_OBJECT

public:
    explicit ShortcutsBridge(QObject *parent = nullptr);
    ~ShortcutsBridge() override = default;

    QVariantList list() const;
    void refreshList();
    QVariantList setShortcut(const QString &id, const QString &chord, bool enabled);
    QVariantList addCustom(const QString &title, const QString &chord,
                                       const QString &command);
    QVariantList removeCustom(const QString &id);
    QVariantList restoreDefaults();
    void cancelPending();

signals:
    void listReady(const QVariantList &shortcuts);
    void shortcutsChanged();
    void errorOccurred(const QString &message);

private:
    lerp::core::async::Runner m_async{this};
};
