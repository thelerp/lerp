#include "keymaps.h"

#include <QCryptographicHash>
#include <QHash>
#include <QMap>
#include <QRegularExpression>
#include <QStringList>

namespace PortalKeymaps {

namespace {

struct Triple {
    const char *xdg;
    const char *hypr;
    const char *disp;
};

const QHash<QString, Triple> &modMap()
{
    static const QHash<QString, Triple> kMap = {
        {QStringLiteral("ctrl"), {"CTRL", "CTRL", "Ctrl"}},
        {QStringLiteral("control"), {"CTRL", "CTRL", "Ctrl"}},
        {QStringLiteral("primary"), {"CTRL", "CTRL", "Ctrl"}},
        {QStringLiteral("alt"), {"ALT", "ALT", "Alt"}},
        {QStringLiteral("mod1"), {"ALT", "ALT", "Alt"}},
        {QStringLiteral("shift"), {"SHIFT", "SHIFT", "Shift"}},
        {QStringLiteral("logo"), {"LOGO", "SUPER", "Super"}},
        {QStringLiteral("super"), {"LOGO", "SUPER", "Super"}},
        {QStringLiteral("meta"), {"LOGO", "SUPER", "Super"}},
        {QStringLiteral("mod4"), {"LOGO", "SUPER", "Super"}},
    };
    return kMap;
}

const QHash<QString, Triple> &keyAliases()
{
    static const QHash<QString, Triple> kMap = {
        {QStringLiteral("return"), {"Return", "Return", "Return"}},
        {QStringLiteral("enter"), {"Return", "Return", "Return"}},
        {QStringLiteral("space"), {"space", "space", "Space"}},
        {QStringLiteral("tab"), {"Tab", "Tab", "Tab"}},
        {QStringLiteral("backspace"), {"BackSpace", "BackSpace", "Backspace"}},
        {QStringLiteral("escape"), {"Escape", "Escape", "Esc"}},
        {QStringLiteral("esc"), {"Escape", "Escape", "Esc"}},
        {QStringLiteral("delete"), {"Delete", "Delete", "Delete"}},
        {QStringLiteral("del"), {"Delete", "Delete", "Delete"}},
        {QStringLiteral("insert"), {"Insert", "Insert", "Insert"}},
        {QStringLiteral("home"), {"Home", "Home", "Home"}},
        {QStringLiteral("end"), {"End", "End", "End"}},
        {QStringLiteral("page_up"), {"Page_Up", "Prior", "Page Up"}},
        {QStringLiteral("prior"), {"Page_Up", "Prior", "Page Up"}},
        {QStringLiteral("pageup"), {"Page_Up", "Prior", "Page Up"}},
        {QStringLiteral("page_down"), {"Page_Down", "Next", "Page Down"}},
        {QStringLiteral("next"), {"Page_Down", "Next", "Page Down"}},
        {QStringLiteral("pagedown"), {"Page_Down", "Next", "Page Down"}},
        {QStringLiteral("up"), {"Up", "Up", "Up"}},
        {QStringLiteral("down"), {"Down", "Down", "Down"}},
        {QStringLiteral("left"), {"Left", "Left", "Left"}},
        {QStringLiteral("right"), {"Right", "Right", "Right"}},
        {QStringLiteral("comma"), {"comma", "comma", ","}},
        {QStringLiteral("period"), {"period", "period", "."}},
        {QStringLiteral("slash"), {"slash", "slash", "/"}},
        {QStringLiteral("backslash"), {"backslash", "backslash", "\\"}},
        {QStringLiteral("minus"), {"minus", "minus", "-"}},
        {QStringLiteral("equal"), {"equal", "equal", "="}},
        {QStringLiteral("grave"), {"grave", "grave", "`"}},
        {QStringLiteral("bracketleft"), {"bracketleft", "bracketleft", "["}},
        {QStringLiteral("bracketright"), {"bracketright", "bracketright", "]"}},
        {QStringLiteral("semicolon"), {"semicolon", "semicolon", ";"}},
        {QStringLiteral("apostrophe"), {"apostrophe", "apostrophe", "'"}},
        {QStringLiteral("print"), {"Print", "Print", "Print"}},
        {QStringLiteral("pause"), {"Pause", "Pause", "Pause"}},
        {QStringLiteral("scroll_lock"), {"Scroll_Lock", "Scroll_Lock", "Scroll Lock"}},
    };
    return kMap;
}

} // namespace

ParsedTrigger parseTrigger(const QString &raw)
{
    const QString text = raw.trimmed();
    if (text.isEmpty())
        return {};

    QStringList tokens;
    if (text.contains(QLatin1Char('<')) && text.contains(QLatin1Char('>'))) {
        static const QRegularExpression kAngleRe(QStringLiteral("<([^>]+)>"));
        auto it = kAngleRe.globalMatch(text);
        while (it.hasNext())
            tokens.append(it.next().captured(1));
        QString rest = text;
        rest.remove(kAngleRe);
        rest = rest.trimmed();
        if (!rest.isEmpty())
            tokens.append(rest);
    } else {
        for (const QString &part : text.split(QLatin1Char('+'))) {
            const QString t = part.trimmed();
            if (!t.isEmpty())
                tokens.append(t);
        }
    }
    if (tokens.isEmpty())
        return {};

    QMap<QString, Triple> modsSeen;
    QString keyTok;
    const auto &mods = modMap();
    for (const QString &tok : tokens) {
        const auto it = mods.constFind(tok.toLower());
        if (it != mods.constEnd()) {
            modsSeen.insert(QString::fromLatin1(it->xdg), *it);
        } else {
            keyTok = tok;
        }
    }
    if (keyTok.isEmpty())
        return {};

    QString xdgK, hyprK, dispK;
    const QString low = keyTok.toLower();
    const auto &aliases = keyAliases();
    const auto aliasIt = aliases.constFind(low);
    static const QRegularExpression kFnRe(QStringLiteral("^f([1-9]|1[0-9]|2[0-4])$"));
    static const QRegularExpression kIdentRe(QStringLiteral("^[A-Za-z0-9_]+$"));

    if (aliasIt != aliases.constEnd()) {
        xdgK = QString::fromLatin1(aliasIt->xdg);
        hyprK = QString::fromLatin1(aliasIt->hypr);
        dispK = QString::fromLatin1(aliasIt->disp);
    } else if (kFnRe.match(low).hasMatch()) {
        xdgK = hyprK = dispK = low.toUpper();
    } else if (keyTok.size() == 1 && keyTok.at(0).isLetterOrNumber()) {
        xdgK = hyprK = keyTok.toLower();
        dispK = keyTok.toUpper();
    } else if (kIdentRe.match(keyTok).hasMatch()) {
        xdgK = hyprK = dispK = keyTok;
    } else {
        return {};
    }

    static const char *const kOrder[] = {"CTRL", "ALT", "SHIFT", "LOGO"};
    QStringList xdgParts, hyprParts, dispParts;
    for (const char *m : kOrder) {
        const auto it = modsSeen.constFind(QString::fromLatin1(m));
        if (it != modsSeen.constEnd()) {
            xdgParts.append(QString::fromLatin1(it->xdg));
            hyprParts.append(QString::fromLatin1(it->hypr));
            dispParts.append(QString::fromLatin1(it->disp));
        }
    }
    xdgParts.append(xdgK);
    hyprParts.append(hyprK);
    dispParts.append(dispK);

    return {
        xdgParts.join(QLatin1Char('+')),
        hyprParts.join(QStringLiteral(" + ")),
        dispParts.join(QLatin1Char('+')),
    };
}

QString safeGlobalKey(const QString &appId, const QString &shortcutId)
{
    const QString raw = appId + QLatin1Char(':') + shortcutId;
    static const QRegularExpression kNonSlug(QStringLiteral("[^A-Za-z0-9_-]+"));
    QString slug = raw;
    slug.replace(kNonSlug, QStringLiteral("_"));
    while (slug.startsWith(QLatin1Char('_')))
        slug.remove(0, 1);
    while (slug.endsWith(QLatin1Char('_')))
        slug.chop(1);
    if (slug.size() > 40)
        slug.truncate(40);
    if (slug.isEmpty())
        slug = QStringLiteral("shortcut");

    const QByteArray digest = QCryptographicHash::hash(raw.toUtf8(), QCryptographicHash::Sha1).toHex();
    return slug + QLatin1Char('_') + QString::fromLatin1(digest.left(8));
}

QString luaQuote(const QString &s)
{
    QString out;
    out.reserve(s.size() + 4);
    out.append(QLatin1Char('"'));
    for (const QChar c : s) {
        const ushort u = c.unicode();
        if (u == 0 || u == '\n' || u == '\r')
            continue;
        if (u == '\\')
            out.append(QStringLiteral("\\\\"));
        else if (u == '"')
            out.append(QStringLiteral("\\\""));
        else
            out.append(c);
    }
    out.append(QLatin1Char('"'));
    return out;
}

QString keysymMod(int keysym)
{
    switch (keysym) {
    case 0xFFE1:
    case 0xFFE2:
        return QStringLiteral("shift");
    case 0xFFE3:
    case 0xFFE4:
        return QStringLiteral("ctrl");
    case 0xFFE9:
    case 0xFFEA:
        return QStringLiteral("alt");
    case 0xFFEB:
    case 0xFFEC:
        return QStringLiteral("logo");
    default:
        return {};
    }
}

QString keysymName(int keysym)
{
    if (keysym >= 0xFFBE && keysym < 0xFFBE + 12)
        return QStringLiteral("F%1").arg(keysym - 0xFFBE + 1);
    switch (keysym) {
    case 0xFF08: return QStringLiteral("BackSpace");
    case 0xFF09: return QStringLiteral("Tab");
    case 0xFE20: return QStringLiteral("ISO_Left_Tab");
    case 0xFF0D: return QStringLiteral("Return");
    case 0xFF1B: return QStringLiteral("Escape");
    case 0xFF50: return QStringLiteral("Home");
    case 0xFF51: return QStringLiteral("Left");
    case 0xFF52: return QStringLiteral("Up");
    case 0xFF53: return QStringLiteral("Right");
    case 0xFF54: return QStringLiteral("Down");
    case 0xFF55: return QStringLiteral("Page_Up");
    case 0xFF56: return QStringLiteral("Page_Down");
    case 0xFF57: return QStringLiteral("End");
    case 0xFF63: return QStringLiteral("Insert");
    case 0xFFFF: return QStringLiteral("Delete");
    case 0xFF8D: return QStringLiteral("KP_Enter");
    case 0x0020: return QStringLiteral("space");
    default: return {};
    }
}

QString asciiPunctKeysym(int keysym)
{
    switch (keysym) {
    case 0x21: return QStringLiteral("exclam");
    case 0x22: return QStringLiteral("quotedbl");
    case 0x23: return QStringLiteral("numbersign");
    case 0x24: return QStringLiteral("dollar");
    case 0x25: return QStringLiteral("percent");
    case 0x26: return QStringLiteral("ampersand");
    case 0x27: return QStringLiteral("apostrophe");
    case 0x28: return QStringLiteral("parenleft");
    case 0x29: return QStringLiteral("parenright");
    case 0x2A: return QStringLiteral("asterisk");
    case 0x2B: return QStringLiteral("plus");
    case 0x2C: return QStringLiteral("comma");
    case 0x2D: return QStringLiteral("minus");
    case 0x2E: return QStringLiteral("period");
    case 0x2F: return QStringLiteral("slash");
    case 0x3A: return QStringLiteral("colon");
    case 0x3B: return QStringLiteral("semicolon");
    case 0x3C: return QStringLiteral("less");
    case 0x3D: return QStringLiteral("equal");
    case 0x3E: return QStringLiteral("greater");
    case 0x3F: return QStringLiteral("question");
    case 0x40: return QStringLiteral("at");
    case 0x5B: return QStringLiteral("bracketleft");
    case 0x5C: return QStringLiteral("backslash");
    case 0x5D: return QStringLiteral("bracketright");
    case 0x5E: return QStringLiteral("asciicircum");
    case 0x5F: return QStringLiteral("underscore");
    case 0x60: return QStringLiteral("grave");
    case 0x7B: return QStringLiteral("braceleft");
    case 0x7C: return QStringLiteral("bar");
    case 0x7D: return QStringLiteral("braceright");
    case 0x7E: return QStringLiteral("asciitilde");
    default: return {};
    }
}

QString evdevMod(int keycode)
{
    switch (keycode) {
    case 29:
    case 97:
        return QStringLiteral("ctrl");
    case 42:
    case 54:
        return QStringLiteral("shift");
    case 56:
    case 100:
        return QStringLiteral("alt");
    case 125:
    case 126:
        return QStringLiteral("logo");
    default:
        return {};
    }
}

QString evdevKey(int keycode)
{
    switch (keycode) {
    case 1: return QStringLiteral("Escape");
    case 2: return QStringLiteral("1");
    case 3: return QStringLiteral("2");
    case 4: return QStringLiteral("3");
    case 5: return QStringLiteral("4");
    case 6: return QStringLiteral("5");
    case 7: return QStringLiteral("6");
    case 8: return QStringLiteral("7");
    case 9: return QStringLiteral("8");
    case 10: return QStringLiteral("9");
    case 11: return QStringLiteral("0");
    case 12: return QStringLiteral("minus");
    case 13: return QStringLiteral("equal");
    case 14: return QStringLiteral("BackSpace");
    case 15: return QStringLiteral("Tab");
    case 16: return QStringLiteral("q");
    case 17: return QStringLiteral("w");
    case 18: return QStringLiteral("e");
    case 19: return QStringLiteral("r");
    case 20: return QStringLiteral("t");
    case 21: return QStringLiteral("y");
    case 22: return QStringLiteral("u");
    case 23: return QStringLiteral("i");
    case 24: return QStringLiteral("o");
    case 25: return QStringLiteral("p");
    case 26: return QStringLiteral("bracketleft");
    case 27: return QStringLiteral("bracketright");
    case 28: return QStringLiteral("Return");
    case 30: return QStringLiteral("a");
    case 31: return QStringLiteral("s");
    case 32: return QStringLiteral("d");
    case 33: return QStringLiteral("f");
    case 34: return QStringLiteral("g");
    case 35: return QStringLiteral("h");
    case 36: return QStringLiteral("j");
    case 37: return QStringLiteral("k");
    case 38: return QStringLiteral("l");
    case 39: return QStringLiteral("semicolon");
    case 40: return QStringLiteral("apostrophe");
    case 41: return QStringLiteral("grave");
    case 43: return QStringLiteral("backslash");
    case 44: return QStringLiteral("z");
    case 45: return QStringLiteral("x");
    case 46: return QStringLiteral("c");
    case 47: return QStringLiteral("v");
    case 48: return QStringLiteral("b");
    case 49: return QStringLiteral("n");
    case 50: return QStringLiteral("m");
    case 51: return QStringLiteral("comma");
    case 52: return QStringLiteral("period");
    case 53: return QStringLiteral("slash");
    case 57: return QStringLiteral("space");
    case 59: return QStringLiteral("F1");
    case 60: return QStringLiteral("F2");
    case 61: return QStringLiteral("F3");
    case 62: return QStringLiteral("F4");
    case 63: return QStringLiteral("F5");
    case 64: return QStringLiteral("F6");
    case 65: return QStringLiteral("F7");
    case 66: return QStringLiteral("F8");
    case 67: return QStringLiteral("F9");
    case 68: return QStringLiteral("F10");
    case 87: return QStringLiteral("F11");
    case 88: return QStringLiteral("F12");
    case 96: return QStringLiteral("Return");
    case 102: return QStringLiteral("Home");
    case 103: return QStringLiteral("Up");
    case 104: return QStringLiteral("Page_Up");
    case 105: return QStringLiteral("Left");
    case 106: return QStringLiteral("Right");
    case 107: return QStringLiteral("End");
    case 108: return QStringLiteral("Down");
    case 109: return QStringLiteral("Page_Down");
    case 110: return QStringLiteral("Insert");
    case 111: return QStringLiteral("Delete");
    default: return {};
    }
}

} // namespace PortalKeymaps
