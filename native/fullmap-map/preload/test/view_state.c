// SPDX-License-Identifier: GPL-3.0-or-later
/* The state file's own close notification must not mistake another report's
 * truncate for patchd making a new, empty file. */
#include "../wocpatch.c"
#include <assert.h>

static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static int truncated, probe_started, probe_done, release_writer, writes;
static __thread int pause_write;

ssize_t __real_write(int fd, const void *data, size_t size);
ssize_t __wrap_write(int fd, const void *data, size_t size)
{
    const char prefix[] = "wocviewstate 1\n";
    if (size >= sizeof prefix - 1 && !memcmp(data, prefix, sizeof prefix - 1)) {
        pthread_mutex_lock(&gate);
        ++writes;
        if (pause_write) {
            truncated = 1;
            pthread_cond_broadcast(&changed);
            while (!release_writer)
                pthread_cond_wait(&changed, &gate);
        }
        pthread_mutex_unlock(&gate);
    }
    return __real_write(fd, data, size);
}

static void *test_report_thread(void *unused)
{
    (void)unused;
    pause_write = 1;
    errno = EACCES;
    view_state(0);
    assert(errno == EACCES);
    return NULL;
}

static void *test_empty_file_notification(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&gate);
    probe_started = 1;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&gate);
    errno = ENOSPC;
    view_state(1);
    assert(errno == ENOSPC);
    pthread_mutex_lock(&gate);
    probe_done = 1;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&gate);
    return NULL;
}

int main(void)
{
    alarm(10);
    snprintf(vp.state, sizeof vp.state, "/tmp/fullmap-view-state-XXXXXX");
    int fd = mkstemp(vp.state);
    assert(fd >= 0 && close(fd) == 0);

    pthread_t writer, probe;
    assert(pthread_create(&writer, NULL, test_report_thread, NULL) == 0);
    pthread_mutex_lock(&gate);
    while (!truncated)
        pthread_cond_wait(&changed, &gate);
    struct stat st;
    assert(stat(vp.state, &st) == 0 && st.st_size == 0);

    assert(pthread_create(&probe, NULL, test_empty_file_notification, NULL) == 0);
    while (!probe_started)
        pthread_cond_wait(&changed, &gate);
    struct timespec until;
    assert(clock_gettime(CLOCK_REALTIME, &until) == 0);
    ++until.tv_sec;
    while (!probe_done && pthread_cond_timedwait(&changed, &gate, &until) == 0) {}
    assert(!probe_done && writes == 1);
    release_writer = 1;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&gate);

    assert(pthread_join(writer, NULL) == 0 && pthread_join(probe, NULL) == 0);
    assert(writes == 1);
    assert(stat(vp.state, &st) == 0 && st.st_size > 0);
    assert(truncate(vp.state, 0) == 0);
    view_state(1);
    assert(writes == 2 && stat(vp.state, &st) == 0 && st.st_size > 0);
    view_state(1);
    assert(writes == 2);
    assert(unlink(vp.state) == 0);
    puts("CarPlay view state: concurrent reports serialize; a newly empty file is restored");
    return 0;
}
