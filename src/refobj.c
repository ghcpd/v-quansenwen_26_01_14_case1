/*
 * refobj.c - Reference-counted object implementation
 *
 * INTENTIONALLY BUGGY: Contains a check-then-use race condition.
 */

#include "refobj.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <assert.h>
#include <stdatomic.h>

/* Create a new reference-counted object */
refobj_t *refobj_create(int id)
{
    refobj_t *obj = (refobj_t *)malloc(sizeof(refobj_t));
    if (!obj) {
        return NULL;
    }

    atomic_init(&obj->refcount, 1);
    atomic_store(&obj->magic, REFOBJ_MAGIC_ALIVE);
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
 * Safe get-if-alive implementation
 *
 * Atomically increments refcount only if it is non-zero. This uses
 * a compare-exchange loop to avoid the check-then-use race where
 * an object could be freed between the check and the increment.
 */
refobj_t *refobj_get_if_alive(refobj_t *obj)
{
    if (!obj) {
        return NULL;
    }

    /* Try to increment the refcount only if non-zero */
    int old = atomic_load_explicit(&obj->refcount, memory_order_relaxed);
    while (old != 0) {
        int desired = old + 1;
        if (atomic_compare_exchange_weak_explicit(&obj->refcount, &old, desired,
                                                  memory_order_acquire, memory_order_relaxed)) {
#ifdef DEBUG
            fprintf(stderr, "[DEBUG] get_if_alive: object %d refcount now %d\n",
                    obj->id, desired);
#endif
            return obj;
        }
        /* old updated with latest value; loop */
    }

    return NULL;
}

/*
 * Release a reference to the object
 */
void refobj_release(refobj_t *obj)
{
    if (!obj) {
        return;
    }

    /* Atomically decrement refcount and check previous value */
    int prev = atomic_fetch_sub_explicit(&obj->refcount, 1, memory_order_acq_rel);

#ifdef DEBUG
    fprintf(stderr, "[DEBUG] Release: object %d refcount was %d -> %d\n",
            obj->id, prev, prev - 1);
#endif

    /* If prev == 1, we just dropped to zero and must free */
    if (prev == 1) {
#ifdef DEBUG
        fprintf(stderr, "[DEBUG] Freeing object %d at %p\n", obj->id, (void *)obj);
#endif

        /* Mark as freed before freeing (for detection) */
        atomic_store(&obj->magic, REFOBJ_MAGIC_FREED);

        /* Poison the payload to make UAF more detectable */
        memset(obj->payload, 0xFF, REFOBJ_PAYLOAD_SIZE);

        /* Ensure memory ordering: acquire fence to synchronize with any
         * successful acquire from refobj_get_if_alive() that saw prior state. */
        atomic_thread_fence(memory_order_acquire);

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
    uint32_t magic = atomic_load_explicit(&obj->magic, memory_order_acquire);
    if (magic != REFOBJ_MAGIC_ALIVE) {
        fprintf(stderr,
                "!!! USE-AFTER-FREE DETECTED !!!\n"
                "Object magic: 0x%08X (expected 0x%08X)\n"
                "Object at: %p\n",
                magic, REFOBJ_MAGIC_ALIVE, (void *)obj);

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
    return atomic_load_explicit(&obj->magic, memory_order_acquire) == REFOBJ_MAGIC_ALIVE;
}
