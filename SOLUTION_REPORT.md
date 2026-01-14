SOLUTION REPORT
=================

1) Root cause (summary)
------------------------
- The bug is a classic check-then-use race in `refobj_get_if_alive()` (`src/refobj.c`).
- The function checked `refcount > 0` and then incremented `refcount` non-atomically.  A concurrent `refobj_release()` could decrement the counter to 0 and free the object in between the check and the increment — causing an increment and subsequent use on freed memory (UAF).

Files & locations:
- `src/refobj.c` — buggy `refobj_get_if_alive()` (check-then-use).  See the old comment block and implementation.
- `src/main.c` — reader/releaser threads demonstrate the interleaving that triggers UAF.

2) What I changed
------------------
- Implemented a production-quality "acquire if not zero" for the refcount using an atomic compare-and-exchange (CAS) loop.
  - `refobj_get_if_alive()` now performs an atomic increment only when the refcount is non-zero (no check-then-act window).
  - `refobj_release()` now atomically decrements (fetch_sub) and frees the object only when the previous value was 1.
- Converted the `refcount` field to an `ATOMIC_INT` for consistent atomic operations across platforms.
- Preserved API semantics and threading model; removed the race without adding coarse global locks.

3) Why this fixes the UAF
-------------------------
- The CAS-based "increment-if-not-zero" is atomic: either the increment happens when refcount > 0, or it fails because refcount reached 0.
- There is no window where a thread can observe refcount > 0 and then increment a counter that another thread has already decremented to 0 and freed.  Therefore a reader can never obtain a live reference to a freed object.

4) Trade-offs and notes
-----------------------
- Performance: the fix uses a tight atomic CAS loop (standard, low-overhead approach). Read-side remains lightweight and scalable.
- Portability: uses C11 atomics when available and GCC/Clang __atomic builtins as a fallback.
- Semantics preserved: objects are still freed exactly once when the last reference is released.

5) How to verify (commands)
---------------------------
- Build & run (default):
  make && ./tests/run.sh

- AddressSanitizer (recommended):
  make asan && ./tests/run.sh

- On Windows (MSYS/MinGW):
  make && tests\run.bat

6) Files changed
-----------------
- src/refobj.h  (refcount -> ATOMIC_INT)
- src/refobj.c  (atomic acquire-if-not-zero; atomic release)
- SOLUTION_REPORT.md (this document)
