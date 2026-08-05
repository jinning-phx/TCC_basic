#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
#include "m5op.h"

static volatile uint64_t shared_value = 1;
static int signal_pipe[2];
static volatile uint64_t worker_aborted = 0;

static void *worker(void *unused)
{
    volatile uint64_t delay;
    uint64_t seen;
    m5_tm_begin();
    seen = shared_value;
    if (write(signal_pipe[1], "x", 1) != 1) return (void *)1;
    for (delay = 0; delay < 200000; ++delay)
        __asm__ volatile("" ::: "memory");
    shared_value = seen + 10;
    if (!m5_tm_commit())
        __atomic_store_n(&worker_aborted, 1, __ATOMIC_RELEASE);
    return 0;
}

int main(void)
{
    pthread_t thread;
    volatile uint64_t delay;
    char ready;
    if (pipe(signal_pipe) != 0) return 1;
    if (pthread_create(&thread, 0, worker, 0) != 0)
        return 2;
    if (read(signal_pipe[0], &ready, 1) != 1) return 5;
    for (delay = 0; delay < 1000; ++delay)
        __asm__ volatile("" ::: "memory");
    m5_tm_begin();
    shared_value = 5;
    if (!m5_tm_commit())
        return 3;
    pthread_join(thread, 0);
    if (!worker_aborted || shared_value != 5) {
        printf("FAIL: conflict abort=%llu value=%llu\n",
               (unsigned long long)worker_aborted,
               (unsigned long long)shared_value);
        return 4;
    }
    puts("PASS: remote TCC commit aborted conflicting shared-memory thread");
    return 0;
}
