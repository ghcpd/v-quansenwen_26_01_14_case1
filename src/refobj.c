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

/* Create a new reference-counted object */
refobj_t *refobj_create(int id)
{
    refobj_t *obj = (refobj_t *)malloc(sizeof(refobj_t));
    if (!obj) {
        return NULL;
    }

    obj->refcount = 1;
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
 * BUGGY get-if-alive implementation
 *
 * The race condition:
 *   1. Thread A reads refcount and sees > 0
 *   2. Thread B decrements refcount to 0 and frees object
 *   3. Thread A increments refcount of freed memory (UAF!)
 *
 * Correct implementation would use atomic compare-exchange.
 */
refobj_t *refobj_get_if_alive(refobj_t *obj)
{
    if (!obj) {
        return NULL;
    }

    /*
     * BUG: Non-atomic check-then-act pattern
     *
     * There is a race window between checking refcount > 0
     * and incrementing it. Another thread can decrement to 0
     * and free the object during this window.
     */

    /* Step 1: Check if object appears alive */
    if (obj->refcount > 0) {
        /*
         * RACE WINDOW HERE!
         *
         * Between the check above and the increment below,
         * another thread can:
         *   - Decrement refcount to 0
         *   - Free the object
         *
         * Then our increment operates on freed memory.
         */

        /* Small spin to widen the race window */
        volatile int spin = 0;
        for (int i = 0; i < 100; i++) {
            spin += i;
        }
        (void)spin;

        /* Step 2: Increment refcount (may be operating on freed memory!) */
        obj->refcount++;

#ifdef DEBUG
        fprintf(stderr, "[DEBUG] get_if_alive: object %d refcount now %d\n",
                obj->id, obj->refcount);
#endif

        return obj;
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

    /* Decrement refcount */
    int old_refcount = obj->refcount;
    obj->refcount--;

#ifdef DEBUG
    fprintf(stderr, "[DEBUG] Release: object %d refcount %d -> %d\n",
            obj->id, old_refcount, obj->refcount);
#endif
    (void)old_refcount;

    /* If refcount reached 0, free the object */
    if (obj->refcount == 0) {
#ifdef DEBUG
        fprintf(stderr, "[DEBUG] Freeing object %d at %p\n", obj->id, (void *)obj);
#endif

        /* Mark as freed before freeing (for detection) */
        obj->magic = REFOBJ_MAGIC_FREED;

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
