// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Antoine Durand
#ifndef V3_THREAD_POOL_H
#define V3_THREAD_POOL_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct thread_pool thread_pool_t;
typedef void (*pool_work_fn)(void* arg);
typedef void (*pool_part_fn)(void* arg, size_t i);

/*@ assigns \nothing;
    ensures \result == \null || \valid(\result);
*/
thread_pool_t* pool_create(size_t n_threads, size_t queue_cap);

/*@ requires pool == \null || \valid(pool);
    assigns *pool;
    ensures \result == 0 || \result == -1;
*/
int pool_submit(thread_pool_t* pool, pool_work_fn fn, void* arg);

// Call fn(arg, i) for every i in [0, n), in any order and at the same time on the
// calling thread and on the workers that have nothing else to do. Submitted work goes
// first: a worker looks at the queue again after each part, so keep parts to a few
// milliseconds. Returns when all parts are done. The calling thread may be a worker, and
// does every part itself when nobody is free, or when pool is NULL.
void pool_parallel_for(thread_pool_t* pool, size_t n, pool_part_fn fn, void* arg);

/*@ requires pool == \null || \valid(pool);
    assigns *pool;
*/
void pool_shutdown(thread_pool_t* pool);

/*@ requires pool == \null || \valid(pool);
    assigns *pool;
*/
void pool_destroy(thread_pool_t* pool);

/*@ requires pool == \null || \valid(pool);
    assigns \nothing;
*/
size_t pool_size(thread_pool_t* pool);

/*@ requires pool == \null || \valid(pool);
    assigns \nothing;
*/
size_t pool_queued(thread_pool_t* pool);

#ifdef __cplusplus
}
#endif

#endif
