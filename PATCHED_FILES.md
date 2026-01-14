# Complete Patched Files

This document contains the full contents of all modified files after applying the fix.

## Files Modified

1. `src/platform.h` - Added atomic compare-exchange operations
2. `src/refobj.h` - Changed refcount type to ATOMIC_INT
3. `src/refobj.c` - Implemented atomic refcount_inc_not_zero pattern
4. `src/main.c` - Updated comments to reflect fixed state

---

## src/platform.h

```cpp
/*
 * platform.h - Cross-platform compatibility layer
 *
 * Provides unified threading and timing APIs for Linux, macOS, and Windows.
 */

#ifndef PLATFORM_H
#define PLATFORM_H

#ifdef _WIN32
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
    #include <process.h>

    /* Thread types */
    typedef HANDLE platform_thread_t;
    typedef CRITICAL_SECTION platform_mutex_t;

    /* Thread function signature */
    typedef unsigned (__stdcall *platform_thread_func_t)(void *);

    /* Thread functions */
    static inline int platform_thread_create(platform_thread_t *thread,
                                              platform_thread_func_t func,
                                              void *arg)
    {
        *thread = (HANDLE)_beginthreadex(NULL, 0, func, arg, 0, NULL);
        return (*thread == NULL) ? -1 : 0;
    }

    static inline int platform_thread_join(platform_thread_t thread)
    {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
        return 0;
    }

    /* Mutex functions */
    static inline int platform_mutex_init(platform_mutex_t *mutex)
    {
        InitializeCriticalSection(mutex);
        return 0;
    }

    static inline int platform_mutex_destroy(platform_mutex_t *mutex)
    {
        DeleteCriticalSection(mutex);
        return 0;
    }

    static inline int platform_mutex_lock(platform_mutex_t *mutex)
    {
        EnterCriticalSection(mutex);
        return 0;
    }

    static inline int platform_mutex_unlock(platform_mutex_t *mutex)
    {
        LeaveCriticalSection(mutex);
        return 0;
    }

    /* Time functions */
    static inline double platform_get_time_seconds(void)
    {
        LARGE_INTEGER freq, counter;
        QueryPerformanceFrequency(&freq);
        QueryPerformanceCounter(&counter);
        return (double)counter.QuadPart / (double)freq.QuadPart;
    }

    /* Thread return type */
    #define PLATFORM_THREAD_RETURN unsigned __stdcall
    #define PLATFORM_THREAD_RETURN_VALUE 0

#else
    /* POSIX (Linux, macOS) */
    #define _POSIX_C_SOURCE 200809L
    #include <pthread.h>
    #include <time.h>

    /* Thread types */
    typedef pthread_t platform_thread_t;
    typedef pthread_mutex_t platform_mutex_t;

    /* Thread function signature */
    typedef void *(*platform_thread_func_t)(void *);

    /* Thread functions */
    static inline int platform_thread_create(platform_thread_t *thread,
                                              platform_thread_func_t func,
                                              void *arg)
    {
        return pthread_create(thread, NULL, func, arg);
    }

    static inline int platform_thread_join(platform_thread_t thread)
    {
        return pthread_join(thread, NULL);
    }

    /* Mutex functions */
    static inline int platform_mutex_init(platform_mutex_t *mutex)
    {
        return pthread_mutex_init(mutex, NULL);
    }

    static inline int platform_mutex_destroy(platform_mutex_t *mutex)
    {
        return pthread_mutex_destroy(mutex);
    }

    static inline int platform_mutex_lock(platform_mutex_t *mutex)
    {
        return pthread_mutex_lock(mutex);
    }

    static inline int platform_mutex_unlock(platform_mutex_t *mutex)
    {
        return pthread_mutex_unlock(mutex);
    }

    /* Time functions */
    static inline double platform_get_time_seconds(void)
    {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return ts.tv_sec + ts.tv_nsec / 1e9;
    }

    /* Thread return type */
    #define PLATFORM_THREAD_RETURN void *
    #define PLATFORM_THREAD_RETURN_VALUE NULL

#endif

/* Atomic operations - C11 stdatomic or fallback */
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__STDC_NO_ATOMICS__)
    #include <stdatomic.h>
    #define ATOMIC_INT atomic_int
    #define ATOMIC_LONG atomic_long
    #define ATOMIC_INIT(val) ATOMIC_VAR_INIT(val)
    #define ATOMIC_LOAD(ptr) atomic_load(ptr)
    #define ATOMIC_STORE(ptr, val) atomic_store(ptr, val)
    #define ATOMIC_FETCH_ADD(ptr, val) atomic_fetch_add(ptr, val)
    #define ATOMIC_FETCH_SUB(ptr, val) atomic_fetch_sub(ptr, val)
    #define ATOMIC_COMPARE_EXCHANGE_WEAK(ptr, expected, desired) \
        atomic_compare_exchange_weak(ptr, expected, desired)
#elif defined(_WIN32)
    /* Windows intrinsics fallback */
    #define ATOMIC_INT volatile long
    #define ATOMIC_LONG volatile long
    #define ATOMIC_INIT(val) (val)
    #define ATOMIC_LOAD(ptr) (*(ptr))
    #define ATOMIC_STORE(ptr, val) (*(ptr) = (val))
    #define ATOMIC_FETCH_ADD(ptr, val) InterlockedExchangeAdd((ptr), (val))
    #define ATOMIC_FETCH_SUB(ptr, val) InterlockedExchangeAdd((ptr), -(val))
    static inline int platform_atomic_compare_exchange_weak(volatile long *ptr, long *expected, long desired) {
        long old = InterlockedCompareExchange(ptr, desired, *expected);
        if (old == *expected) {
            return 1;
        }
        *expected = old;
        return 0;
    }
    #define ATOMIC_COMPARE_EXCHANGE_WEAK(ptr, expected, desired) \
        platform_atomic_compare_exchange_weak(ptr, expected, desired)
#else
    /* GCC/Clang builtins fallback */
    #define ATOMIC_INT volatile int
    #define ATOMIC_LONG volatile long
    #define ATOMIC_INIT(val) (val)
    #define ATOMIC_LOAD(ptr) __atomic_load_n(ptr, __ATOMIC_SEQ_CST)
    #define ATOMIC_STORE(ptr, val) __atomic_store_n(ptr, val, __ATOMIC_SEQ_CST)
    #define ATOMIC_FETCH_ADD(ptr, val) __atomic_fetch_add(ptr, val, __ATOMIC_SEQ_CST)
    #define ATOMIC_FETCH_SUB(ptr, val) __atomic_fetch_sub(ptr, val, __ATOMIC_SEQ_CST)
    #define ATOMIC_COMPARE_EXCHANGE_WEAK(ptr, expected, desired) \
        __atomic_compare_exchange_n(ptr, expected, desired, 1, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)
#endif

#endif /* PLATFORM_H */
```

