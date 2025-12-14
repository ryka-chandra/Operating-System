#include <stdio.h>
#include <unistd.h>
#include "../src/kernel/kprocess.h"
#include "../src/kernel/scheduler.h"
#include "../src/logger.h"
#include "../src/util/spthread.h"

// This test verifies round-robin switching happens via SIGALRM.

void* runloop(void* arg) {
  pcb_t* pcb = (pcb_t*)arg;
  while (1) {
    printf("PID %d running (prio=%d)\n", pcb->pid, pcb->priority);
    usleep(10000);  // 10ms
  }
}

int main() {
  init_logger("test.log");
  scheduler_init();

  for (int i = 0; i < 3; i++) {
    pcb_t* p = k_proc_create(NULL);
    p->priority = 1;

    spthread_create(&p->thread, NULL, runloop, p);
    scheduler_add_process(p);
  }

  printf("EXPECT: output from all 3 PIDs interleaved.\n");
  scheduler_run();
}