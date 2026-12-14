#pragma once

#include <QString>
#include <QVariantList>
#include <QVariantMap>

// CLDR annotations, emoji-test parsing and color-font discovery for the
// emoji picker. Kept separate from ClipboardBridge's history machinery.
namespace EmojiData {

QVariantMap fontInfo();
QVariantList load(const QString &path = QString());
QVariantList parseFile(const QString &content);

} // namespace EmojiData
