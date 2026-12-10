#pragma once

#include <barrier>
#include <thread>
#include <functional>
#include <exception>
#include <utility>

class PipelineWorker {
public:
    PipelineWorker()
        : start_barrier_(2),
          finish_barrier_(2),
          worker_([this]() {
              worker_loop();
          }) {}

    // Prevent copying worker threads.
    PipelineWorker(const PipelineWorker&) = delete;

    PipelineWorker& operator=(const PipelineWorker&) = delete;

    // Execute a stage operation on the worker thread.
    void run(std::function<void()> task) {
        task_ = std::move(task);
        error_ = nullptr;

        // Release the worker.
        start_barrier_.arrive_and_wait();

        // Wait until the operation finishes.
        finish_barrier_.arrive_and_wait();

        task_ = nullptr;

        if (error_) {
            std::rethrow_exception(error_);
        }
    }

    // Release and join the worker during destruction.
    ~PipelineWorker() {
        stopping_ = true;

        start_barrier_.arrive_and_wait();
        finish_barrier_.arrive_and_wait();

        if (worker_.joinable()) {
            worker_.join();
        }
    }

private:
    void worker_loop() {
        while (true) {
            start_barrier_.arrive_and_wait();

            if (stopping_) {
                finish_barrier_.arrive_and_wait();
                break;
            }

            try {
                if (task_) {
                    task_();
                }
            } catch (...) {
                error_ = std::current_exception();
            }

            finish_barrier_.arrive_and_wait();
        }
    }

    std::barrier<> start_barrier_;
    std::barrier<> finish_barrier_;

    bool stopping_ = false;

    std::function<void()> task_;
    std::exception_ptr error_;

    std::thread worker_;
};