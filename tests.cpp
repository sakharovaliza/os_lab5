#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>
#include <vector>

#include "rwmutex.h"

static void UpdateMax(std::atomic<int>& max_val, int current) {
    int prev = max_val.load();
    while (current > prev && !max_val.compare_exchange_weak(prev, current)) {
    }
}

static bool TestMultipleReaders() {
    std::cout << "[TEST] TestMultipleReaders... ";
    RWMutex rw;
    std::atomic<int> active{0};
    std::atomic<int> max_readers{0};
    const int N = 5;
    std::vector<std::thread> threads;
    threads.reserve(N);
    for (int i = 0; i < N; ++i) {
        threads.emplace_back([&] {
            rw.RLock();
            int cur = ++active;
            UpdateMax(max_readers, cur);
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            --active;
            rw.RUnlock();
        });
    }
    for (auto& t : threads) t.join();
    if (max_readers.load() == N) {
        std::cout << "PASSED\n";
        return true;
    }
    std::cout << "FAILED (max concurrent readers: " << max_readers.load() << ")\n";
    return false;
}

static bool TestWriterBlocksReader() {
    std::cout << "[TEST] TestWriterBlocksReader... ";
    RWMutex rw;
    std::atomic<bool> reader_acquired{false};

    rw.Lock();
    std::thread reader([&] {
        rw.RLock();
        reader_acquired.store(true);
        rw.RUnlock();
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    bool acquired_while_locked = reader_acquired.load();

    rw.Unlock();
    reader.join();
    bool acquired_after_unlock = reader_acquired.load();

    if (!acquired_while_locked && acquired_after_unlock) {
        std::cout << "PASSED\n";
        return true;
    }
    std::cout << "FAILED\n";
    return false;
}

static bool TestWriterBlocksWriter() {
    std::cout << "[TEST] TestWriterBlocksWriter... ";
    RWMutex rw;
    std::atomic<bool> writer2_acquired{false};

    rw.Lock();
    std::thread w2([&] {
        rw.Lock();
        writer2_acquired.store(true);
        rw.Unlock();
    });

    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    bool acquired_while_locked = writer2_acquired.load();

    rw.Unlock();
    w2.join();
    bool acquired_after_unlock = writer2_acquired.load();

    if (!acquired_while_locked && acquired_after_unlock) {
        std::cout << "PASSED\n";
        return true;
    }
    std::cout << "FAILED\n";
    return false;
}

static bool TestStress() {
    std::cout << "[TEST] TestStress... ";
    RWMutex rw;
    int shared = 0;
    const int increments = 1000;
    const int writers = 10;
    const int readers = 10;
    std::vector<std::thread> threads;
    threads.reserve(writers + readers);

    for (int i = 0; i < writers; ++i) {
        threads.emplace_back([&] {
            for (int j = 0; j < increments; ++j) {
                rw.Lock();
                int tmp = shared;
                std::this_thread::yield();
                shared = tmp + 1;
                rw.Unlock();
            }
        });
    }
    for (int i = 0; i < readers; ++i) {
        threads.emplace_back([&] {
            for (int j = 0; j < increments; ++j) {
                rw.RLock();
                volatile int v = shared;
                (void)v;
                rw.RUnlock();
                std::this_thread::yield();
            }
        });
    }
    for (auto& t : threads) t.join();

    int expected = writers * increments;
    if (shared == expected) {
        std::cout << "PASSED (Counter: " << shared << ")\n";
        return true;
    }
    std::cout << "FAILED (Counter: " << shared << " != " << expected << ")\n";
    return false;
}

int main() {
    std::cout << "Starting RWMutex tests (portable)...\n";
    bool ok = true;
    ok &= TestMultipleReaders();
    ok &= TestWriterBlocksReader();
    ok &= TestWriterBlocksWriter();
    ok &= TestStress();
    if (ok) {
        std::cout << "All tests finished successfully.\n";
        return 0;
    }
    std::cout << "Some tests failed.\n";
    return 1;
}
