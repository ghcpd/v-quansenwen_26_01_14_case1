SOLUTION REPORT

Summary
-------
- Root cause: a classic check-then-use race in `refobj_get_if_alive()` where a thread read `refcount > 0` and then incremented it non-atomically; another thread could decrement to 0 and free the object in the window, causing UAF.
- Fix: made the refcount an atomic type and implemented an atomic "acquire if not zero" operation (compare-exchange loop). Replaced non-atomic decrement with an atomic decrement-and-test. All public callsites now use the safe API.

What I changed (high level)
---------------------------
- src/refobj.h
  - `refcount` is now `ATOMIC_INT` (portable across C11/compilers/Windows).
- src/refobj.c
  - Implemented `refcount_inc_not_zero()` (CAS-based acquire-if-not-zero).
  - `refobj_get_if_alive()` now uses the atomic acquire — eliminates the check-then-use window.
  - `refobj_release()` uses atomic decrement-and-test and defers free until the transition to 0 is observed atomically.
  - Removed the artificial spin that widened the race window (was only for the demo).
- tests/run.sh
  - Increased `RUNS` default to make CI/regression detection more robust.
- Added `SOLUTION_REPORT.md` (this file) explaining root cause, fix, and trade-offs.

Why this prevents UAF
--------------------
- The new acquire operation increments the refcount only if the current value is > 0 using an atomic compare-and-swap. That transition (N -> N+1) is observed atomically and cannot race with a concurrent release that transitions the counter to 0.
- `refobj_release()` uses an atomic decrement-and-test; the thread that observes the refcount transition to 0 is guaranteed to perform the free exactly once.
- Because the increment-if-not-zero and the decrement-to-zero are atomic and mutually ordered, there is no interleaving that lets a reader obtain a reference to an object that has been freed.

Trade-offs
----------
- Correctness first: we add a small CAS loop on the hot path (common in production refcount implementations). This is a constant-time atomic operation and is scalable; no heavyweight global locks were introduced.
- Performance: on uncontended paths the CAS succeeds immediately; on contention there is a retry loop but this is typical for atomic refcounts. Read-side remains lightweight compared to a mutex.
- Portability: implemented with C11 atomics where available, with sensible fallbacks for GCC/Clang and Windows Interlocked APIs.

How to verify (commands)
------------------------
# standard build + stress (should PASS repeatedly)
make clean && make asan
./tests/run.sh

# quick single-run (example)
./refcount_race 100000 8

# CI: run under ThreadSanitizer as an extra check (Linux/macOS)
make clean && make tsan
./refcount_race 200000 12

Notes
-----
- The patch preserves the original semantics: objects are freed when refcount reaches 0; readers may acquire and use objects while refcount > 0.
- No sleeps, no full-process locks, and no retries-as-fix were used.

If you'd like, I can add an explicit unit test that exercises the atomic acquire-under-free scenario and fails the build if any UAF is detected.