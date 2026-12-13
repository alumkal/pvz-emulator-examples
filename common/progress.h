#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <thread>

// Emits "@progress <done> <total>" lines on stdout so the SEML extension can draw
// a progress bar. Only active when the caller passes -progress, so manual runs keep
// their original output.
class ProgressReporter {
public:
    void start(long long total, bool enabled)
    {
        total_ = total;
        if (enabled) {
            reporter_ = std::thread([this]() { run(); });
        }
    }

    void tick()
    {
        done_.fetch_add(1, std::memory_order_relaxed);
    }

    void stop()
    {
        if (!reporter_.joinable()) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mtx_);
            stopping_ = true;
        }
        cv_.notify_one();
        reporter_.join();
    }

    ~ProgressReporter()
    {
        stop();
    }

private:
    static constexpr std::chrono::milliseconds interval {200};

    void run()
    {
        long long last = -1;
        std::unique_lock<std::mutex> lock(mtx_);
        while (true) {
            long long done = done_.load(std::memory_order_relaxed);
            if (done != last) {
                emit(done);
                last = done;
            }
            if (stopping_) {
                break;
            }
            cv_.wait_for(lock, interval, [this]() { return stopping_; });
        }
    }

    void emit(long long done) const
    {
        // std::endl flushes: stdout is fully buffered when redirected to a pipe.
        std::cout << "@progress " << done << " " << total_ << std::endl;
    }

    std::atomic<long long> done_ {0};
    long long total_ = 0;
    std::thread reporter_;
    std::mutex mtx_;
    std::condition_variable cv_;
    bool stopping_ = false;
};

inline ProgressReporter progress_reporter;
