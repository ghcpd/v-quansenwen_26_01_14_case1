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

    obj->refcount = ATOMIC_INIT(1);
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
 * Atomic get-if-alive implementation
 *
 * Uses compare-exchange to atomically check and increment refcount.
 * Prevents the race condition by ensuring the increment only happens
 * if refcount is still > 0 at the time of increment.
 *
 * Returns: obj if successfully acquired, NULL if object is "dead"
 */
refobj_t *refobj_get_if_alive(refobj_t *obj)
{
    if (!obj) {
        return NULL;
    }

    int expected = ATOMIC_LOAD(&obj->refcount);
    while (1) {
        if (expected <= 0) {
            return NULL;
        }
        int desired = expected + 1;
        if (ATOMIC_COMPARE_EXCHANGE_WEAK(&obj->refcount, &expected, desired)) {
            return obj;
        }
        /* expected was updated to current value, retry */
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

    /* Atomically decrement refcount and get old value */
    int old_refcount = ATOMIC_FETCH_ADD(&obj->refcount, -1);

#ifdef DEBUG
    fprintf(stderr, "[DEBUG] Release: object %d refcount %d -> %d\n",
            obj->id, old_refcount, old_refcount - 1);
#endif

    /* If refcount reached 0, free the object */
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
