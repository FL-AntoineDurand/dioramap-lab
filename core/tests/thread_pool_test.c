// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#define _POSIX_C_SOURCE 200809L

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "v3/thread_pool.h"

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            g_failed++;                                                                            \
        }                                                                                          \
    } while (0)

// ----------------------------------------------------------------------------

static atomic_uint g_counter;

static void increment_work(void* arg) {
    (void)arg;
    atomic_fetch_add_explicit(&g_counter, 1, memory_order_relaxed);
}

static void test_basic_submit(void) {
    atomic_store_explicit(&g_counter, 0, memory_order_relaxed);
    thread_pool_t* p = pool_create(4, 16);
    CHECK(p != NULL);
    CHECK(pool_size(p) == 4);

    for (int i = 0; i < 100; i++) {
        CHECK(pool_submit(p, increment_work, NULL) == 0);
    }
    pool_shutdown(p); // drains before returning
    CHECK(atomic_load_explicit(&g_counter, memory_order_acquire) == 100);
    pool_destroy(p);
}

static void test_shutdown_rejects_submit(void) {
    thread_pool_t* p = pool_create(2, 4);
    pool_shutdown(p);
    CHECK(pool_submit(p, increment_work, NULL) == -1);
    pool_destroy(p);
}

static void test_double_shutdown_and_destroy(void) {
    thread_pool_t* p = pool_create(2, 4);
    pool_shutdown(p);
    pool_shutdown(p); // no-op
    pool_destroy(p);  // also safe after shutdown
}

static void test_destroy_without_shutdown(void) {
    thread_pool_t* p = pool_create(2, 4);
    // Skip shutdown intentionally; destroy should cover.
    pool_destroy(p);
}

static void test_invalid_args(void) {
    CHECK(pool_create(0, 4) == NULL);
    CHECK(pool_create(4, 0) == NULL);
    CHECK(pool_submit(NULL, increment_work, NULL) == -1);

    thread_pool_t* p = pool_create(2, 4);
    CHECK(pool_submit(p, NULL, NULL) == -1);
    pool_destroy(p);
}

// Submit 10 slow jobs through a pool with 1 worker + queue capacity 2.
// Exercises the "submit blocks when full" path.
static void slow_work(void* arg) {
    (void)arg;
    struct timespec ts = {.tv_nsec = 1000000}; // 1 ms
    nanosleep(&ts, NULL);
    atomic_fetch_add_explicit(&g_counter, 1, memory_order_relaxed);
}

static void test_submit_blocks_when_full(void) {
    atomic_store_explicit(&g_counter, 0, memory_order_relaxed);
    thread_pool_t* p = pool_create(1, 2);
    for (int i = 0; i < 10; i++) {
        CHECK(pool_submit(p, slow_work, NULL) == 0);
    }
    pool_shutdown(p);
    CHECK(atomic_load_explicit(&g_counter, memory_order_acquire) == 10);
    pool_destroy(p);
}

// ----------------------------------------------------------------------------
// Stress: multiple submitters racing into a single pool.
// ----------------------------------------------------------------------------

#define STRESS_N_SUBMITTERS 4
#define STRESS_WORK_PER_SUBMITTER 1000

typedef struct {
    thread_pool_t* pool;
} submitter_arg_t;

static void* submitter_thread(void* arg) {
    submitter_arg_t* sa = (submitter_arg_t*)arg;
    for (int i = 0; i < STRESS_WORK_PER_SUBMITTER; i++) {
        if (pool_submit(sa->pool, increment_work, NULL) != 0) {
            break;
        }
    }
    return NULL;
}

