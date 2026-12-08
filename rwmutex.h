#pragma once

#include <condition_variable>
#include <mutex>
class RWMutex {
public:
    RWMutex() : readers_(0), writer_(false), waiting_writers_(0) {}

    void RLock() {
        std::unique_lock<std::mutex> lock(mu_);
        cv_.wait(lock, [&] { return !writer_ && waiting_writers_ == 0; });
        ++readers_;
    }

    void RUnlock() {
        std::unique_lock<std::mutex> lock(mu_);
        --readers_;
        if (readers_ == 0) {
            cv_.notify_all();
        }
    }

    void Lock() {
        std::unique_lock<std::mutex> lock(mu_);
        ++waiting_writers_;
        cv_.wait(lock, [&] { return !writer_ && readers_ == 0; });
        --waiting_writers_;
        writer_ = true;
    }

    void Unlock() {
        std::unique_lock<std::mutex> lock(mu_);
        writer_ = false;
        cv_.notify_all();
    }

private:
    std::mutex mu_;
    std::condition_variable cv_;
    int readers_;
    bool writer_;
    int waiting_writers_;
};
