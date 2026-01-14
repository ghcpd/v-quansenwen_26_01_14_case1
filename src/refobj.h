/*
 * refobj.h - Reference-counted object with intentional race condition
 *
 * This header defines a refcounted object that demonstrates a classic
 * check-then-use race condition bug.
 */

#ifndef REFOBJ_H
#define REFOBJ_H

#include "platform.h"    /* for ATOMIC_INT and helpers */
#include <stdint.h>
#include <stddef.h>

/* Magic value to detect use-after-free */
#define REFOBJ_MAGIC_ALIVE  0xDEADBEEF
#define REFOBJ_MAGIC_FREED  0xFEEDFACE

/* Payload size for the object */
#define REFOBJ_PAYLOAD_SIZE 64

/*
 * Reference-counted object structure
 *
 * Fields:
 *   refcount - Reference counter (uses atomic type so callers can
 *              safely perform atomic acquire-if-not-zero and release)
 *   magic    - Canary value to detect use-after-free
 *   payload  - Data buffer that can be corrupted on UAF
 *   id       - Object identifier for debugging
 */
typedef struct refobj {
    ATOMIC_INT refcount;                /* Reference count (atomic) */
    volatile uint32_t magic;            /* Magic canary value */
    char payload[REFOBJ_PAYLOAD_SIZE];  /* Data payload */
    int id;                             /* Object ID for debugging */
} refobj_t;

/*
 * Create a new reference-counted object
 *
 * Returns: Pointer to new object with refcount=1, or NULL on failure
 */
refobj_t *refobj_create(int id);

/*
 * Increment reference count
 *
 * This is the BUGGY "get-if-alive" pattern:
 *   - Checks if refcount > 0
 *   - If so, increments and returns the object
 *   - Race window exists between check and increment!
 *
 * Returns: obj if successfully acquired, NULL if object is "dead"
 */
refobj_t *refobj_get_if_alive(refobj_t *obj);

/*
 * Release a reference to the object
 *
 * Decrements refcount. If it reaches 0, frees the object.
 */
void refobj_release(refobj_t *obj);

/*
 * Use the object (read/validate payload)
 *
 * Checks magic value and accesses payload.
 * Will detect use-after-free if magic is corrupted.
 *
 * Returns: 0 on success, -1 on detected corruption
 */
int refobj_use(refobj_t *obj);

/*
 * Validate object is alive (checks magic)
 *
 * Returns: 1 if valid, 0 if corrupted/freed
 */
int refobj_is_valid(refobj_t *obj);

#endif /* REFOBJ_H */
