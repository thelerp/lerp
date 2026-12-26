#include "EmojiData.h"

#include "PosixHelpers.h"

#include <QByteArray>
#include <QFont>
#include <QFontDatabase>
#include <QFontInfo>
#include <QGuiApplication>
#include <QHash>
#include <QRawFont>
#include <QRegularExpression>
#include <QStringList>

namespace {

constexpr qsizetype kMaxEmojiFileBytes = 16 * 1024 * 1024;

bool fontHasColorTable(const QFont &font)
{
    const QRawFont raw = QRawFont::fromFont(font);
    if (!raw.isValid())
        return false;
    return !raw.fontTable("CBDT").isEmpty()
        || !raw.fontTable("COLR").isEmpty()
        || !raw.fontTable("sbix").isEmpty()
        || !raw.fontTable("SVG ").isEmpty();
}

QString decodeXmlEntities(QString value)
{
    value.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    value.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    value.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    value.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    value.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    return value;
}

QHash<QString, QString> parseCldrAnnotations(const QString &cldrText)
{
    QHash<QString, QString> annotations;
    if (cldrText.isEmpty())
        return annotations;

    static const QRegularExpression tagRe(
        QStringLiteral("<annotation\\b([^>]*)>([^<]*)</annotation>"));
    static const QRegularExpression ttsRe(
        QStringLiteral("\\btype\\s*=\\s*[\"']tts[\"']"));
    static const QRegularExpression cpRe(
        QStringLiteral("\\bcp\\s*=\\s*[\"']([^\"']*)[\"']"));

    auto it = tagRe.globalMatch(cldrText);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        const QString attrs = m.captured(1);
        if (ttsRe.match(attrs).hasMatch())
            continue;
        const QRegularExpressionMatch cp = cpRe.match(attrs);
        if (!cp.hasMatch())
            continue;

        QString key = decodeXmlEntities(cp.captured(1));
        key.remove(QChar(0xFE0F));
        const QString val = decodeXmlEntities(m.captured(2));
        auto existing = annotations.find(key);
        if (existing == annotations.end())
            annotations.insert(key, val);
        else
            existing.value() += QStringLiteral(" | ") + val;
    }

    return annotations;
}

QVariantList parseEmojiRows(const QString &testPart, const QHash<QString, QString> &annotations)
{
    static const QStringList kGroups = {
        QStringLiteral("Smileys & Emotion"),
        QStringLiteral("People & Body"),
        QStringLiteral("Animals & Nature"),
        QStringLiteral("Food & Drink"),
        QStringLiteral("Travel & Places"),
        QStringLiteral("Activities"),
        QStringLiteral("Objects"),
        QStringLiteral("Symbols"),
        QStringLiteral("Flags"),
    };
    static const QRegularExpression groupRe(QStringLiteral("^#\\s*group:\\s*(.*)$"));
    static const QRegularExpression subgroupRe(QStringLiteral("^#\\s*subgroup:"));
    static const QRegularExpression emojiRe(
        QStringLiteral("^([0-9A-Fa-f]+(?:\\s+[0-9A-Fa-f]+)*)\\s*;\\s*fully-qualified\\s*#\\s*(\\S+)\\s+E[0-9.]+\\s+(.+)$"));

    int category = -1;
    QVariantList parsed;
    const QStringList lines = testPart.split(QLatin1Char('\n'));
    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty())
            continue;
        if (line.startsWith(QLatin1Char('#'))) {
            const QRegularExpressionMatch gm = groupRe.match(line);
            if (gm.hasMatch()) {
                category = kGroups.indexOf(gm.captured(1).trimmed());
                continue;
            }
            if (subgroupRe.match(line).hasMatch())
                continue;
            continue;
        }
        if (category < 0)
            continue;

        const QRegularExpressionMatch em = emojiRe.match(line);
        if (!em.hasMatch())
            continue;

        const QString title = em.captured(3).trimmed();
        if (title.contains(QStringLiteral("skin tone"), Qt::CaseInsensitive))
            continue;

        const QString glyph = em.captured(2);
        QString glyphKey = glyph;
        glyphKey.remove(QChar(0xFE0F));

        QString extra = annotations.value(glyphKey);
        extra.remove(QChar(0xFE0F));
        extra.replace(QStringLiteral(" | "), QStringLiteral(" "));
        extra = extra.trimmed();

        const QString search = extra.isEmpty()
            ? title.toLower()
            : (title + QLatin1Char(' ') + extra).toLower();

        parsed.append(QVariant(QVariantList{glyph, title, extra, category, search}));
    }

    return parsed;
}

} // namespace