---

## src/refobj.h

```cpp
/*
 * refobj.h - Reference-counted object with intentional race condition
 *
 * This header defines a refcounted object that demonstrates a classic
 * check-then-use race condition bug.
 */

#ifndef REFOBJ_H
#define REFOBJ_H

#include <stdint.h>
#include <stddef.h>
#include "platform.h"

/* Magic value to detect use-after-free */
#define REFOBJ_MAGIC_ALIVE  0xDEADBEEF
#define REFOBJ_MAGIC_FREED  0xFEEDFACE

/* Payload size for the object */
#define REFOBJ_PAYLOAD_SIZE 64

/*
 * Reference-counted object structure
 *
 * Fields:
 *   refcount - Reference counter (ATOMIC for thread-safe refcounting)
 *   magic    - Canary value to detect use-after-free
 *   payload  - Data buffer that can be corrupted on UAF
 *   id       - Object identifier for debugging
 */
typedef struct refobj {
    ATOMIC_INT refcount;                /* Reference count (atomic) */
    volatile uint32_t magic;            /* Magic canary value */
    char payload[REFOBJ_PAYLOAD_SIZE];  /* Data payload */
    int id;                             /* Object ID for debugging */
} refobj_t;

/*
 * Create a new reference-counted object
 *
 * Returns: Pointer to new object with refcount=1, or NULL on failure
 */
refobj_t *refobj_create(int id);

/*
 * Increment reference count atomically if not zero
 *
 * This implements a safe "get-if-alive" pattern similar to Linux's
 * refcount_inc_not_zero(). Uses atomic compare-exchange to ensure
 * no race window exists between check and increment.
 *
 * Returns: obj if successfully acquired, NULL if object is "dead" (refcount was 0)
 */
refobj_t *refobj_get_if_alive(refobj_t *obj);

/*
 * Release a reference to the object
 *
 * Decrements refcount. If it reaches 0, frees the object.
 */
void refobj_release(refobj_t *obj);

/*
 * Use the object (read/validate payload)
 *
 * Checks magic value and accesses payload.
 * Will detect use-after-free if magic is corrupted.
 *
 * Returns: 0 on success, -1 on detected corruption
 */
int refobj_use(refobj_t *obj);

/*
 * Validate object is alive (checks magic)
 *
 * Returns: 1 if valid, 0 if corrupted/freed
 */
int refobj_is_valid(refobj_t *obj);

#endif /* REFOBJ_H */
```

---

## src/refobj.c

See next page for the complete file...
