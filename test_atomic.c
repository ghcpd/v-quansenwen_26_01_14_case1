#include <stdio.h>
#include <stdatomic.h>

int main() {
    printf("__STDC_VERSION__ = %ld\n", (long)__STDC_VERSION__);
    #ifdef _Atomic
    printf("_Atomic is defined\n");
    #endif
    atomic_int x = 5;
    int expected = 5;
    if (atomic_compare_exchange_strong(&x, &expected, 6)) {
        printf("CAS succeeded\n");
    }
    return 0;
}
