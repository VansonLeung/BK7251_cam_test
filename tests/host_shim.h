#pragma once
#include <arpa/inet.h>
#include <pthread.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <netinet/tcp.h>
#include <time.h>
#include <stdint.h>

#define BK_OK 0
#define BK_LOGE(tag, ...) fprintf(stderr, __VA_ARGS__)
#define psram_malloc malloc
#define psram_free free
typedef pthread_mutex_t *beken_mutex_t;
typedef void *beken_thread_t;
static inline int rtos_init_mutex(beken_mutex_t *m) {
    *m = malloc(sizeof(**m));
    return *m ? pthread_mutex_init(*m, NULL) : -1;
}
static inline void rtos_lock_mutex(beken_mutex_t *m) { pthread_mutex_lock(*m); }
static inline void rtos_unlock_mutex(beken_mutex_t *m) { pthread_mutex_unlock(*m); }
static inline void rtos_delay_milliseconds(unsigned ms) { usleep(ms * 1000); }
static inline uint32_t rtos_get_time(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec*1000+t.tv_nsec/1000000);
}
typedef struct { void (*fn)(void *); void *arg; } host_thread_args;
static inline void *host_thread(void *data) {
    host_thread_args args = *(host_thread_args *)data;
    free(data);
    args.fn(args.arg);
    return NULL;
}
static inline int rtos_create_thread(beken_thread_t *t, int priority, const char *name,
        void (*fn)(void *), unsigned stack, void *arg) {
    (void)t; (void)priority; (void)name; (void)stack;
    host_thread_args *args = malloc(sizeof(*args));
    if (!args) return -1;
    *args = (host_thread_args){fn, arg};
    pthread_t id;
    int rc = pthread_create(&id, NULL, host_thread, args);
    if (rc) free(args); else pthread_detach(id);
    return rc;
}
static inline void rtos_delete_thread(void *arg) { (void)arg; pthread_exit(NULL); }
