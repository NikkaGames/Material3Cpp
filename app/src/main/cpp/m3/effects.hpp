#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace m3 {

class CoroutineScope;
namespace detail { struct TaskInfo; }

class TaskSignal {
public:
    struct State { std::atomic<bool> pending{false}; };
    TaskSignal() : state(std::make_shared<State>()) {}
    void notify() const noexcept { state->pending.store(true, std::memory_order_release); }
    void reset() const noexcept { state->pending.store(false, std::memory_order_release); }
    bool isPending() const noexcept { return state->pending.load(std::memory_order_acquire); }
private:
    std::shared_ptr<State> state;
    friend class TaskStep;
    friend struct detail::TaskInfo;
};

struct TaskContext {
    double now = 0;
    double elapsed = 0;
    double delta = 0;
    std::uint64_t frame = 0;
    bool first = true;
};

class TaskStep {
public:
    enum class Kind { Done, Frame, Delay, Signal };

    static TaskStep done() { return {Kind::Done, 0}; }
    static TaskStep nextFrame() { return {Kind::Frame, 0}; }
    static TaskStep delay(double seconds) {
        if (!std::isfinite(seconds) || seconds < 0)
            throw std::invalid_argument("task delay must be finite and nonnegative");
        return {Kind::Delay, seconds};
    }
    static TaskStep awaitSignal(const TaskSignal& value) { return TaskStep(value.state); }
    Kind kind() const { return step; }
    double seconds() const { return wait; }
    const std::shared_ptr<TaskSignal::State>& signalState() const { return signal; }
private:
    TaskStep(Kind value, double duration) : step(value), wait(duration) {}
    explicit TaskStep(std::shared_ptr<TaskSignal::State> value)
        : step(Kind::Signal), wait(0), signal(std::move(value)) {}
    Kind step;
    double wait;
    std::shared_ptr<TaskSignal::State> signal;
};

using Task = std::function<TaskStep(const TaskContext&)>;
using TaskCallback = std::function<void()>;
using TaskErrorCallback = std::function<void(std::exception_ptr)>;

namespace detail {
struct TaskInfo;
struct TaskGroup;
struct TaskState;
class TaskClock;
}

class Job {
public:
    Job() = default;
    void cancel() const;
    bool isActive() const;
    bool isCompleted() const;
    bool isCancelled() const;
    bool hasFailed() const;
    void rethrowIfFailed() const;
private:
    explicit Job(std::shared_ptr<detail::TaskInfo> value) : info(std::move(value)) {}
    std::shared_ptr<detail::TaskInfo> info;
    friend class CoroutineScope;
    friend class detail::TaskClock;
};

namespace detail {
enum class TaskStatus { Active, Completed, Cancelled, Failed };
enum class WaitKind { Ready, Frame, Delay, Signal };

struct TaskInfo {
    Task task;
    TaskCallback on_cancel;
    TaskErrorCallback on_error;
    std::exception_ptr error;
    std::weak_ptr<TaskState> state;
    double started = 0, previous = 0, due = 0;
    std::shared_ptr<TaskSignal::State> signal;
    std::uint64_t id = 0;
    std::size_t generation = 0;
    WaitKind wait = WaitKind::Ready;
    TaskStatus status = TaskStatus::Active;
    bool first = true, cancel_called = false;
};

struct TaskGroup {
    std::weak_ptr<TaskState> state;
    std::vector<std::weak_ptr<TaskInfo>> jobs;
    bool active = true;
    bool disposed = false;
};

struct TaskState {
    std::vector<std::shared_ptr<TaskInfo>> jobs;
    std::vector<std::weak_ptr<TaskGroup>> groups;
    std::vector<std::exception_ptr> errors;
    double now = 0;
    std::uint64_t frame = 0, next_id = 1;
    bool has_time = false, ticking = false;
};

inline void report_error(const std::weak_ptr<TaskState>& weak, std::exception_ptr error) noexcept {
    try { if (auto state = weak.lock()) state->errors.push_back(std::move(error)); }
    catch (...) {}
}

inline void cancel_task(const std::shared_ptr<TaskInfo>& info,
                        const std::weak_ptr<TaskState>& state) {
    if (!info || info->status != TaskStatus::Active) return;
    info->status = TaskStatus::Cancelled;
    ++info->generation;
    if (info->cancel_called) return;
    info->cancel_called = true;
    auto callback = std::move(info->on_cancel);
    info->task = {};
    info->on_error = {};
    info->signal.reset();
    try { if (callback) callback(); }
    catch (...) { report_error(state, std::current_exception()); }
}

class TaskClock {
public:
    TaskClock() : state(std::make_shared<TaskState>()) {}
    ~TaskClock() { cancelAll(); }
    std::shared_ptr<TaskState> stateHandle() const { return state; }
    CoroutineScope scope(bool active = true);
    void activate(const CoroutineScope& scope);
    void dispose(const CoroutineScope& scope) noexcept;
    bool isDisposed(const CoroutineScope& scope) const noexcept;
    void cancelAll() noexcept;
    Job launch(Task task, TaskCallback on_cancel = {},
               TaskErrorCallback on_error = {});
    bool tick(double now);
    bool needsFrame() const;
    double nextWake() const;
    void rethrowPending();
private:
    std::shared_ptr<TaskState> state;
};
}

