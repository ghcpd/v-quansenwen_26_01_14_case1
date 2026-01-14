#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <stdatomic.h>

#define NUM_THREADS 32
#define NUM_OPERATIONS 100000

atomic_int counter = 0;

void *increment_thread(void *arg) {
    for (int i = 0; i < NUM_OPERATIONS; i++) {
        int expected = atomic_load(&counter);
        int desired;
        do {
            desired = expected + 1;
        } while (!atomic_compare_exchange_strong(&counter, &expected, desired));
    }
    return NULL;
}

void *decrement_thread(void *arg) {
    for (int i = 0; i < NUM_OPERATIONS; i++) {
        atomic_fetch_sub(&counter, 1);
    }
    return NULL;
}

int main() {
    pthread_t threads[NUM_THREADS];
    
    // Create incrementer threads
    for (int i = 0; i < NUM_THREADS / 2; i++) {
        pthread_create(&threads[i], NULL, increment_thread, NULL);
    }
    
    // Create decrementer threads  
    for (int i = NUM_THREADS / 2; i < NUM_THREADS; i++) {
        pthread_create(&threads[i], NULL, decrement_thread, NULL);
    }
    
    // Wait for all threads
    for (int i = 0; i < NUM_THREADS; i++) {
        pthread_join(threads[i], NULL);
    }
    
    printf("Final counter value: %d\n", atomic_load(&counter));
    printf("Expected: 0 (equal increments and decrements)\n");
    
    if (atomic_load(&counter) == 0) {
        printf("PASS: Atomic operations working correctly\n");
        return 0;
    } else {
        printf("FAIL: Atomic operations failed\n");
        return 1;
    }
}