static void test_stress(void) {
    atomic_store_explicit(&g_counter, 0, memory_order_relaxed);
    thread_pool_t* p = pool_create(4, 32);
    pthread_t submitters[STRESS_N_SUBMITTERS];
    submitter_arg_t args[STRESS_N_SUBMITTERS];
    for (int i = 0; i < STRESS_N_SUBMITTERS; i++) {
        args[i].pool = p;
        CHECK(pthread_create(&submitters[i], NULL, submitter_thread, &args[i]) == 0);
    }
    for (int i = 0; i < STRESS_N_SUBMITTERS; i++) {
        pthread_join(submitters[i], NULL);
    }
    pool_shutdown(p);
    CHECK(atomic_load_explicit(&g_counter, memory_order_acquire) ==
          STRESS_N_SUBMITTERS * STRESS_WORK_PER_SUBMITTER);
    pool_destroy(p);
}

// ----------------------------------------------------------------------------
// Parallel loops
// ----------------------------------------------------------------------------

typedef struct loop {
    thread_pool_t* pool;
    atomic_int hits[500];
    atomic_int here, most; // parts running now, and the most seen
} loop_t;

static void loop_part(void* arg, size_t i) {
    loop_t* l = arg;
    const int here = atomic_fetch_add(&l->here, 1) + 1;
    int most = atomic_load(&l->most);
    while (here > most && !atomic_compare_exchange_weak(&l->most, &most, here)) {
    }
    nanosleep(&(struct timespec){.tv_nsec = 100000}, NULL);
    atomic_fetch_add(&l->hits[i], 1);
    atomic_fetch_sub(&l->here, 1);
}

static void run_loop(void* arg) {
    loop_t* l = arg;
    pool_parallel_for(l->pool, 500, loop_part, l);
    CHECK(atomic_load(&l->here) == 0);
}

static void check_loop(const loop_t* l) {
    int once = 0;
    for (int i = 0; i < 500; i++) once += atomic_load(&l->hits[i]) == 1;
    CHECK(once == 500);
}

static void look_at_loop(void* arg) {
    // Queued behind the loops: a worker takes it while they still have parts left.
    const loop_t* l = arg;
    int done = 0;
    for (int i = 0; i < 500; i++) done += atomic_load(&l->hits[i]);
    atomic_store(&g_counter, done);
}

static void test_parallel_for(void) {
    static loop_t none, one, many[6], busy;
    run_loop(&none); // no pool: the calling thread does it all
    check_loop(&none);
    CHECK(atomic_load(&none.most) == 1);
    pool_parallel_for(NULL, 0, loop_part, &none);

    thread_pool_t* p = pool_create(3, 32);
    one.pool = p;
    run_loop(&one); // idle workers help
    check_loop(&one);
    CHECK(atomic_load(&one.most) >= 2 && atomic_load(&one.most) <= 4);

    // More loops than workers, each called from a worker: nobody waits for ever.
    for (int i = 0; i < 6; i++) {
        many[i].pool = p;
        CHECK(pool_submit(p, run_loop, &many[i]) == 0);
    }
    pool_shutdown(p);
    for (int i = 0; i < 6; i++) check_loop(&many[i]);
    pool_destroy(p);

    // Submitted work does not wait for a loop to end.
    p = pool_create(2, 32);
    busy.pool = p;
    atomic_store(&g_counter, 500);
    CHECK(pool_submit(p, run_loop, &busy) == 0);
    while (atomic_load(&busy.most) < 2) {
        nanosleep(&(struct timespec){.tv_nsec = 10000}, NULL);
    }
    CHECK(pool_submit(p, look_at_loop, &busy) == 0);
    pool_shutdown(p);
    CHECK(atomic_load(&g_counter) < 500);
    check_loop(&busy);
    pool_destroy(p);
}

// ----------------------------------------------------------------------------

int main(void) {
    test_basic_submit();
    test_shutdown_rejects_submit();
    test_double_shutdown_and_destroy();
    test_destroy_without_shutdown();
    test_invalid_args();
    test_submit_blocks_when_full();
    test_stress();
    test_parallel_for();

    printf("%d/%d checks passed\n", g_checks - g_failed, g_checks);
    return g_failed == 0 ? 0 : 1;
}
