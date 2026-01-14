/*
 * refobj.c - Reference-counted object implementation
 *
 * FIXED: Uses atomic operations to prevent check-then-use race condition.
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
 * FIXED get-if-alive implementation
 *
 * Uses atomic compare-exchange (similar to Linux's refcount_inc_not_zero):
 *   1. Load current refcount atomically
 *   2. If zero, return NULL (object is dead/being freed)
 *   3. If non-zero, try to increment atomically via CAS
 *   4. If CAS fails (concurrent modification), retry
 *
 * This eliminates the race window by making check-and-increment atomic.
 */
refobj_t *refobj_get_if_alive(refobj_t *obj)
{
    if (!obj) {
        return NULL;
    }

    /*
     * Atomic increment-if-not-zero loop
     *
     * This pattern ensures that we only increment if refcount > 0,
     * and the check+increment happen atomically without a race window.
     */
    int expected = ATOMIC_LOAD(&obj->refcount);
    
    while (expected > 0) {
        /*
         * Try to atomically increment refcount from 'expected' to 'expected+1'
         *
         * ATOMIC_COMPARE_EXCHANGE_WEAK does:
         *   if (*refcount == expected) {
         *       *refcount = expected + 1;
         *       return true;
         *   } else {
         *       expected = *refcount;  // Update expected with current value
         *       return false;
         *   }
         *
         * All of the above happens atomically, so no race window exists.
         */
        if (ATOMIC_COMPARE_EXCHANGE_WEAK(&obj->refcount, &expected, expected + 1)) {
            /* Success! We atomically incremented refcount from >0 */
#ifdef DEBUG
            fprintf(stderr, "[DEBUG] get_if_alive: object %d refcount now %d\n",
                    obj->id, expected + 1);
#endif
            return obj;
        }
        
        /*
         * CAS failed because another thread modified refcount concurrently.
         * 'expected' now contains the current value, so we loop and retry.
         * If refcount became 0, the while condition will fail and we return NULL.
         */
    }

    /* Refcount was 0, object is dead or being freed */
    return NULL;
}

/*
 * Release a reference to the object
 *
 * Uses atomic decrement to ensure thread-safe refcount updates.
 */
void refobj_release(refobj_t *obj)
{
    if (!obj) {
        return;
    }

    /*
     * Atomically decrement refcount and get the OLD value
     *
     * ATOMIC_FETCH_SUB returns the value BEFORE the subtraction,
     * so if it returns 1, refcount is now 0 and we should free.
     */
    int old_refcount = ATOMIC_FETCH_SUB(&obj->refcount, 1);

#ifdef DEBUG
    fprintf(stderr, "[DEBUG] Release: object %d refcount %d -> %d\n",
            obj->id, old_refcount, old_refcount - 1);
#endif

    /* If old refcount was 1, it's now 0 and we should free the object */
    if (old_refcount == 1) {
#ifdef DEBUG
        fprintf(stderr, "[DEBUG] Freeing object %d at %p\n", obj->id, (void *)obj);
#endif

        /* Mark as freed before freeing (for detection) */
        obj->magic = REFOBJ_MAGIC_FREED;

        /* Poison the payload to make UAF more detectable */
        memset(obj->payload, 0xFF, REFOBJ_PAYLOAD_SIZE);

        /* Actually free the memory */
        free(obj);
    } else if (old_refcount <= 0) {
        /* This should never happen - indicates a double-free bug */
        fprintf(stderr, "[ERROR] Double-free detected: object %d had refcount %d\n",
                obj->id, old_refcount);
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
