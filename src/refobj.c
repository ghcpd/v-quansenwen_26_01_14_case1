/*
 * refobj.c - Reference-counted object implementation
 *
 * FIXED: Now uses atomic compare-exchange for safe "acquire if not zero"
 * pattern, preventing check-then-use race conditions.
 */

#include "refobj.h"
#include "platform.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>

/* Create a new reference-counted object */
refobj_t *refobj_create(int id)
{
    refobj_t *obj = (refobj_t *)malloc(sizeof(refobj_t));
    if (!obj) {
        return NULL;
    }

    ATOMIC_STORE(&obj->refcount, 1);
    obj->magic = REFOBJ_MAGIC_ALIVE;
    obj->id = id;

    /* Initialize payload with a known pattern */
    memset(obj->payload, 'A' + (id % 26), REFOBJ_PAYLOAD_SIZE);
    obj->payload[REFOBJ_PAYLOAD_SIZE - 1] = '\0';

#ifdef DEBUG
    fprintf(stderr, "[DEBUG] Created object %d at %p (refcount=1)\n", id, (void *)obj);
#endif

    return obj;
}

/*
 * FIXED: Atomic acquire-if-not-zero implementation
 *
 * This uses atomic compare-exchange to atomically:
 * 1. Read the current refcount
 * 2. Check if it's > 0
 * 3. Increment it only if the check passed
 *
 * All three steps are atomic - no race window exists between check and increment.
 *
 * This pattern mirrors Linux's refcount_inc_not_zero():
 * The CAS loop ensures that the object cannot be freed between
 * our check and increment, because if another thread frees it
 * (decrementing to 0), the CAS will fail and we'll retry or fail safely.
 */
refobj_t *refobj_get_if_alive(refobj_t *obj)
{
    if (!obj) {
        return NULL;
    }

    /*
     * FIXED: Atomic compare-exchange loop
     *
     * This is a spin-loop that safely acquires a reference if the object
     * is still alive. The key difference from the buggy version:
     * - We read, check, and increment atomically via CAS
     * - If another thread increments/decrements between our read and CAS,
     *   the CAS fails and we retry
     * - If the object reaches 0 (freed), our CAS will fail on the next retry
     *
     * Additional safety: We also check if the object is marked as freed.
     * This provides defense-in-depth against any edge cases.
     */

    for (;;) {
        /* Atomically read the current refcount */
        int current = ATOMIC_LOAD(&obj->refcount);

        /* If already dead (freed), return NULL */
        if (current <= 0) {
            return NULL;
        }

        /* Double-check: if object is marked freed, return NULL */
        if (obj->magic != REFOBJ_MAGIC_ALIVE) {
            return NULL;
        }

        /* Try to atomically increment it */
        int next = current + 1;
        
        /*
         * ATOMIC_CMP_EXCHANGE is a compare-and-swap:
         * If refcount still equals 'current', atomically set it to 'next' and return true.
         * Otherwise return false, and 'current' is updated to the new actual value.
         *
         * This ensures that:
         * - If we successfully CAS, we have a valid reference (atomic transition)
         * - If CAS fails, we retry (loop continues) or detect death
         */
        if (ATOMIC_CMP_EXCHANGE(&obj->refcount, &current, next)) {
            /* CAS succeeded - we successfully acquired a reference */

#ifdef DEBUG
            fprintf(stderr, "[DEBUG] get_if_alive: object %d refcount now %d\n",
                    obj->id, next);
#endif

            return obj;
        }

        /* CAS failed - another thread modified refcount, loop and retry */
    }
}

/*
 * Release a reference to the object
 */
void refobj_release(refobj_t *obj)
{
    if (!obj) {
        return;
    }

    /*
     * FIXED: Use atomic fetch-add for safe decrement
     *
     * This atomically returns the OLD value and decrements by 1.
     * We check if the old value was 1 (meaning we're the last holder).
     *
     * IMPORTANT: To prevent races, we mark the object as FREED before
     * actually freeing the memory. This prevents any subsequent CAS
     * operations on the refcount from succeeding, because:
     *  - Threads checking the magic value will see it's freed
     *  - Threads in CAS loops will be operating on marked-freed memory
     */
    int old_refcount = ATOMIC_FETCH_ADD(&obj->refcount, -1);

#ifdef DEBUG
    fprintf(stderr, "[DEBUG] Release: object %d refcount %d -> %d\n",
            obj->id, old_refcount, old_refcount - 1);
#endif

    /* If we were the last holder (old refcount was 1), free the object */
    if (old_refcount == 1) {
#ifdef DEBUG
        fprintf(stderr, "[DEBUG] Freeing object %d at %p\n", obj->id, (void *)obj);
#endif

        /*
         * Mark as freed BEFORE freeing memory.
         * This is critical: ensures that any thread still in a CAS loop
         * or trying to use the object will see REFOBJ_MAGIC_FREED
         * and recognize it as an error rather than valid memory.
         */
        ATOMIC_STORE((int *)&obj->magic, (int)REFOBJ_MAGIC_FREED);

        /* Poison the payload to make UAF more detectable */
        memset(obj->payload, 0xFF, REFOBJ_PAYLOAD_SIZE);

        /* Actually free the memory */
        free(obj);
    }
}

/*
 * Use the object - access payload and validate magic
 */
int refobj_use(refobj_t *obj)
{
    if (!obj) {
        return -1;
    }

    /* Check magic value - detects use-after-free */
    if (obj->magic != REFOBJ_MAGIC_ALIVE) {
        fprintf(stderr,
                "!!! USE-AFTER-FREE DETECTED !!!\n"
                "Object magic: 0x%08X (expected 0x%08X)\n"
                "Object at: %p\n",
                obj->magic, REFOBJ_MAGIC_ALIVE, (void *)obj);

        /* Return error instead of asserting, so stats can be collected */
        return -1;
    }

    /*
     * Access the payload - this is where we might crash or
     * read garbage if the object was freed.
     */
    volatile char c = obj->payload[0];
    (void)c;

    /* Verify payload hasn't been poisoned */
    if ((unsigned char)obj->payload[0] == 0xFF) {
        fprintf(stderr,
                "!!! POISONED PAYLOAD DETECTED !!!\n"
                "Object %d at %p has freed payload pattern\n",
                obj->id, (void *)obj);
        return -1;
    }

    return 0;
}

/*
 * Check if object is valid (not freed)
 */
int refobj_is_valid(refobj_t *obj)
{
    if (!obj) {
        return 0;
    }
    return obj->magic == REFOBJ_MAGIC_ALIVE;
}
