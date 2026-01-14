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

    /* Initialize atomic refcount to 1 */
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
     * Correct implementation: atomic 'increment if not zero'.
     * Use a compare-exchange loop so that we cannot
     * increment a refcount that has reached zero.
     */

    /* Load current refcount */
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__STDC_NO_ATOMICS__)
    atomic_int expected = ATOMIC_LOAD(&obj->refcount);
    while (expected != 0) {
        if (atomic_compare_exchange_weak((atomic_int *)&obj->refcount, &expected, expected + 1)) {
            /* Successfully acquired a reference */
#ifdef DEBUG
            fprintf(stderr, "[DEBUG] get_if_alive: object %d refcount now %d\n",
                    obj->id, ATOMIC_LOAD(&obj->refcount));
#endif
            return obj;
        }
        /* expected updated by compare_exchange - try again */
    }
#else
    int expected = ATOMIC_LOAD(&obj->refcount);
    while (expected != 0) {
        if (__atomic_compare_exchange_n(&obj->refcount, &expected, expected + 1,
                                        false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
#ifdef DEBUG
            fprintf(stderr, "[DEBUG] get_if_alive: object %d refcount now %d\n",
                    obj->id, ATOMIC_LOAD(&obj->refcount));
#endif
            return obj;
        }
        /* __atomic_compare_exchange_n updates 'expected' on failure */
    }
#endif

    /* Object is already dead (refcount == 0) */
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

    /* Atomically decrement refcount and observe the previous value */
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__STDC_NO_ATOMICS__)
    int old_refcount = atomic_fetch_sub((atomic_int *)&obj->refcount, 1);
#else
    int old_refcount = __atomic_fetch_sub(&obj->refcount, 1, __ATOMIC_SEQ_CST);
#endif

#ifdef DEBUG
    fprintf(stderr, "[DEBUG] Release: object %d refcount %d -> %d\n",
            obj->id, old_refcount, ATOMIC_LOAD(&obj->refcount));
#endif
    (void)old_refcount;

    /* If refcount reached 0 (old_refcount was 1), free the object */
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
