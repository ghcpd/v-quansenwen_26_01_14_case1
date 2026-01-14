/*
 * main.c - Multi-threaded stress test for refcount race condition
 *
 * This program spawns multiple threads to stress-test the refcount
 * implementation and verify it correctly handles concurrent access.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "refobj.h"

/* Configuration */
#define DEFAULT_ITERATIONS    10000
#define DEFAULT_NUM_READERS   4

/* Shared state */
typedef struct {
    refobj_t *obj;                    /* The shared object */
    platform_mutex_t obj_lock;        /* Lock for object pointer */
    ATOMIC_INT start_flag;            /* Synchronization flag */
    ATOMIC_INT stop_flag;             /* Stop signal */
    ATOMIC_LONG uaf_detected;         /* UAF detection counter */
    ATOMIC_LONG successful_uses;      /* Successful use counter */
    ATOMIC_LONG failed_gets;          /* Failed get_if_alive counter */
    int iterations;                   /* Number of iterations */
} shared_state_t;

/* Thread arguments */
typedef struct {
    shared_state_t *state;
    int thread_id;
} thread_args_t;

/*
 * Reader thread function
 *
 * Repeatedly tries to get the object and use it.
 * The buggy get_if_alive pattern creates a race window.
 */
PLATFORM_THREAD_RETURN reader_thread(void *arg)
{
    thread_args_t *args = (thread_args_t *)arg;
    shared_state_t *state = args->state;
    int tid = args->thread_id;

    /* Wait for start signal */
    while (!ATOMIC_LOAD(&state->start_flag)) {
        /* Spin wait */
    }

#ifdef DEBUG
    fprintf(stderr, "[Reader %d] Started\n", tid);
#endif

    while (!ATOMIC_LOAD(&state->stop_flag)) {
        refobj_t *obj = NULL;

        /* Get the shared object pointer */
        platform_mutex_lock(&state->obj_lock);
        obj = state->obj;
        platform_mutex_unlock(&state->obj_lock);

        if (!obj) {
            ATOMIC_FETCH_ADD(&state->failed_gets, 1);
            continue;
        }

        /*
         * SAFE PATTERN (after fix):
         * Try to get a reference using atomic get_if_alive.
         * Returns NULL if object is being freed, otherwise atomically
         * increments refcount without a race window.
         */
        refobj_t *acquired = refobj_get_if_alive(obj);

        if (acquired) {
            /*
             * We have a valid reference acquired atomically.
             * The object cannot be freed until we release it.
             */

            /* Use the object safely */
            int result = refobj_use(acquired);

            if (result != 0) {
                ATOMIC_FETCH_ADD(&state->uaf_detected, 1);
                fprintf(stderr, "[Reader %d] UAF detected during use!\n", tid);
            } else {
                ATOMIC_FETCH_ADD(&state->successful_uses, 1);
            }

            /* Release our reference */
            refobj_release(acquired);
        } else {
            ATOMIC_FETCH_ADD(&state->failed_gets, 1);
        }

        /* Small delay to vary timing */
        for (volatile int i = 0; i < 50; i++) { }
    }

#ifdef DEBUG
    fprintf(stderr, "[Reader %d] Finished\n", tid);
#endif

    return PLATFORM_THREAD_RETURN_VALUE;
}

/*
 * Releaser thread function
 *
 * Periodically releases and recreates the shared object.
 * This causes the object to be freed while readers may be using it.
 */
PLATFORM_THREAD_RETURN releaser_thread(void *arg)
{
    thread_args_t *args = (thread_args_t *)arg;
    shared_state_t *state = args->state;
    int iterations = state->iterations;

#ifdef DEBUG
    fprintf(stderr, "[Releaser] Waiting for start...\n");
#endif

    /* Wait for start signal */
    while (!ATOMIC_LOAD(&state->start_flag)) {
        /* Spin wait */
    }

#ifdef DEBUG
    fprintf(stderr, "[Releaser] Started with %d iterations\n", iterations);
#endif

    for (int i = 0; i < iterations && !ATOMIC_LOAD(&state->stop_flag); i++) {
        refobj_t *old_obj = NULL;
        refobj_t *new_obj = NULL;

        /* Create new object */
        new_obj = refobj_create(i);
        if (!new_obj) {
            fprintf(stderr, "[Releaser] Failed to create object %d\n", i);
            continue;
        }

        /* Swap in the new object */
        platform_mutex_lock(&state->obj_lock);
        old_obj = state->obj;
        state->obj = new_obj;
        platform_mutex_unlock(&state->obj_lock);
        /*
         * Release the old object.
         *
         * SAFE (after fix): The atomic get_if_alive ensures readers cannot
         * be in a race window. Either they successfully incremented before
         * this release (keeping object alive), or they see refcount=0 and
         * get NULL, preventing use-after-free.
         */
        if (old_obj) {
            refobj_release(old_obj);
        }

        /* Small delay to let readers interact */
        for (volatile int j = 0; j < 100; j++) { }
    }

    /* Signal stop */
    ATOMIC_STORE(&state->stop_flag, 1);

#ifdef DEBUG
    fprintf(stderr, "[Releaser] Finished, signaling stop\n");
#endif

    return PLATFORM_THREAD_RETURN_VALUE;
}

/*
 * Print usage information
 */
