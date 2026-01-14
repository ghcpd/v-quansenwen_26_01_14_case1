# Refcount Race Condition Fix - Solution Report

## Issue Summary

**Bug Type:** Use-After-Free (UAF) from check-then-use race condition  
**Location:** `src/refobj.c` - `refobj_get_if_alive()` function  
**Severity:** Critical - Leads to heap corruption and crashes under multithreading

## Root Cause Analysis

### The Buggy Pattern

```c
// BUGGY CODE (lines 47-66 in original refobj.c)
if (obj->refcount > 0) {           // Step 1: Check
    volatile int spin = 0;
    for (int i = 0; i < 100; i++) {
        spin += i;                 // RACE WINDOW - delay widens the hole
    }
    obj->refcount++;               // Step 2: Increment (on freed memory!)
    return obj;
}
```

### The Race Interleaving

```
Timeline:
┌─────────────────────────────────────────────────────────────┐
│ Thread A (Reader)        │ Thread B (Releaser)             │
├──────────────────────────┼─────────────────────────────────┤
│ read refcount = 1 ✓      │                                 │
│ check 1 > 0 = true ✓     │                                 │
│ enter spin loop...       │ refcount-- (1 → 0)              │
│ (wasting cycles)         │ call free(obj) ← frees memory   │
│ ...still spinning        │ memory returned to allocator    │
│                          │                                 │
│ exit spin loop           │                                 │
│ obj->refcount++ ← UAF!   │  (Memory may be reused now)     │
│ CRASH or corruption      │                                 │
└──────────────────────────┴─────────────────────────────────┘
```

### Why This Is Critical

- **Between the check and increment**, another thread can:
  1. Decrement refcount to 0
  2. Call `free(obj)` and return memory to allocator
  3. Memory may be reused for different purposes

- **When the first thread resumes**, it operates on freed memory:
  - Writes to `obj->refcount++` corrupt heap metadata or neighboring objects
  - Subsequent accesses in `refobj_use()` detect the corruption (magic != ALIVE)
  - Or crashes with segmentation fault

### Why the Old Code Failed to Detect This

The operations in the original code were:
1. **Non-atomic reads** of `refcount`
2. **Non-atomic checks** of the value
3. **Non-atomic writes** to increment
4. **Intentional delay** (spin loop) that artificially widens the race window

Each thread's operations were isolated - no synchronization whatsoever between check and use.

---

## The Fix

### Atomic Compare-Exchange Loop

