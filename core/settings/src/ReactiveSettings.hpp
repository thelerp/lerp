#pragma once

#include "Setting.hpp"

#include <lerp/kit/Reactive.hpp>

#include <QObject>
#include <QPointer>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <utility>

namespace SettingsCore {

namespace detail {

inline int clampDoubleToInt(double v) noexcept
{
    if (!std::isfinite(v))
        return 0;
    const double clamped = std::clamp(
        v,
        static_cast<double>(std::numeric_limits<int>::min()),
        static_cast<double>(std::numeric_limits<int>::max()));
    return static_cast<int>(std::lround(clamped));
}

template <typename T>
inline void syncStateAuthoritative(const lerp::kit::State<T>& state, const T& authoritative)
{
    if (lerp::kit::detail::equalsValue(state.peek(), authoritative))
        state.notify();
    else
        state.set(authoritative);
}

} // namespace detail

// Lazily adapts a single Setting<T> into an auto-tracking, two-way lerp::kit::Binding<T>.
// Lifetime-safe whether `scope` or `TypedSettings` is destroyed first.
// Rejected writes snap the reactive state back to the authoritative Setting value.
template <typename T>
[[nodiscard]] inline lerp::kit::Binding<T> bind(const Setting<T>& setting,
                                                QObject* scope = nullptr)
{
    QObject* ownerObj = typedSettingsAsObject(setting.owner());
    QObject* ctx = scope ? scope : ownerObj;
    QPointer<QObject> ownerGuard(ownerObj);
    lerp::kit::State<T> state(setting.get());
    if (ctx) {
        setting.observe(ctx, [state](const T& v) { state.set(v); });
    }
    const auto* settingPtr = &setting;
    return lerp::kit::Binding<T>::make(
        [state, ownerGuard, settingPtr]() -> T {
            const T tracked = state.get(); // register auto-tracking dependency
            return !ownerGuard.isNull() ? settingPtr->get() : tracked;
        },
        [state, ownerGuard, settingPtr](T next) {
            if (ownerGuard.isNull())
                return;
            if (!detail::settingValuesEqual(settingPtr->get(), next)) {
                if (!settingPtr->set(next))
                    detail::syncStateAuthoritative(state, settingPtr->get());
            }
        },
        [state](QObject* observerOwner, std::function<void(const T&)> cb, bool fireImmediately) {
            if (!observerOwner)
                return;
            state.observe(observerOwner, std::move(cb), fireImmediately);
        });
}

// Debounced two-way binding that updates the reactive State immediately for responsive
// slider drags while coalescing writes to the daemon after `delayMs`.
template <typename T>
[[nodiscard]] inline lerp::kit::Binding<T> bindDebounced(const Setting<T>& setting,
                                                         QObject* scope = nullptr,
                                                         int delayMs = 60)
{
    QObject* ownerObj = typedSettingsAsObject(setting.owner());
    QObject* ctx = scope ? scope : ownerObj;
    if (!ctx || delayMs <= 0)
        return bind(setting, scope);

    QPointer<QObject> ownerGuard(ownerObj);
    const auto* settingPtr = &setting;
    lerp::kit::State<T> state(setting.get());

    struct DebounceState {
        bool hasPending = false;
        T pendingValue{};
        QPointer<QTimer> timer;
    };
    auto db = std::make_shared<DebounceState>();
    auto* timer = new QTimer(ctx);
    timer->setSingleShot(true);
    timer->setInterval(delayMs);
    db->timer = timer;

    auto flush = [db, state, ownerGuard, settingPtr]() {
        if (!db->hasPending)
            return;
        const T val = db->pendingValue;
        db->hasPending = false;
        if (ownerGuard.isNull())
            return;
        if (!detail::settingValuesEqual(settingPtr->get(), val)) {
            if (!settingPtr->set(val))
                detail::syncStateAuthoritative(state, settingPtr->get());
        }
    };
    QObject::connect(timer, &QTimer::timeout, ctx, flush);
    if (scope && scope != ownerObj) {
        QObject::connect(scope, &QObject::destroyed, scope, [db, ownerGuard, settingPtr]() {
            if (!db->hasPending || ownerGuard.isNull())
                return;
            const T val = db->pendingValue;
            db->hasPending = false;
            if (!detail::settingValuesEqual(settingPtr->get(), val))
                settingPtr->set(val);
        });
    }

    setting.observe(ctx, [db, state](const T& v) {
        if (!db->hasPending)
            state.set(v);
    });

    return lerp::kit::Binding<T>::make(
        [state, db, ownerGuard, settingPtr]() -> T {
            const T tracked = state.get(); // register auto-tracking dependency
            if (db->hasPending)
                return tracked;
            return !ownerGuard.isNull() ? settingPtr->get() : tracked;
        },
        [db, state, ownerGuard, delayMs](T next) {
            if (ownerGuard.isNull() || !db->timer)
                return;
            db->pendingValue = std::move(next);
            db->hasPending = true;
            const T stateVal = db->pendingValue;
            state.set(stateVal);
            if (db->timer)
                db->timer->start(delayMs);
        },
        [state](QObject* observerOwner, std::function<void(const T&)> cb, bool fireImmediately) {
            if (!observerOwner)
                return;
            state.observe(observerOwner, std::move(cb), fireImmediately);
        });
}

// Convenience lens converting an integer Binding<int> to Binding<double>
// for direct two-way binding with ui::SliderRow().bindValue(...) / ui::SpinRow().bindValue(...).
[[nodiscard]] inline lerp::kit::Binding<double> asDouble(const lerp::kit::Binding<int>& intBinding)
{
    return intBinding.map(
        [](int v) { return static_cast<double>(v); },
        [](double v) { return detail::clampDoubleToInt(v); });
}

// Direct Setting<int> <-> Binding<double> adapter with State<double> so rejected writes
// always notify widgets to snap back (bypassing MapObs equality deduplication).
[[nodiscard]] inline lerp::kit::Binding<double> bindDouble(const Setting<int>& setting,
                                                           QObject* scope = nullptr)
{
    QObject* ownerObj = typedSettingsAsObject(setting.owner());
    QObject* ctx = scope ? scope : ownerObj;
    QPointer<QObject> ownerGuard(ownerObj);
    const auto* settingPtr = &setting;
    lerp::kit::State<double> state(static_cast<double>(setting.get()));
    if (ctx) {
        setting.observe(ctx, [state](const int& v) { state.set(static_cast<double>(v)); });
    }
    return lerp::kit::Binding<double>::make(
        [state, ownerGuard, settingPtr]() -> double {
            const double tracked = state.get();
            return !ownerGuard.isNull() ? static_cast<double>(settingPtr->get()) : tracked;
        },
        [state, ownerGuard, settingPtr](double next) {
            if (ownerGuard.isNull())
                return;
            const int intVal = detail::clampDoubleToInt(next);
            if (settingPtr->get() != intVal) {
                if (!settingPtr->set(intVal))
                    detail::syncStateAuthoritative(state, static_cast<double>(settingPtr->get()));
            }
        },
        [state](QObject* observerOwner, std::function<void(const double&)> cb,
                bool fireImmediately) {
            if (!observerOwner)
                return;
            state.observe(observerOwner, std::move(cb), fireImmediately);
        });
}

// Debounced Setting<int> <-> Binding<double> adapter for smooth slider drags without
// blocking D-Bus writes on every pixel move.
[[nodiscard]] inline lerp::kit::Binding<double> bindDoubleDebounced(const Setting<int>& setting,
                                                                    QObject* scope = nullptr,
                                                                    int delayMs = 60)
{
    QObject* ownerObj = typedSettingsAsObject(setting.owner());
    QObject* ctx = scope ? scope : ownerObj;
    if (!ctx || delayMs <= 0)
        return bindDouble(setting, scope);

    QPointer<QObject> ownerGuard(ownerObj);
    const auto* settingPtr = &setting;
    lerp::kit::State<double> state(static_cast<double>(setting.get()));

    struct DebounceState {
        bool hasPending = false;
        int pendingValue = 0;
        QPointer<QTimer> timer;
    };
    auto db = std::make_shared<DebounceState>();
    auto* timer = new QTimer(ctx);
    timer->setSingleShot(true);
    timer->setInterval(delayMs);
    db->timer = timer;

    auto flush = [db, state, ownerGuard, settingPtr]() {
        if (!db->hasPending)
            return;
        const int val = db->pendingValue;
        db->hasPending = false;
        if (ownerGuard.isNull())
            return;
        if (settingPtr->get() != val) {
            if (!settingPtr->set(val))
                detail::syncStateAuthoritative(state, static_cast<double>(settingPtr->get()));
        }
    };
    QObject::connect(timer, &QTimer::timeout, ctx, flush);
    if (scope && scope != ownerObj) {
        QObject::connect(scope, &QObject::destroyed, scope, [db, ownerGuard, settingPtr]() {
            if (!db->hasPending || ownerGuard.isNull())
                return;
            const int val = db->pendingValue;
            db->hasPending = false;
            if (settingPtr->get() != val)
                settingPtr->set(val);
        });
    }

    setting.observe(ctx, [db, state](const int& v) {
        if (!db->hasPending)
            state.set(static_cast<double>(v));
    });

    return lerp::kit::Binding<double>::make(
        [state, db, ownerGuard, settingPtr]() -> double {
            const double tracked = state.get();
            if (db->hasPending)
                return tracked;
            return !ownerGuard.isNull() ? static_cast<double>(settingPtr->get()) : tracked;
        },
        [db, state, ownerGuard, delayMs](double next) {
            if (ownerGuard.isNull() || !db->timer)
                return;
            const int intVal = detail::clampDoubleToInt(next);
            db->pendingValue = intVal;
            db->hasPending = true;
            state.set(static_cast<double>(intVal));
            if (db->timer)
                db->timer->start(delayMs);
        },
        [state](QObject* observerOwner, std::function<void(const double&)> cb,
                bool fireImmediately) {
            if (!observerOwner)
                return;
            state.observe(observerOwner, std::move(cb), fireImmediately);
        });
}

} // namespace SettingsCore
