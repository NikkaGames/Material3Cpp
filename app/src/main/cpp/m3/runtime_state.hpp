#pragma once

#include <m3/canvas.hpp>
#include <m3/effects.hpp>

#include <algorithm>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <map>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace m3 {
namespace detail {
struct Signal;
std::weak_ptr<Signal> currentSignal() noexcept;
std::shared_ptr<Signal> makeObservationSignal();
TaskSignal signalWake(const std::shared_ptr<Signal>& signal);
void captureStateReads(const std::weak_ptr<Signal>& signal,
                       const std::function<void()>& action);
void invalidateSignal(const std::weak_ptr<Signal>& signal) noexcept;

class StateObservers {
public:
    void observe() const {
        auto current = currentSignal();
        auto live = current.lock();
        if (!live) return;
        bool found = false;
        auto out = signals.begin();
        for (auto it = signals.begin(); it != signals.end(); ++it) {
            auto existing = it->lock();
            if (!existing) continue;
            found = found || existing == live;
            *out++ = *it;
        }
        signals.erase(out, signals.end());
        if (found) return;
        signals.push_back(std::move(current));
    }

    void invalidate() const noexcept {
        auto out = signals.begin();
        for (auto it = signals.begin(); it != signals.end(); ++it) {
            if (it->expired()) continue;
            invalidateSignal(*it);
            *out++ = *it;
        }
        signals.erase(out, signals.end());
    }

private:
    mutable std::vector<std::weak_ptr<Signal>> signals;
};

template<class T, class = void> struct state_equal : std::false_type {};
template<class T> struct state_equal<T, std::void_t<
    decltype(std::declval<const T&>() == std::declval<const T&>())>> : std::true_type {};
template<class T, class Allocator>
struct state_equal<std::vector<T, Allocator>, void> : state_equal<T> {};
template<class K, class V, class Compare, class Allocator>
struct state_equal<std::map<K, V, Compare, Allocator>, void>
    : std::integral_constant<bool, state_equal<K>::value && state_equal<V>::value> {};

template<class T, class Factory> class SnapshotFlow {
public:
    SnapshotFlow(Factory calculation, std::shared_ptr<Signal> signal)
        : calculate(std::move(calculation)), observed(std::move(signal)) {}

    template<class Collector> Task collect(Collector collector) const {
        auto calculation = calculate;
        auto signal = observed;
        auto wake = signalWake(signal);
        return [calculation = std::move(calculation), collector = std::move(collector),
                signal = std::move(signal), wake, previous = std::optional<T>{}]
               (const TaskContext&) mutable {
            std::optional<T> current;
            captureStateReads(signal, [&] { current.emplace(calculation()); });
            bool changed = !previous.has_value();
            if (!changed) {
                if constexpr (state_equal<T>::value) changed = !(previous.value() == current.value());
                else changed = true;
            }
            if (changed) {
                previous = current;
                collector(std::move(current.value()));
            }
            return TaskStep::awaitSignal(wake);
        };
    }
private:
    Factory calculate;
    std::shared_ptr<Signal> observed;
};

template<class Factory> auto snapshotFlow(Factory&& calculation) {
    using Fn = std::decay_t<Factory>;
    using Value = std::decay_t<decltype(std::declval<Fn&>()())>;
    return SnapshotFlow<Value, Fn>(Fn(std::forward<Factory>(calculation)),
                                   detail::makeObservationSignal());
}

template<class T> class TrackedValue {
public:
    explicit TrackedValue(T initial) : value(std::move(initial)) {}
    const T& read() const {
        observers.observe();
        return value;
    }
    bool update(T next, bool invalidate = true) {
        if constexpr (state_equal<T>::value) {
            if (value == next) return false;
        }
        value = std::move(next);
        if (invalidate) observers.invalidate();
        return true;
    }
private:
    T value;
    mutable StateObservers observers;
};
}

template<class Factory> auto snapshotFlow(Factory&& calculation) {
    return detail::snapshotFlow(std::forward<Factory>(calculation));
}

template<class T> class DerivedState {
public:
    using Calculation = std::function<T()>;
    explicit DerivedState(Calculation calculation)
        : state(make_state(calculation)),
          calculate(std::move(calculation)) {
    }
    const T& get() const {
        T next = calculate();
        state->update(std::move(next), false);
        return state->read();
    }
    operator T() const { return get(); }
private:
    static std::shared_ptr<detail::TrackedValue<T>> make_state(const Calculation& calculation) {
        if (!calculation) throw std::invalid_argument("empty derived state calculation");
        return std::make_shared<detail::TrackedValue<T>>(calculation());
    }

    std::shared_ptr<detail::TrackedValue<T>> state;
    Calculation calculate;
};

template<class Factory> auto derivedStateOf(Factory&& calculation)
    -> DerivedState<std::decay_t<decltype(calculation())>> {
    using T = std::decay_t<decltype(calculation())>;
    return DerivedState<T>(typename DerivedState<T>::Calculation(
        std::forward<Factory>(calculation)));
}