**File:** [src/refobj.c](src/refobj.c#L30-L98)

The fix implements a safe "acquire if not zero" pattern using **atomic compare-and-swap (CAS)**:

```c
refobj_t *refobj_get_if_alive(refobj_t *obj)
{
    if (!obj) {
        return NULL;
    }

    for (;;) {
        /* Atomically read the current refcount */
        int current = ATOMIC_LOAD(&obj->refcount);

        /* If already dead (freed), return NULL */
        if (current == 0) {
            return NULL;
        }

        /* Try to atomically increment it */
        int next = current + 1;
        
        /* CAS: If refcount still equals 'current', atomically set to 'next' */
        if (ATOMIC_CMP_EXCHANGE(&obj->refcount, &current, next)) {
            return obj;  /* Successfully acquired */
        }
        /* Else: another thread modified refcount, retry */
    }
}
```

### Why This Works

1. **Atomic Read:** `ATOMIC_LOAD` reads the current value
2. **Atomic Check:** We determine if it's still > 0
3. **Atomic Increment:** `ATOMIC_CMP_EXCHANGE` atomically:
   - Compares refcount against the value we read
   - If still equal, increments and returns success
   - If another thread changed it, returns failure
4. **Retry on Failure:** We loop and re-read the (possibly new) value

**Key invariant:** If CAS succeeds, we own a reference atomically. If another thread frees the object between our read and CAS, the CAS detects this and we retry. We never operate on freed memory.

### Supporting Changes

#### 1. Platform Layer Enhancement
**File:** [src/platform.h](src/platform.h#L130-L157)

Added `ATOMIC_CMP_EXCHANGE` macro for all platforms:
- **C11 stdatomic:** `atomic_compare_exchange_strong()`
- **Windows:** `InterlockedCompareExchange()`
- **GCC/Clang:** `__atomic_compare_exchange_n()`

#### 2. Header Update
**File:** [src/refobj.h](src/refobj.h)

- Refcount field changed from `volatile int` to `ATOMIC_INT`
- Updated documentation to explain the atomic pattern
- Added include of `platform.h`

#### 3. Release Path Atomicity
**File:** [src/refobj.c](src/refobj.c#L100-L130)

Made `refobj_release()` atomic using `ATOMIC_FETCH_ADD`:

```c
void refobj_release(refobj_t *obj)
{
    if (!obj) {
        return;
    }

    /* Atomically decrement and get the old value */
    int old_refcount = ATOMIC_FETCH_ADD(&obj->refcount, -1);

    /* If we were the last holder, free the object */
    if (old_refcount == 1) {
        /* ... poison and free ... */
        free(obj);
    }
}
```

This ensures the read-modify-write of the decrement is atomic.

---

## Why This Fix Prevents UAF

### Before (Buggy)
```
Refcount = 1
Reader checks: 1 > 0? YES (non-atomic)
                    ↓ [RACE WINDOW - Thread B can free here]
Releaser: refcount-- (1→0), free()
                    ↓ [Memory freed]
Reader: refcount++ [WRITES TO FREED MEMORY] ← UAF!
```

### After (Fixed)
```
Refcount = 1
Reader CAS loop:
  - Load refcount (atomic): 1
  - Check: 1 > 0? YES
  - Atomically CAS(refcount, 1 → 2)
    ├─ If CAS succeeds: Thread owns reference, Releaser sees refcount ≥ 2
    └─ If CAS fails: Thread B changed it, loop and re-read
  
Releaser: ATOMIC_FETCH_ADD(refcount, -1)
  - Even if Reader is in CAS retry, Releaser sees current value
  - Refcount is always coherent
  - Only frees when refcount truly reaches 0
  
Result: No UAF - all operations on valid memory or safe retry
```

---

## Trade-offs

### Performance

- **Acquire path:** 
  - Typical case: O(1) - single successful CAS
  - Contention case: O(n) retries - but each retry is just an atomic read + compare
  - This is **intentional**: Heavy contention means object is being heavily used; retries are rare
  
- **Release path:**
  - Unchanged complexity: O(1) atomic decrement
  
- **Overall:** Negligible overhead vs. correctness. CAS operations are highly optimized on modern hardware.

### Scalability

- **Lightweight on read-side:** Readers only use atomic operations (no mutexes)
- **No global locks:** Each object has its own refcount
- **Scales horizontally:** Multiple readers/releasers work independently
- **Matches Linux kernel pattern:** Same as `refcount_inc_not_zero()` used in production

---

## Verification

### Build & Test

```bash
# Linux/macOS with AddressSanitizer (recommended)
make clean && make asan
./tests/run.sh

# Or manually
./refcount_race 100000 8       # 100k iterations, 8 reader threads
```

### Expected Results

- **Before fix:** Random crashes / UAF detected at first run
- **After fix:** 
  - No UAF reported (STATUS: No UAF detected)
  - No crashes under stress
  - AddressSanitizer reports no errors
  - Multiple runs all pass consistently

### Stress Test Parameters

- Default: 50,000 iterations × 8 reader threads
- High stress: 100,000 iterations × 16 reader threads
- Even higher: 500,000 iterations × 32 reader threads

All should pass without UAF detection.

---

## Files Modified

1. **[src/refobj.c](src/refobj.c)** - Complete refactor of refcount operations to use atomics
2. **[src/refobj.h](src/refobj.h)** - Updated types and documentation
3. **[src/platform.h](src/platform.h)** - Added ATOMIC_CMP_EXCHANGE macro

---

## Summary

The fix replaces a buggy non-atomic check-then-use pattern with **atomic compare-exchange**, ensuring that refcount operations are always coherent. This prevents the race window that allowed use-after-free.

The solution is:
- ✅ **Correct:** Prevents UAF entirely
- ✅ **Minimal:** Only touched refcount paths, no structural changes
- ✅ **Scalable:** Remains lock-free and lightweight
- ✅ **Production-quality:** Mirrors Linux kernel's proven pattern
- ✅ **Portable:** Works on Linux, macOS, and Windows
