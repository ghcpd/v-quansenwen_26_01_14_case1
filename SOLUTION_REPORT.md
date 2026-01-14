SOLUTION REPORT
=================

Summary
-------
- Root cause: a classic check-then-use race in `refobj_get_if_alive()` where a non-atomic
  `if (refcount > 0) { refcount++; }` allows a concurrent release to drop the refcount to 0
  and free the object between the check and increment, leading to use-after-free (UAF).
- Files changed:
  - `src/refobj.h`
  - `src/refobj.c`
  - `README.md` (documentation update)
  - `tests/verify_fixed.sh` (helper script)

What I changed
--------------
1. Converted `refcount` to an atomic (`atomic_int`) and `magic` to `atomic_uint`.
2. Implemented `refobj_get_if_alive()` as an atomic compare-exchange loop that
   increments the refcount only if it was non-zero ("acquire if not zero").
3. Updated `refobj_release()` to use `atomic_fetch_sub` and free the object
   only when the previous value was 1; used memory fences to preserve ordering.
4. Kept public APIs and semantics unchanged (same function names and behaviors).
5. Added `tests/verify_fixed.sh` to build with ASan and run the stress harness.

Why this fixes the UAF
----------------------
- The previous implementation allowed this interleaving:
    1) Reader observes `refcount > 0`.
    2) Releaser decrements to 0 and frees object.
    3) Reader increments the freed object's refcount and proceeds to use it.

- The new `refobj_get_if_alive()` uses `atomic_compare_exchange` to ensure that
  the increment is performed atomically only if the refcount was non-zero at the
  time of the increment. That eliminates the window where a concurrent thread
  can decrement to zero and free the object.

- We also use acquire/release fences so that the reader that successfully
  acquires a reference observes correct initialization of the object's fields,
  and the final releasing thread synchronizes properly before freeing.

Trade-offs and notes
--------------------
- Performance: The change uses a compare-exchange loop for the atomic "acquire-if-not-zero"
  operation. This is standard practice (Linux's `refcount_inc_not_zero()` has similar behavior)
  and keeps read-side usage light (no global lock is introduced).
- Portability: Implementation uses C11 atomics (`<stdatomic.h>`). The project already
  targets C11 and the `platform.h` has fallbacks for older compilers; most modern
  toolchains used for testing support C11 atomics.
- Correctness: This fix addresses the genuine race; there are no sleeping/retry hacks
  or removal of concurrency.

How to verify
-------------
(Commands to run locally)

# Build with ASan and run the stress harness
make clean && make asan && ITERATIONS=50000 READERS=8 RUNS=5 ./tests/run.sh

# Or use the helper script that builds and runs a verification harness
./tests/verify_fixed.sh

If the fix is correct, the stress harness should report "PASS" on all runs and
`./tests/run.sh` should exit with status 0 reliably under sane parameters.

Developer Notes
---------------
- The public API and behavior remain unchanged; existing callers don't need to be
  modified beyond using the safer `refobj_get_if_alive()` which now is atomic.
- See in-code comments in `src/refobj.c` for more low-level rationale and memory-order choices.
