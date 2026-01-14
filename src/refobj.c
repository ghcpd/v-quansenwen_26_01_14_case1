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
 * Atomic, safe get-if-alive implementation
 *
 * Uses an acquire-if-not-zero pattern (compare-and-swap loop) so that
 * a thread can only increment the refcount if the current value is > 0.
 * This eliminates the classic check-then-use race window.
 */
static int refcount_inc_not_zero(ATOMIC_INT *ref)
{
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__STDC_NO_ATOMICS__)
    int old = atomic_load(ref);
    while (old != 0) {
        int expected = old;
        if (atomic_compare_exchange_weak(ref, &expected, old + 1))
            return 1;
        old = expected;
    }
    return 0;
#elif defined(_WIN32)
    /* Windows: InterlockedCompareExchange operates on LONG */
    long old = InterlockedCompareExchange((volatile long *)ref, 0, 0);
    while (old != 0) {
        long prev = InterlockedCompareExchange((volatile long *)ref, old + 1, old);
        if (prev == old)
            return 1;
        old = InterlockedCompareExchange((volatile long *)ref, 0, 0);
    }
    return 0;
#else
    int old = __atomic_load_n(ref, __ATOMIC_SEQ_CST);
    while (old != 0) {
        if (__atomic_compare_exchange_n(ref, &old, old + 1, false,
                                        __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
            return 1;
        /* __atomic_compare_exchange_n updates 'old' with current value */
    }
    return 0;
#endif
}

refobj_t *refobj_get_if_alive(refobj_t *obj)
{
    if (!obj)
        return NULL;

    /* Try to increment refcount only if it is not zero */
    if (refcount_inc_not_zero(&obj->refcount)) {
#ifdef DEBUG
        int rc = atomic_load(&obj->refcount);
        fprintf(stderr, "[DEBUG] get_if_alive: object %d refcount now %d\n",
                obj->id, rc);
#endif
        return obj;
    }

    return NULL;
}

/*
 * Release a reference to the object (atomic decrement-and-test)
 */
void refobj_release(refobj_t *obj)
{
    if (!obj)
        return;

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L && !defined(__STDC_NO_ATOMICS__)
    int old = atomic_fetch_sub(&obj->refcount, 1);
    if (old <= 0) {
        /* Programmer error: releasing more than acquired */
        fprintf(stderr, "[ERROR] refobj_release: refcount underflow (%d)\n", old);
        abort();
    }
    if (old == 1) {
#ifdef DEBUG
        fprintf(stderr, "[DEBUG] Freeing object %d at %p\n", obj->id, (void *)obj);
#endif
        obj->magic = REFOBJ_MAGIC_FREED;
        memset(obj->payload, 0xFF, REFOBJ_PAYLOAD_SIZE);
        free(obj);
    }
#elif defined(_WIN32)
    long newv = InterlockedDecrement((volatile long *)&obj->refcount);
    if (newv < 0) {
        fprintf(stderr, "[ERROR] refobj_release: refcount underflow (new=%ld)\n", newv);
        abort();
    }
    if (newv == 0) {
#ifdef DEBUG
        fprintf(stderr, "[DEBUG] Freeing object %d at %p\n", obj->id, (void *)obj);
#endif
        obj->magic = REFOBJ_MAGIC_FREED;
        memset(obj->payload, 0xFF, REFOBJ_PAYLOAD_SIZE);
        free(obj);
    }
#else
    int newv = __atomic_sub_fetch(&obj->refcount, 1, __ATOMIC_SEQ_CST);
    if (newv < 0) {
        fprintf(stderr, "[ERROR] refobj_release: refcount underflow (new=%d)\n", newv);
        abort();
    }
    if (newv == 0) {
#ifdef DEBUG
        fprintf(stderr, "[DEBUG] Freeing object %d at %p\n", obj->id, (void *)obj);
#endif
        obj->magic = REFOBJ_MAGIC_FREED;
        memset(obj->payload, 0xFF, REFOBJ_PAYLOAD_SIZE);
        free(obj);
    }
#endif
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
