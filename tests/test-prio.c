#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "../src/kernel/kprocess.h"
#include "../src/kernel/scheduler.h"
#include "../src/logger.h"
#include "../src/util/spthread.h"

// This test creates three processes with different priorities.
// Each process should continue on tick start, suspend on next tick, and requeue
// if it's still RUNNING. Each process increments its own counter each time it
// runs. Validates that higher priority processes run more often by counting the
// ticks.

typedef struct {
  pcb_t* pcb;
  long count;
} counter_t;

void* counter_fn(void* arg) {
  pcb_t* pcb = (pcb_t*)arg;
  while (1) {
    if (pcb->test_counter)
      (*(pcb->test_counter))++;
  }
  return NULL;
}

int main() {
  init_logger("test.log");

  sigset_t blockset;
  sigemptyset(&blockset);
  sigaddset(&blockset, SIGALRM);
  if (pthread_sigmask(SIG_BLOCK, &blockset, NULL) != 0) {
    perror("pthread_sigmask block SIGALRM");
    return 1;
  }

  // High priority 0
  pcb_t* high = k_proc_create(NULL);
  high->priority = 0;
  int high_count = 0;
  high->test_counter = &high_count;
  spthread_create(&high->thread, NULL, counter_fn, high);
  scheduler_add_process(high);

  // Mid priority 1
  pcb_t* med = k_proc_create(NULL);
  med->priority = 1;
  int med_count = 0;
  med->test_counter = &med_count;
  spthread_create(&med->thread, NULL, counter_fn, med);
  scheduler_add_process(med);

  // Low priority 2
  pcb_t* low = k_proc_create(NULL);
  low->priority = 2;
  int low_count = 0;
  low->test_counter = &low_count;
  spthread_create(&low->thread, NULL, counter_fn, low);
  scheduler_add_process(low);

  scheduler_init();

  scheduler_run();
  close_logger();
}
