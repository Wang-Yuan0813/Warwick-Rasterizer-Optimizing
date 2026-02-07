#pragma once
#include <vector>
#include <thread>
#include <mutex>
#include <deque>
#include <functional>
class ThreadPool {
private:
    bool _stop;
    std::atomic<int> inFlight;
    std::vector<std::thread> workers;
    std::mutex mutex;
    std::mutex doneMtx;
    std::deque<std::function<void()>> tasks;
    std::condition_variable cv;
    std::condition_variable doneCv;

    void workerloop() {
        while (true) {
            std::function<void()> task;
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock, [this] {return _stop || !tasks.empty(); });
                if (_stop && tasks.empty()) return;
                task = std::move(tasks.front());
                tasks.pop_front();
            }
            task();
            if (--inFlight == 0) {
                std::lock_guard<std::mutex> lock(doneMtx);
                doneCv.notify_all();
            }
        }
    }

public:
    explicit ThreadPool(int procNum) : _stop(false), inFlight(0) {
        if (procNum < 1) procNum = 1;//at least we have one thread
        workers.reserve(procNum);//reserve space for threads
        for (int i = 0; i < procNum; ++i) {
            workers.emplace_back([this] {workerloop(); });
        }
    }
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;
    void submit(std::function<void()> task) {
        {
            std::lock_guard<std::mutex> lock(mutex);//lock_guard
            if (_stop) throw std::runtime_error("submit on stopped ThreadPool");
            tasks.push_back(std::move(task));
            ++inFlight;//undone tasks
        }
        cv.notify_one();//notify one waiting thread
    }
    void waitForTasks() {
        std::unique_lock<std::mutex> lock(doneMtx);
        doneCv.wait(lock, [this] {return inFlight.load() == 0; });
    }
    void shutDown() {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (_stop) return;
            _stop = true;
        }
        cv.notify_all();//wake up all threads
        for (auto& thread : workers) {
            if (thread.joinable())
                thread.join();
        }
        workers.clear();
    }
    int size() const {
        return workers.size();
    }
};