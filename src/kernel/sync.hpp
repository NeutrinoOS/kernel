#pragma once

#include "platform/cpu.hpp"

namespace sync {

inline platform::cpu::InterruptState disable_interrupts() {
    return platform::cpu::disable_interrupts();
}

inline void restore_interrupts(platform::cpu::InterruptState state) {
    platform::cpu::restore_interrupts(state);
}

class SpinLock {
public:
    void lock() {
        while (__atomic_test_and_set(&locked_, __ATOMIC_ACQUIRE)) {
            platform::cpu::relax();
        }
    }
    bool try_lock() { return !__atomic_test_and_set(&locked_, __ATOMIC_ACQUIRE); }
    void unlock() { __atomic_clear(&locked_, __ATOMIC_RELEASE); }
private:
    volatile bool locked_{false};
};

class LockGuard {
public:
    explicit LockGuard(SpinLock& lock) : lock_(lock) { lock_.lock(); }
    ~LockGuard() { lock_.unlock(); }
    LockGuard(const LockGuard&) = delete;
    LockGuard& operator=(const LockGuard&) = delete;
private:
    SpinLock& lock_;
};

class IrqLockGuard {
public:
    explicit IrqLockGuard(SpinLock& lock) : lock_(lock), flags_(disable_interrupts()) {
        lock_.lock();
    }
    ~IrqLockGuard() { lock_.unlock(); restore_interrupts(flags_); }
    IrqLockGuard(const IrqLockGuard&) = delete;
    IrqLockGuard& operator=(const IrqLockGuard&) = delete;
private:
    SpinLock& lock_;
    platform::cpu::InterruptState flags_;
};

}  // namespace sync
