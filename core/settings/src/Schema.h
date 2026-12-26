#pragma once

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>

namespace SettingsCore {

enum class ValueType {
    Any,
    Bool,
    Number,
    String,
    Array,
    Object,
};

struct FieldRule {
    ValueType type = ValueType::Any;
    bool isInteger = false;
    QString itemType;
    bool hasMin = false;
    bool hasMax = false;
    double min = 0.0;
    double max = 0.0;
    QStringList enumValues;
};

struct SectionRule {
    bool globalOnly = false;
    QSet<QString> globalOnlyKeys;
    QHash<QString, FieldRule> fields;
};

// Validation rules derived from defaults.json, with ranges, enums and
// per-monitor policy layered on from schema.json.
class Schema
{
public:
    struct Result {
        QVariant value;
        bool ok = true;
        bool normalized = false;
        QString code;
        QString message;
    };

    static const Schema &instance();

    bool knows(const QString &section, const QString &path) const;
    bool isGlobalOnly(const QString &section, const QString &key) const;
    QStringList globalOnlyKeys(const QString &section) const;
    const FieldRule *fieldRule(const QString &section, const QString &path) const;
    ValueType typeOf(const QString &section, const QString &path,
                     const QVariant &fallback) const;

    Result coerce(const QString &section, const QString &path,
                  const QVariant &value, const QVariant &fallback) const;

    static QString typeName(ValueType type);

private:
    Schema();

    const SectionRule *sectionRule(const QString &section) const;

    QHash<QString, SectionRule> m_sections;
};

} // namespace SettingsCore
