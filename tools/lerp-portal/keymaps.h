#pragma once

#include <QString>

namespace PortalKeymaps {

struct ParsedTrigger {
    QString xdg;
    QString hypr;
    QString display;
};

ParsedTrigger parseTrigger(const QString &raw);
QString safeGlobalKey(const QString &appId, const QString &shortcutId);
QString luaQuote(const QString &s);

QString keysymMod(int keysym);
QString keysymName(int keysym);
QString asciiPunctKeysym(int keysym);

QString evdevMod(int keycode);
QString evdevKey(int keycode);

} // namespace PortalKeymaps
