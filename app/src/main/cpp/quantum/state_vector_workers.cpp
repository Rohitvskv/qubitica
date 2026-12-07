#include "state_vector_workers.h"

#include <stdexcept>

namespace qubitica::detail {

StateVectorWorkers::StateVectorWorkers(unsigned workers) : workers_(workers) {
    if (workers < 2 || workers > 4) throw std::invalid_argument("Worker count must be between two and four");
    threads_.reserve(workers - 1);
    try {
        for (unsigned index = 1; index < workers; ++index)
            threads_.emplace_back([this, index] { loop(index); });
    } catch (...) {
        stop();
        throw;
    }
}

StateVectorWorkers::~StateVectorWorkers() { stop(); }

void StateVectorWorkers::stop() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    ready_.notify_all();
    for (auto& thread : threads_) thread.join();
}

void StateVectorWorkers::loop(unsigned index) {
    std::size_t observed = 0;
    std::unique_lock lock(mutex_);
    for (;;) {
        ready_.wait(lock, [&] { return stopping_ || generation_ != observed; });
        if (stopping_) return;
        observed = generation_;
        const auto count = count_;
        const auto* context = context_;
        const auto invoke = invoke_;
        lock.unlock();
        std::exception_ptr error;
        try {
            invoke(context, count * index / workers_, count * (index + 1) / workers_);
        } catch (...) {
            error = std::current_exception();
        }
        lock.lock();
        if (error && !error_) error_ = error;
        if (--remaining_ == 0) done_.notify_one();
    }
}

void StateVectorWorkers::runErased(std::size_t count, const void* context, Invoke invoke) {
    if (count < workers_) {
        invoke(context, 0, count);
        return;
    }
    {
        std::lock_guard lock(mutex_);
        context_ = context;
        invoke_ = invoke;
        count_ = count;
        remaining_ = workers_ - 1;
        error_ = nullptr;
        ++generation_;
    }
    ready_.notify_all();
    std::exception_ptr callerError;
    try {
        invoke(context, 0, count / workers_);
    } catch (...) {
        callerError = std::current_exception();
    }
    std::unique_lock lock(mutex_);
    done_.wait(lock, [&] { return remaining_ == 0; });
    context_ = nullptr;
    invoke_ = nullptr;
    if (callerError) std::rethrow_exception(callerError);
    if (error_) std::rethrow_exception(error_);
}

} // namespace qubitica::detail