void print_usage(const char *progname)
{
    fprintf(stderr, "Usage: %s [iterations] [num_readers]\n", progname);
    fprintf(stderr, "\n");
    fprintf(stderr, "Arguments:\n");
    fprintf(stderr, "  iterations   Number of object create/release cycles (default: %d)\n",
            DEFAULT_ITERATIONS);
    fprintf(stderr, "  num_readers  Number of reader threads (default: %d)\n",
            DEFAULT_NUM_READERS);
    fprintf(stderr, "\n");
    fprintf(stderr, "Examples:\n");
    fprintf(stderr, "  %s              # Run with defaults\n", progname);
    fprintf(stderr, "  %s 100000 8     # 100k iterations, 8 readers\n", progname);
}

int main(int argc, char *argv[])
{
    int iterations = DEFAULT_ITERATIONS;
    int num_readers = DEFAULT_NUM_READERS;

    /* Parse arguments */
    if (argc >= 2) {
        if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        }
        iterations = atoi(argv[1]);
        if (iterations <= 0) {
            fprintf(stderr, "Invalid iterations: %s\n", argv[1]);
            return 1;
        }
    }
    if (argc >= 3) {
        num_readers = atoi(argv[2]);
        if (num_readers <= 0 || num_readers > 64) {
            fprintf(stderr, "Invalid num_readers: %s (must be 1-64)\n", argv[2]);
            return 1;
        }
    }

    printf("==============================================\n");
    printf("  Refcount Stress Test (FIXED)\n");
    printf("==============================================\n");
    printf("Iterations:     %d\n", iterations);
    printf("Reader threads: %d\n", num_readers);
    printf("----------------------------------------------\n");
    printf("This test verifies atomic refcount operations\n");
    printf("prevent use-after-free under heavy concurrent\n");
    printf("load. Should consistently pass.\n");
    printf("----------------------------------------------\n\n");

    /* Initialize shared state */
    shared_state_t state;
    state.obj = NULL;
    platform_mutex_init(&state.obj_lock);
    state.start_flag = ATOMIC_INIT(0);
    state.stop_flag = ATOMIC_INIT(0);
    state.uaf_detected = ATOMIC_INIT(0);
    state.successful_uses = ATOMIC_INIT(0);
    state.failed_gets = ATOMIC_INIT(0);
    state.iterations = iterations;

    /* Create initial object */
    state.obj = refobj_create(-1);
    if (!state.obj) {
        fprintf(stderr, "Failed to create initial object\n");
        return 1;
    }

    /* Allocate thread arrays */
    platform_thread_t *readers = calloc(num_readers, sizeof(platform_thread_t));
    thread_args_t *reader_args = calloc(num_readers, sizeof(thread_args_t));
    if (!readers || !reader_args) {
        fprintf(stderr, "Failed to allocate thread arrays\n");
        return 1;
    }

    platform_thread_t releaser;
    thread_args_t releaser_args;
    releaser_args.state = &state;
    releaser_args.thread_id = 0;

    /* Create reader threads */
    for (int i = 0; i < num_readers; i++) {
        reader_args[i].state = &state;
        reader_args[i].thread_id = i;
        if (platform_thread_create(&readers[i], reader_thread, &reader_args[i]) != 0) {
            fprintf(stderr, "Failed to create reader thread %d\n", i);
            return 1;
        }
    }

    /* Create releaser thread */
    if (platform_thread_create(&releaser, releaser_thread, &releaser_args) != 0) {
        fprintf(stderr, "Failed to create releaser thread\n");
        return 1;
    }

    printf("Starting stress test...\n");
    fflush(stdout);

    /* Start all threads simultaneously */
    double start_time = platform_get_time_seconds();
    ATOMIC_STORE(&state.start_flag, 1);

    /* Wait for releaser to finish */
    platform_thread_join(releaser);

    /* Wait for all readers to finish */
    for (int i = 0; i < num_readers; i++) {
        platform_thread_join(readers[i]);
    }

    double end_time = platform_get_time_seconds();

    /* Calculate elapsed time */
    double elapsed = end_time - start_time;

    /* Clean up final object */
    if (state.obj) {
        refobj_release(state.obj);
    }

    /* Print results */
    printf("\n");
    printf("==============================================\n");
    printf("  Results\n");
    printf("==============================================\n");
    printf("Elapsed time:     %.3f seconds\n", elapsed);
    printf("Successful uses:  %ld\n", (long)ATOMIC_LOAD(&state.successful_uses));
    printf("Failed gets:      %ld\n", (long)ATOMIC_LOAD(&state.failed_gets));
    printf("UAF detected:     %ld\n", (long)ATOMIC_LOAD(&state.uaf_detected));
    printf("----------------------------------------------\n");

    long uaf = (long)ATOMIC_LOAD(&state.uaf_detected);
    if (uaf > 0) {
        printf("STATUS: FAILURE - Use-after-free detected!\n");
        printf("\nUnexpected: The fix should prevent UAF.\n");
        printf("This may indicate a remaining bug or corrupted state.\n");
    } else {
        printf("STATUS: SUCCESS - No UAF detected!\n");
        printf("\nThe atomic refcount operations successfully\n");
        printf("prevented race conditions under stress.\n");
        printf("\nTo verify robustness, try more stress:\n");
        printf("  - More iterations: %s 100000 %d\n", argv[0], num_readers);
        printf("  - More readers:    %s %d 16\n", argv[0], iterations);
        printf("  - Build with ASan: make clean && make asan\n");
    }
    printf("==============================================\n");

    /* Cleanup */
    free(readers);
    free(reader_args);
    platform_mutex_destroy(&state.obj_lock);

    return uaf > 0 ? 1 : 0;
}
