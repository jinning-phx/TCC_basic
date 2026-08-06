#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include <gem5/m5ops.h>

#define MAX_THREADS 16
#define TRANSACTIONS 32
#define WRITE_LINES 32

struct AlignedCounter {
    volatile uint64_t value;
    uint8_t padding[56];
} __attribute__((aligned(64)));

static struct AlignedCounter counters[MAX_THREADS][WRITE_LINES];
static pthread_barrier_t start_barrier;

static void *
worker(void *arg)
{
    const uintptr_t thread = (uintptr_t)arg;

    pthread_barrier_wait(&start_barrier);
    for (unsigned transaction = 0; transaction < TRANSACTIONS;
         ++transaction) {
        m5_tm_begin();
        for (unsigned line = 0; line < WRITE_LINES; ++line)
            counters[thread][line].value++;
        while (!m5_tm_commit())
            __asm__ volatile("pause" ::: "memory");
    }
    return NULL;
}

int
main(int argc, char **argv)
{
    const unsigned threads = argc == 2 ? strtoul(argv[1], NULL, 0) : 0;
    pthread_t workers[MAX_THREADS];

    if (threads < 2 || threads > MAX_THREADS) {
        fprintf(stderr, "usage: %s THREADS (2..%d)\n", argv[0], MAX_THREADS);
        return 2;
    }
    if (pthread_barrier_init(&start_barrier, NULL, threads) != 0)
        return 3;

    for (uintptr_t thread = 1; thread < threads; ++thread) {
        if (pthread_create(&workers[thread], NULL, worker,
                           (void *)thread) != 0)
            return 4;
    }
    worker((void *)(uintptr_t)0);
    for (unsigned thread = 1; thread < threads; ++thread)
        pthread_join(workers[thread], NULL);

    for (unsigned thread = 0; thread < threads; ++thread) {
        for (unsigned line = 0; line < WRITE_LINES; ++line) {
            if (counters[thread][line].value != TRANSACTIONS) {
                fprintf(stderr,
                        "FAIL: thread %u line %u value %llu expected %u\n",
                        thread, line,
                        (unsigned long long)counters[thread][line].value,
                        TRANSACTIONS);
                return 1;
            }
        }
    }

    printf("PASS: %u threads completed %u independent transactions each\n",
           threads, TRANSACTIONS);
    return 0;
}