class CoroutineScope {
public:
    CoroutineScope() = default;
    Job launch(Task task, TaskCallback on_cancel = {},
               TaskErrorCallback on_error = {}) const;
    void cancel() const;
    bool isActive() const;
private:
    explicit CoroutineScope(std::shared_ptr<detail::TaskGroup> value)
        : group(std::move(value)) {}
    std::shared_ptr<detail::TaskGroup> group;
    friend class detail::TaskClock;
};

inline void Job::cancel() const {
    if (!info) return;
    detail::cancel_task(info, info->state);
}
inline bool Job::isActive() const {
    return info && info->status == detail::TaskStatus::Active;
}
inline bool Job::isCompleted() const {
    return !info || info->status != detail::TaskStatus::Active;
}
inline bool Job::isCancelled() const {
    return info && info->status == detail::TaskStatus::Cancelled;
}
inline bool Job::hasFailed() const {
    return info && info->status == detail::TaskStatus::Failed;
}
inline void Job::rethrowIfFailed() const {
    if (info && info->error) std::rethrow_exception(info->error);
}

inline Job CoroutineScope::launch(Task task, TaskCallback on_cancel,
                                  TaskErrorCallback on_error) const {
    if (!task) throw std::invalid_argument("cannot launch an empty task");
    auto info = std::make_shared<detail::TaskInfo>();
    info->task = std::move(task);
    info->on_cancel = std::move(on_cancel);
    info->on_error = std::move(on_error);
    auto state = group ? group->state.lock() : nullptr;
    if (!group || !state || !group->active || group->disposed) {
        throw std::logic_error("cannot launch from an inactive coroutine scope");
    }
    info->id = state->next_id++;
    info->state = state;
    auto out = group->jobs.begin();
    for (auto it = group->jobs.begin(); it != group->jobs.end(); ++it) {
        auto job = it->lock();
        if (job && job->status == detail::TaskStatus::Active) *out++ = *it;
    }
    group->jobs.erase(out, group->jobs.end());
    group->jobs.push_back(info);
    state->jobs.push_back(info);
    return Job(std::move(info));
}
inline void CoroutineScope::cancel() const {
    if (!group || !group->active) return;
    group->active = false;
    auto state = group->state;
    auto jobs = group->jobs;
    group->jobs.clear();
    for (const auto& weak : jobs)
        if (auto job = weak.lock()) detail::cancel_task(job, state);
}
inline Job detail::TaskClock::launch(Task task, TaskCallback on_cancel,
                                     TaskErrorCallback on_error) {
    return scope().launch(std::move(task), std::move(on_cancel), std::move(on_error));
}
inline bool CoroutineScope::isActive() const {
    return group && group->active && !group->state.expired();
}

inline CoroutineScope detail::TaskClock::scope(bool active) {
    auto out = state->groups.begin();
    for (auto it = state->groups.begin(); it != state->groups.end(); ++it)
        if (!it->expired()) *out++ = *it;
    state->groups.erase(out, state->groups.end());
    auto group = std::make_shared<TaskGroup>();
    group->state = state;
    group->active = active;
    state->groups.push_back(group);
    return CoroutineScope(std::move(group));
}

inline void detail::TaskClock::activate(const CoroutineScope& scope) {
    if (!scope.group || scope.group->disposed || scope.group->state.lock() != state)
        throw std::logic_error("cannot activate an invalid coroutine scope");
    scope.group->active = true;
}

inline void detail::TaskClock::dispose(const CoroutineScope& scope) noexcept {
    if (!scope.group) return;
    scope.group->disposed = true;
    try { scope.cancel(); }
    catch (...) { report_error(state, std::current_exception()); }
}

inline bool detail::TaskClock::isDisposed(const CoroutineScope& scope) const noexcept {
    return !scope.group || scope.group->disposed;
}

inline void detail::TaskClock::cancelAll() noexcept {
    if (!state) return;
    auto groups = state->groups;
    state->groups.clear();
    for (const auto& weak : groups) {
        if (auto group = weak.lock()) {
            group->disposed = true;
            group->active = false;
        }
    }
    auto snapshot = state->jobs;
    for (const auto& info : snapshot) cancel_task(info, state);
    state->jobs.clear();
}