namespace EmojiData {

QVariantMap fontInfo()
{
    QVariantMap result;
    result.insert(QStringLiteral("family"), QString());
    result.insert(QStringLiteral("color"), false);

    if (!qGuiApp)
        return result;

    const QFont query(QStringLiteral("emoji"));
    const QFontInfo info(query);
    const QString resolved = info.family();
    if (!resolved.isEmpty() && fontHasColorTable(QFont(resolved))) {
        result.insert(QStringLiteral("family"), resolved);
        result.insert(QStringLiteral("color"), true);
        return result;
    }

    static const QStringList kPreferredEmojiFonts = {
        QStringLiteral("Noto Color Emoji"),
        QStringLiteral("Apple Color Emoji"),
        QStringLiteral("Twemoji"),
        QStringLiteral("Twitter Color Emoji"),
        QStringLiteral("JoyPixels"),
        QStringLiteral("EmojiOne Color"),
        QStringLiteral("OpenMoji"),
        QStringLiteral("Segoe UI Emoji"),
        QStringLiteral("Blobmoji"),
        QStringLiteral("Fluent Emoji Color"),
    };

    const QStringList allFamilies = QFontDatabase::families();
    for (const QString &candidate : kPreferredEmojiFonts) {
        if (allFamilies.contains(candidate, Qt::CaseInsensitive)
            && fontHasColorTable(QFont(candidate))) {
            result.insert(QStringLiteral("family"), candidate);
            result.insert(QStringLiteral("color"), true);
            return result;
        }
    }

    for (const QString &family : allFamilies) {
        if (family.contains(QStringLiteral("emoji"), Qt::CaseInsensitive)
            && fontHasColorTable(QFont(family))) {
            result.insert(QStringLiteral("family"), family);
            result.insert(QStringLiteral("color"), true);
            return result;
        }
    }

    if (!resolved.isEmpty())
        result.insert(QStringLiteral("family"), resolved);
    return result;
}

QVariantList load(const QString &path)
{
    if (!path.isEmpty()) {
        const auto raw = lerp::core::posix::readFileBounded(path, kMaxEmojiFileBytes, true);
        if (!raw)
            return {};
        return parseFile(QString::fromUtf8(*raw));
    }

    const QString dataHome = lerp::core::posix::xdgDir("XDG_DATA_HOME", QStringLiteral(".local/share"));
    const QStringList testCandidates = {
        QStringLiteral("/usr/share/unicode/emoji/emoji-test.txt"),
        QStringLiteral("/usr/share/unicode/ucd/emoji/emoji-test.txt"),
        QStringLiteral("/usr/share/unicode-emoji/emoji-test.txt"),
        QStringLiteral("/usr/local/share/unicode/emoji/emoji-test.txt"),
        dataHome + QStringLiteral("/unicode/emoji-test.txt"),
    };

    QByteArray testRaw;
    for (const QString &candidate : testCandidates) {
        const auto raw = lerp::core::posix::readFileBounded(candidate, kMaxEmojiFileBytes, true);
        if (raw) {
            testRaw = *raw;
            break;
        }
    }
    if (testRaw.isEmpty())
        return {};

    const QStringList cldrCandidates = {
        QStringLiteral("/usr/share/unicode/cldr/common/annotations/en.xml"),
        QStringLiteral("/usr/share/unicode/cldr/common/annotationsDerived/en.xml"),
        QStringLiteral("/usr/share/cldr/common/annotations/en.xml"),
        QStringLiteral("/usr/share/cldr/common/annotationsDerived/en.xml"),
        QStringLiteral("/usr/share/unicode/annotations/en.xml"),
        QStringLiteral("/usr/share/unicode/annotationsDerived/en.xml"),
        dataHome + QStringLiteral("/unicode/cldr/common/annotations/en.xml"),
        dataHome + QStringLiteral("/unicode/cldr/common/annotationsDerived/en.xml"),
    };

    QString cldrCombined;
    for (const QString &candidate : cldrCandidates) {
        const auto chunk = lerp::core::posix::readFileBounded(candidate, kMaxEmojiFileBytes, true);
        if (chunk) {
            cldrCombined += QString::fromUtf8(*chunk);
            cldrCombined += QLatin1Char('\n');
        }
    }

    return parseEmojiRows(QString::fromUtf8(testRaw), parseCldrAnnotations(cldrCombined));
}

QVariantList parseFile(const QString &content)
{
    if (content.isEmpty())
        return {};

    const qsizetype testAt = content.indexOf(QStringLiteral("@@TEST@@"));
    const qsizetype cldrAt = content.indexOf(QStringLiteral("@@CLDR@@"));
    if (testAt >= 0 && cldrAt >= 0) {
        if (cldrAt < testAt)
            return {};
        const QString testPart = content.mid(testAt + 8, cldrAt - (testAt + 8));
        const QString cldrPart = content.mid(cldrAt + 8);
        return parseEmojiRows(testPart, parseCldrAnnotations(cldrPart));
    }

    return parseEmojiRows(content, {});
}

} // namespace EmojiData
