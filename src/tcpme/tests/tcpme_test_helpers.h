#pragma once

/* Keep assertions enabled in tests regardless of build type. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdint.h>
#include <stdio.h>  /* setvbuf */
#include <stdlib.h> /* atoi */
#include <string.h> /* strrchr */

#include "tcpme.h"

#ifndef _WIN32
#include <sys/select.h> /* struct timeval, select */
#include <time.h>       /* clock_gettime for tc_now_ms */
#endif

/* Thread portability: Win32 on Windows (MSVC and MinGW), pthreads elsewhere.
 * TC_THREAD_FN / TC_THREAD_RET — function signature and return value.
 * tc_thread_create / tc_thread_join — uniform create/join interface. */
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
typedef HANDLE tc_thread_t;
#define TC_THREAD_FN DWORD WINAPI
#define TC_THREAD_RET 0
static inline int tc_thread_create(tc_thread_t *t, LPTHREAD_START_ROUTINE fn, void *arg) {
  *t = CreateThread(NULL, 0, fn, arg, 0, NULL);
  return *t ? 0 : -1;
}
static inline void tc_thread_join(tc_thread_t t) {
  WaitForSingleObject(t, INFINITE);
  CloseHandle(t);
}
#else
#include <pthread.h>
typedef pthread_t tc_thread_t;
#define TC_THREAD_FN void *
#define TC_THREAD_RET NULL
static inline int tc_thread_create(tc_thread_t *t, void *(*fn)(void *), void *arg) {
  return pthread_create(t, NULL, fn, arg);
}
static inline void tc_thread_join(tc_thread_t t) { pthread_join(t, NULL); }
#endif

/* Call first in every test's main().
 *
 * Unbuffers the streams so whatever a test printed is already out when it dies.
 * meson kills a timed-out test with SIGTERM, and block-buffered stdout (which is
 * what you get when output is piped, as it is in CI) is discarded with the
 * process -- so a hang arrives as a bare "TIMEOUT" with no clue which stage it
 * reached. That is exactly how the first CI timeout of this suite showed up. */
static inline void tc_test_init(void) {
  setvbuf(stdout, NULL, _IONBF, 0);
  setvbuf(stderr, NULL, _IONBF, 0);
}

/* Portable millisecond sleep. */
static inline void tc_sleep_ms(int ms) {
#ifdef _WIN32
  Sleep((DWORD)ms);
#else
  struct timeval tv;
  tv.tv_sec = ms / 1000;
  tv.tv_usec = (ms % 1000) * 1000;
  select(0, NULL, NULL, NULL, &tv);
#endif
}

/* Portable monotonic clock in milliseconds — for asserting that a call
 * blocked for (roughly) an expected duration, not just that it failed. */
static inline int64_t tc_now_ms(void) {
#ifdef _WIN32
  return (int64_t)GetTickCount64();
#else
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
#endif
}

/* tcpme_accept with retry — the zero-timeout select inside tcpme_accept can
 * race the kernel's accept queue on BSD VMs where loopback is slightly slower
 * than on Linux.  Retry for up to ~100ms before giving up. */
static inline tcpme_socket_t tc_accept_retry(tcpme_socket_t server) {
  for (int i = 0; i < 20; i++) {
    tcpme_socket_t s = tcpme_accept(server);
    if (tcpme_socket_valid(s))
      return s;
    tc_sleep_ms(5);
  }
  return tcpme_accept(server);
}

/* Wait up to `ms` for `sock` to become readable via a one-socket set.
 * Returns nonzero if it did, 0 on timeout — callers assert() it when readiness
 * is required (unicast round trips) and branch on it when delivery is
 * best-effort (multicast). */
static inline int tc_wait_readable(tcpme_socket_t sock, uint32_t ms) {
  tcpme_set_t *set = tcpme_alloc_set(1);
  assert(set != NULL);
  assert(tcpme_add_socket(set, sock) == 0);
  int n = tcpme_check_sockets(set, ms);
  int ready = (n == 1) && tcpme_socket_ready(set, sock);
  tcpme_free_set(set);
  return ready;
}

/* Extract the port number from a "IP:port" or "[IPv6]:port" string. */
static inline uint16_t extract_port(const char *addr) {
  const char *colon = strrchr(addr, ':');
  assert(colon != NULL);
  int p = atoi(colon + 1);
  assert(p > 0 && p <= 65535);
  return (uint16_t)p;
}