inline bool detail::TaskClock::tick(double now) {
    if (!std::isfinite(now) || (state->has_time && now < state->now))
        throw std::invalid_argument("task clock must be monotonic");
    if (state->ticking) throw std::logic_error("task clock cannot be ticked recursively");
    struct TickGuard {
        TaskState& state;
        explicit TickGuard(TaskState& value) : state(value) { state.ticking = true; }
        ~TickGuard() { state.ticking = false; }
    } guard(*state);
    state->now = now;
    state->has_time = true;
    ++state->frame;
    auto snapshot = state->jobs;
    for (const auto& info : snapshot) {
        if (!info || info->status != TaskStatus::Active) continue;
        if (info->wait == WaitKind::Frame) info->wait = WaitKind::Ready;
        else if (info->wait == WaitKind::Delay) {
            if (now < info->due) continue;
            info->wait = WaitKind::Ready;
        } else if (info->wait == WaitKind::Signal) {
            if (!info->signal || !info->signal->pending.exchange(false, std::memory_order_acq_rel)) continue;
            info->wait = WaitKind::Ready;
        }
        if (info->wait != WaitKind::Ready) continue;
        const auto generation = info->generation;
        TaskContext context;
        context.now = now;
        context.elapsed = std::max(0., now - info->started);
        context.delta = info->first ? 0 : std::max(0., now - info->previous);
        context.frame = state->frame;
        context.first = info->first;
        if (info->first) {
            info->started = now;
            info->previous = now;
            info->first = false;
            context.elapsed = 0;
        }
        try {
            Task task = std::move(info->task);
            TaskStep step = task(context);
            if (info->status != TaskStatus::Active || info->generation != generation) continue;
            info->task = std::move(task);
            info->previous = now;
            switch (step.kind()) {
            case TaskStep::Kind::Done:
                info->status = TaskStatus::Completed;
                break;
            case TaskStep::Kind::Frame:
                info->wait = WaitKind::Frame;
                break;
            case TaskStep::Kind::Delay:
                if (!std::isfinite(now + step.seconds()))
                    throw std::overflow_error("task wake time overflow");
                info->wait = WaitKind::Delay;
                info->due = now + step.seconds();
                break;
            case TaskStep::Kind::Signal:
                if (!step.signalState()) throw std::logic_error("task awaited an invalid signal");
                info->signal = step.signalState();
                info->wait = WaitKind::Signal;
                break;
            }
            if (info->status == TaskStatus::Completed) {
                info->task = {};
                info->on_cancel = {};
                info->on_error = {};
                info->signal.reset();
            }
        } catch (...) {
            if (info->status != TaskStatus::Active || info->generation != generation) continue;
            info->error = std::current_exception();
            info->status = TaskStatus::Failed;
            ++info->generation;
            auto on_error = info->on_error;
            auto error = info->error;
            info->task = {};
            info->on_cancel = {};
            info->on_error = {};
            info->signal.reset();
            if (on_error) {
                try { on_error(error); }
                catch (...) { report_error(state, std::current_exception()); }
            } else {
                report_error(state, error);
            }
        }
    }
    state->jobs.erase(std::remove_if(state->jobs.begin(), state->jobs.end(),
        [](const auto& info) { return !info || info->status != TaskStatus::Active; }),
        state->jobs.end());
    if (!state->errors.empty()) {
        auto error = state->errors.front();
        state->errors.erase(state->errors.begin());
        std::rethrow_exception(error);
    }
    return needsFrame();
}

inline bool detail::TaskClock::needsFrame() const {
    if (!state->errors.empty()) return true;
    return std::any_of(state->jobs.begin(), state->jobs.end(), [&](const auto& job) {
        return job && job->status == TaskStatus::Active &&
               (job->wait == WaitKind::Ready || job->wait == WaitKind::Frame ||
                (job->wait == WaitKind::Signal && job->signal &&
                 job->signal->pending.load(std::memory_order_acquire)));
    });
}

inline double detail::TaskClock::nextWake() const {
    if (!state->errors.empty()) return state->now;
    double next = -1;
    for (const auto& job : state->jobs) {
        if (!job || job->status != TaskStatus::Active || job->wait != WaitKind::Delay) continue;
        if (next < 0 || job->due < next) next = job->due;
    }
    return next;
}

inline void detail::TaskClock::rethrowPending() {
    if (state->errors.empty()) return;
    auto error = state->errors.front();
    state->errors.erase(state->errors.begin());
    std::rethrow_exception(error);
}

} // namespace m3
