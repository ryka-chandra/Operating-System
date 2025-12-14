// tests/test-shell-sigusr2.c
//
// Standalone test that runs a minimal shell read loop (without PennOS
// kernel or scheduler) and sends SIGUSR2 to the main thread while it is
// blocked in read(), to observe whether read() is interrupted with EINTR.

#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "../src/logger.h"

// Provide a definition for ticks so logger.c can link
unsigned long long ticks = 0;

// Record the main thread ID so the helper can target it.
static pthread_t main_tid;

// Simple SIGUSR2 handler: just log that it was reached and on which thread.
static void sigusr2_handler(int sig) {
  (void)sig;
  log_event("TEST: reached SIGUSR2 handler in thread %ld",
            (long)pthread_self());
}

// Helper thread: wait a bit to let main enter read(), then send
// SIGUSR2 to the main thread.
static void* sender_thread(void* arg) {
  (void)arg;

  // Give main some time to print the prompt and block in read().
  sleep(1);

  log_event("TEST: sender thread sending SIGUSR2 to main thread");
  pthread_kill(main_tid, SIGUSR2);

  return NULL;
}

int main(void) {
  printf("Running bare read() + SIGUSR2 test...\n");
  printf("This will block in read(), then send SIGUSR2 to this thread.\n");
  printf("Watch the log to see whether read() returns -1 with EINTR.\n\n");

  init_logger("test-shell-sigusr2-log");

  // Install SIGUSR2 handler without SA_RESTART so that read() can be
  // interrupted with EINTR when SIGUSR2 is delivered.
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = sigusr2_handler;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;  // No SA_RESTART
  sigaction(SIGUSR2, &sa, NULL);

  // Record main thread ID.
  main_tid = pthread_self();

  // Start helper thread that will deliver SIGUSR2 while we are in read().
  pthread_t sender;
  pthread_create(&sender, NULL, sender_thread, NULL);

  // Block in read() on stdin and log the result.
  char buf[128];
  log_event("TEST: read() START");
  ssize_t n = read(STDIN_FILENO, buf, sizeof(buf) - 1);
  int saved_errno = errno;
  log_event("TEST: read() RETURN n=%zd errno=%d", n, saved_errno);

  if (n < 0 && saved_errno == EINTR) {
    log_event("TEST: read() was interrupted by SIGUSR2 (EINTR)");
  }

  pthread_join(sender, NULL);

  close_logger();

  printf("\nBare read() + SIGUSR2 test complete. "
         "Check log/test-shell-sigusr2-log\n");
  return 0;
}

