// All that OpenROAD takes from Abseil in the parts built here: a lock and its guard
#pragma once
#include <mutex>
namespace absl {
enum ConstInitType { kConstInit };
class Mutex {
public:
    constexpr Mutex() noexcept = default;
    explicit constexpr Mutex(ConstInitType) noexcept {}
    void lock() { m_.lock(); }
    void unlock() { m_.unlock(); }
    void Lock() { m_.lock(); }
    void Unlock() { m_.unlock(); }
private:
    std::mutex m_;
};
class MutexLock {
public:
    explicit MutexLock(Mutex* m) : m_(*m) { m_.lock(); }
    explicit MutexLock(Mutex& m) : m_(m) { m_.lock(); }
    ~MutexLock() { m_.unlock(); }
    MutexLock(const MutexLock&) = delete;
private:
    Mutex& m_;
};
}  // namespace absl
