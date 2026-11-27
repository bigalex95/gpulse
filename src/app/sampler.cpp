#include "app/sampler.hpp"

#include <exception>
#include <optional>
#include <utility>

namespace gp {

namespace {
thread_local Sampler* t_current = nullptr;  // Sampler whose thread this is
}  // namespace

bool Sampler::stop_requested() {
    Sampler* s = t_current;
    if (!s) return false;
    std::lock_guard lk(s->m_);
    return s->stopping_;
}

bool Sampler::sleep_for(std::chrono::milliseconds d) {
    Sampler* s = t_current;
    if (!s) {
        std::this_thread::sleep_for(d);
        return true;
    }
    std::unique_lock lk(s->m_);
    return !s->cv_.wait_for(lk, d, [s] { return s->stopping_; });
}

Sampler::Sampler(Source source, std::chrono::milliseconds interval, std::function<void()> on_new)
    : source_(std::move(source)),
      on_new_(std::move(on_new)),
      interval_(interval),
      thread_([this] { run(); }) {}

Sampler::~Sampler() {
    {
        std::lock_guard lk(m_);
        stopping_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void Sampler::set_interval(std::chrono::milliseconds interval) {
    {
        std::lock_guard lk(m_);
        interval_ = interval;
        woken_ = true;
    }
    cv_.notify_all();
}

std::shared_ptr<const Snapshot> Sampler::latest() const {
    std::lock_guard lk(m_);
    return latest_;
}

std::shared_ptr<const Snapshot> Sampler::wait_first(std::chrono::milliseconds timeout) const {
    std::unique_lock lk(m_);
    published_.wait_for(lk, timeout, [this] { return latest_ != nullptr; });
    return latest_;
}

std::string Sampler::last_error() const {
    std::lock_guard lk(m_);
    return last_error_;
}

void Sampler::run() {
    using Clock = std::chrono::steady_clock;
    Snapshot work;  // kept across samples: gpu_procs carries over between enumerations
    std::optional<Clock::time_point> last_enum;
    t_current = this;
    std::unique_lock lk(m_);
    while (!stopping_) {
        lk.unlock();
        const auto now = Clock::now();
        const bool include_procs = !last_enum || now - *last_enum >= kProcPeriod;
        if (include_procs) last_enum = now;
        std::string error;
        try {
            if (source_) source_(work, include_procs);
        } catch (const std::exception& e) {
            error = e.what();
            if (error.empty()) error = "sampling failed";
        } catch (...) {
            error = "sampling failed";
        }
        auto published = std::make_shared<const Snapshot>(work);
        lk.lock();
        latest_ = std::move(published);
        if (!error.empty()) last_error_ = std::move(error);
        lk.unlock();
        published_.notify_all();
        if (on_new_) on_new_();
        lk.lock();
        // Interval measured from the start of this sample keeps the cadence steady.
        const auto deadline = now + interval_;
        cv_.wait_until(lk, deadline, [this] { return stopping_ || woken_; });
        woken_ = false;
    }
}

}  // namespace gp
