#pragma once

#include <condition_variable>
#include <cstddef>
#include <exception>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace qubitica::detail {

// One simulation owns the workers and dispatches one gate at a time.
class StateVectorWorkers {
public:
    explicit StateVectorWorkers(unsigned workers);
    ~StateVectorWorkers();
    StateVectorWorkers(const StateVectorWorkers&) = delete;
    StateVectorWorkers& operator=(const StateVectorWorkers&) = delete;

    template<typename Function>
    void run(std::size_t count, const Function& work) {
        runErased(count, std::addressof(work), [](const void* context, std::size_t begin, std::size_t end) {
            (*static_cast<const Function*>(context))(begin, end);
        });
    }

private:
    using Invoke = void (*)(const void*, std::size_t, std::size_t);
    void runErased(std::size_t count, const void* context, Invoke invoke);
    void loop(unsigned index);
    void stop();

    const unsigned workers_;
    std::mutex mutex_;
    std::condition_variable ready_, done_;
    std::vector<std::thread> threads_;
    std::size_t generation_ = 0, count_ = 0;
    unsigned remaining_ = 0;
    const void* context_ = nullptr;
    Invoke invoke_ = nullptr;
    std::exception_ptr error_;
    bool stopping_ = false;
};

} // namespace qubitica::detail
