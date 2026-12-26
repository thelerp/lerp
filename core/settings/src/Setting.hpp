#pragma once

#include <QJsonValue>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

namespace SettingsCore {

class TypedSettings;

bool writeTypedSetting(TypedSettings* owner, QStringView section, QStringView key,
                       const QVariant& value, QString* errorOut);
QObject* typedSettingsAsObject(TypedSettings* owner) noexcept;

namespace detail {

template <typename T>
inline T settingFromVariant(const QVariant& v)
{
    if constexpr (std::is_same_v<T, bool>)
        return v.toBool();
    else if constexpr (std::is_same_v<T, int>)
        return static_cast<int>(std::llround(v.toDouble()));
    else if constexpr (std::is_same_v<T, double>)
        return v.toDouble();
    else if constexpr (std::is_same_v<T, QString>)
        return v.toString();
    else if constexpr (std::is_same_v<T, QStringList>) {
        if (v.typeId() == QMetaType::QStringList)
            return v.toStringList();
        const QVariantList list = v.toList();
        QStringList out;
        out.reserve(list.size());
        for (const QVariant& item : list)
            out.append(item.toString());
        return out;
    } else if constexpr (std::is_same_v<T, QVariantList>)
        return v.toList();
    else if constexpr (std::is_same_v<T, QVariantMap>)
        return v.toMap();
    else
        return v;
}

template <typename T>
inline bool settingValuesEqual(const T& a, const T& b)
{
    if constexpr (std::is_same_v<T, double>)
        return (std::isnan(a) && std::isnan(b)) || a == b;
    else if constexpr (std::is_same_v<T, QVariantList> || std::is_same_v<T, QVariantMap>
                       || std::is_same_v<T, QVariant>)
        return QJsonValue::fromVariant(a) == QJsonValue::fromVariant(b);
    else
        return a == b;
}

} // namespace detail

// Zero-MOC, lazily-observed typed setting value embedded by value in section structs.
// Unobserved instances perform zero heap allocations.
template <typename T>
class Setting
{
    struct ObserverEntry {
        std::uint64_t id = 0;
        QPointer<QObject> context;
        bool hasContext = false;
        bool active = true;
        QMetaObject::Connection destroyConn;
        std::function<void(const T&)> cb;
    };

    struct ObserverList {
        std::uint64_t nextId = 1;
        std::uint64_t revision = 0;
        std::vector<std::shared_ptr<ObserverEntry>> entries;
    };

public:
    using ValueType = T;

    Setting(TypedSettings* owner, QStringView section, QStringView key, T initial)
        noexcept(std::is_nothrow_move_constructible_v<T>)
        : m_owner(owner)
        , m_section(section)
        , m_key(key)
        , m_value(std::move(initial))
    {
    }

    Setting(const Setting&) = delete;
    Setting& operator=(const Setting&) = delete;
    Setting(Setting&&) = delete;
    Setting& operator=(Setting&&) = delete;

    [[nodiscard]] const T& get() const noexcept { return m_value; }
    [[nodiscard]] const T& operator()() const noexcept { return m_value; }
    [[nodiscard]] TypedSettings* owner() const noexcept { return m_owner; }
    [[nodiscard]] QStringView sectionName() const noexcept { return m_section; }
    [[nodiscard]] QStringView keyName() const noexcept { return m_key; }

    bool set(const T& next, QString* errorOut = nullptr) const
    {
        return writeTypedSetting(m_owner, m_section, m_key, QVariant::fromValue(next), errorOut);
    }

    std::uint64_t observe(QObject* context, std::function<void(const T&)> cb,
                          bool fireImmediately = false) const
    {
        if (!cb)
            return 0;
        if (!m_observers) {
            m_observers = std::make_shared<ObserverList>();
            m_observers->revision = m_revision;
        }

        std::erase_if(m_observers->entries, [](const std::shared_ptr<ObserverEntry>& e) {
            return !e || !e->active || (e->hasContext && e->context.isNull());
        });

        const std::uint64_t id = m_observers->nextId++;
        const bool hasContext = (context != nullptr);
        auto entry = std::make_shared<ObserverEntry>();
        entry->id = id;
        entry->context = QPointer<QObject>(context);
        entry->hasContext = hasContext;
        entry->active = true;
        entry->cb = std::move(cb);

        m_observers->entries.push_back(entry);

        if (hasContext) {
            QObject* ownerObj = typedSettingsAsObject(m_owner);
            QObject* receiver = ownerObj ? ownerObj : context;
            entry->destroyConn = QObject::connect(
                context, &QObject::destroyed, receiver,
                [weak = std::weak_ptr<ObserverList>(m_observers), id]() {
                    if (auto list = weak.lock()) {
                        std::erase_if(list->entries, [id](const std::shared_ptr<ObserverEntry>& e) {
                            if (!e)
                                return true;
                            if (e->id == id) {
                                e->active = false;
                                return true;
                            }
                            return false;
                        });
                    }
                });
        }

        if (fireImmediately && entry->active && (!entry->hasContext || !entry->context.isNull())
            && entry->cb) {
            const T val = m_value;
            entry->cb(val);
        }

        return id;
    }

    std::uint64_t observe(QObject* context, std::function<void()> cb,
                          bool fireImmediately = false) const
    {
        if (!cb)
            return 0;
        return observe(
            context,
            [fn = std::move(cb)](const T&) { fn(); },
            fireImmediately);
    }

    void unobserve(std::uint64_t id) const
    {
        if (id == 0 || !m_observers)
            return;
        std::erase_if(m_observers->entries, [id](const std::shared_ptr<ObserverEntry>& e) {
            if (!e)
                return true;
            if (e->id == id) {
                e->active = false;
                QObject::disconnect(e->destroyConn);
                e->destroyConn = {};
                return true;
            }
            return false;
        });
    }

    [[nodiscard]] std::uint64_t revision() const noexcept { return m_revision; }

    bool stageValue(const T& next)
    {
        if (detail::settingValuesEqual(m_value, next))
            return false;
        m_value = next;
        ++m_revision;
        if (m_observers)
            ++m_observers->revision;
        return true;
    }

    bool stageFromVariant(const QVariant& v)
    {
        return stageValue(detail::settingFromVariant<T>(v));
    }

    void notifyObservers() const
    {
        if (!m_observers || m_observers->entries.empty())
            return;
        auto list = m_observers;
        const std::uint64_t rev = list->revision;
        const T val = m_value;
        auto snap = list->entries;
        for (const std::shared_ptr<ObserverEntry>& e : snap) {
            if (list->revision != rev)
                break;
            if (!e || !e->active || (e->hasContext && e->context.isNull()) || !e->cb)
                continue;
            e->cb(val);
        }
    }

    bool syncValue(const T& next, bool notify = true)
    {
        if (!stageValue(next))
            return false;
        if (notify)
            notifyObservers();
        return true;
    }

    bool syncFromVariant(const QVariant& v, bool notify = true)
    {
        return syncValue(detail::settingFromVariant<T>(v), notify);
    }

    [[nodiscard]] bool hasObservers() const noexcept
    {
        if (!m_observers)
            return false;
        return std::any_of(m_observers->entries.cbegin(), m_observers->entries.cend(),
                           [](const std::shared_ptr<ObserverEntry>& e) {
                               return e && e->active && (!e->hasContext || !e->context.isNull());
                           });
    }

private:
    TypedSettings* m_owner = nullptr;
    QStringView m_section;
    QStringView m_key;
    T m_value{};
    std::uint64_t m_revision = 0;
    mutable std::shared_ptr<ObserverList> m_observers;
};

} // namespace SettingsCore
