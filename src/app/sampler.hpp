#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "core/snapshot.hpp"

namespace gp {

// Runs a Source on its own thread every `interval` and publishes each result as an
// immutable snapshot. The first sample is taken as soon as the thread starts.
// include_procs is true on the first sample and whenever >= 1000 ms have passed
// since the last GPU-process enumeration; otherwise the previous gpu_procs carry
// over (the working Snapshot is kept between samples and sources only reset the
// fields they own). on_new is called on the sampler thread after each publish.
// A throwing Source does not stop the thread: the message is kept in last_error()
// and the working snapshot is still published as the Source left it (fields it
// updated before throwing are new, the rest carry over from the previous sample).
class Sampler {
public:
    using Source = std::function<void(Snapshot&, bool include_procs)>;

    Sampler(Source source, std::chrono::milliseconds interval, std::function<void()> on_new);
    // Stops and joins. Waits between samples are interrupted at once; a Source
    // call already running is not, so the bound is the longest single blocking
    // step of the Source (a Source can shorten it with stop_requested() and
    // sleep_for() between steps).
    ~Sampler();
    Sampler(const Sampler&) = delete;
    Sampler& operator=(const Sampler&) = delete;

    // Wakes the thread, which samples now and then continues at the new interval.
    void set_interval(std::chrono::milliseconds interval);
    // nullptr until the first sample is published.
    std::shared_ptr<const Snapshot> latest() const;
    // latest(), waiting up to `timeout` for the first sample (nullptr on timeout).
    std::shared_ptr<const Snapshot> wait_first(std::chrono::milliseconds timeout) const;
    // Message of the most recent Source exception; empty when none was thrown.
    std::string last_error() const;

    // For use inside a Source: true once the Sampler running it is being destroyed.
    // Always false when called outside a sampler thread.
    static bool stop_requested();
    // For use inside a Source: sleeps up to `d`, returning early (false) when the
    // Sampler is being destroyed. Outside a sampler thread: a plain sleep, true.
    static bool sleep_for(std::chrono::milliseconds d);

    static constexpr std::chrono::milliseconds kProcPeriod{1000};

private:
    void run();

    Source source_;
    std::function<void()> on_new_;
    mutable std::mutex m_;
    std::condition_variable cv_;                 // wakes the sampler thread
    mutable std::condition_variable published_;  // wakes wait_first()
    std::chrono::milliseconds interval_;
    bool stopping_ = false;
    bool woken_ = false;
    std::shared_ptr<const Snapshot> latest_;
    std::string last_error_;
    std::thread thread_;  // last: starts after every other member is initialised
};

}  // namespace gp
