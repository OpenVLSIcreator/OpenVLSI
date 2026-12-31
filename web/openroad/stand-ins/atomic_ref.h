// std::atomic_ref, which this Emscripten's library does not have yet: what OpenROAD uses of it
#pragma once
#ifdef __cplusplus
#include <atomic>
#ifndef __cpp_lib_atomic_ref
namespace std {
template <class T>
struct atomic_ref {
    explicit atomic_ref(T& v) : v_(&v) {}
    T load(memory_order = memory_order_seq_cst) const { return __atomic_load_n(v_, __ATOMIC_SEQ_CST); }
    void store(T x, memory_order = memory_order_seq_cst) const { __atomic_store_n(v_, x, __ATOMIC_SEQ_CST); }
    T fetch_add(T x, memory_order = memory_order_seq_cst) const { return __atomic_fetch_add(v_, x, __ATOMIC_SEQ_CST); }
    T fetch_sub(T x, memory_order = memory_order_seq_cst) const { return __atomic_fetch_sub(v_, x, __ATOMIC_SEQ_CST); }
private:
    T* v_;
};
}  // namespace std
#endif
#endif