template<class T> class MutableStateList {
public:
    using Storage = std::vector<T>;
    using value_type = T;
    using iterator = typename Storage::iterator;
    using const_iterator = typename Storage::const_iterator;
    class Reference {
    public:
        Reference(MutableStateList& list, std::size_t index) : owner(list), position(index) {}
        Reference& operator=(T value) {
            owner.set(position, std::move(value));
            return *this;
        }
        Reference& operator=(const Reference& value) { return *this = static_cast<const T&>(value); }
        operator const T&() const { return owner.at(position); }
    private:
        MutableStateList& owner;
        std::size_t position;
    };

    MutableStateList() : state(std::make_shared<detail::TrackedValue<Storage>>(Storage{})) {}
    explicit MutableStateList(Storage values)
        : state(std::make_shared<detail::TrackedValue<Storage>>(std::move(values))) {}
    std::size_t size() const { return state->read().size(); }
    bool empty() const { return state->read().empty(); }
    Reference operator[](std::size_t index) { return Reference(*this, index); }
    const T& operator[](std::size_t index) const { return state->read().at(index); }
    const T& at(std::size_t index) const { return state->read().at(index); }
    const T& front() const { return state->read().front(); }
    const T& back() const { return state->read().back(); }
    const_iterator begin() const { return state->read().begin(); }
    const_iterator end() const { return state->read().end(); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }

    void add(T value) { auto next = state->read(); next.push_back(std::move(value)); state->update(std::move(next)); }
    void add(std::size_t index, T value) {
        auto next = state->read();
        if (index > next.size()) throw std::out_of_range("state list insertion index");
        next.insert(next.begin() + static_cast<typename Storage::difference_type>(index), std::move(value));
        state->update(std::move(next));
    }
    void addAll(const Storage& values) {
        if (values.empty()) return;
        auto next = state->read();
        next.insert(next.end(), values.begin(), values.end());
        state->update(std::move(next));
    }
    void addAll(Storage&& values) {
        if (values.empty()) return;
        auto next = state->read();
        next.insert(next.end(), std::make_move_iterator(values.begin()), std::make_move_iterator(values.end()));
        state->update(std::move(next));
    }
    void set(std::size_t index, T value) {
        auto next = state->read();
        if (index >= next.size()) throw std::out_of_range("state list index");
        next[index] = std::move(value);
        state->update(std::move(next));
    }
    bool remove(const T& value) {
        auto next = state->read();
        auto found = std::find(next.begin(), next.end(), value);
        if (found == next.end()) return false;
        next.erase(found);
        state->update(std::move(next));
        return true;
    }
    T removeAt(std::size_t index) {
        auto next = state->read();
        if (index >= next.size()) throw std::out_of_range("state list removal index");
        T value = std::move(next[index]);
        next.erase(next.begin() + static_cast<typename Storage::difference_type>(index));
        state->update(std::move(next));
        return value;
    }
    void clear() { state->update(Storage{}); }
private:
    std::shared_ptr<detail::TrackedValue<Storage>> state;
};

template<class T> MutableStateList<T> mutableStateListOf() {
    return MutableStateList<T>();
}
template<class T> MutableStateList<T> mutableStateListOf(std::initializer_list<T> values) {
    return MutableStateList<T>(typename MutableStateList<T>::Storage(values));
}
template<class T> MutableStateList<T> mutableStateListOf(std::vector<T> values) {
    return MutableStateList<T>(std::move(values));
}

template<class K, class V, class Compare = std::less<K>> class MutableStateMap {
public:
    using Storage = std::map<K, V, Compare>;
    using value_type = typename Storage::value_type;
    using const_iterator = typename Storage::const_iterator;
    class Reference {
    public:
        Reference(MutableStateMap& map, K key) : owner(map), key(std::move(key)) {}
        Reference& operator=(V value) { owner.set(key, std::move(value)); return *this; }
        operator const V&() const { return owner.at(key); }
    private:
        MutableStateMap& owner;
        K key;
    };

    MutableStateMap() : state(std::make_shared<detail::TrackedValue<Storage>>(Storage{})) {}
    explicit MutableStateMap(Storage values)
        : state(std::make_shared<detail::TrackedValue<Storage>>(std::move(values))) {}

    std::size_t size() const { return state->read().size(); }
    bool empty() const { return state->read().empty(); }
    bool contains(const K& key) const { return state->read().find(key) != state->read().end(); }
    const V& at(const K& key) const { return state->read().at(key); }
    Reference operator[](K key) { return Reference(*this, std::move(key)); }
    const V& operator[](const K& key) const { return at(key); }
    const_iterator begin() const { return state->read().begin(); }
    const_iterator end() const { return state->read().end(); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }
    Storage snapshot() const { return state->read(); }

    void set(K key, V value) {
        Storage next = state->read();
        next.insert_or_assign(std::move(key), std::move(value));
        state->update(std::move(next));
    }
    bool remove(const K& key) {
        Storage next = state->read();
        if (next.erase(key) == 0) return false;
        state->update(std::move(next));
        return true;
    }
    void clear() { state->update(Storage{}); }

private:
    std::shared_ptr<detail::TrackedValue<Storage>> state;
};

template<class K, class V, class Compare = std::less<K>>
MutableStateMap<K, V, Compare> mutableStateMapOf() {
    return MutableStateMap<K, V, Compare>();
}
template<class K, class V, class Compare = std::less<K>>
MutableStateMap<K, V, Compare> mutableStateMapOf(std::map<K, V, Compare> values) {
    return MutableStateMap<K, V, Compare>(std::move(values));
}
template<class K, class V, class Compare = std::less<K>>
MutableStateMap<K, V, Compare> mutableStateMapOf(
    std::initializer_list<std::pair<const K, V>> values) {
    return MutableStateMap<K, V, Compare>(typename MutableStateMap<K, V, Compare>::Storage(values));
}

} // namespace m3
