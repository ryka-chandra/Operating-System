#include <assert.h>
#include <stdio.h>
#include "../src/kernel/process.h"
#include "../src/logger.h"

int main() {
  init_logger("test.log");

  pcb_t* p1 = k_proc_create(NULL);
  assert(p1 != NULL);
  assert(p1->ppid == 0);
  assert(p1->state == RUNNING);

  pcb_t* p2 = k_proc_create(p1);
  assert(p2 != NULL);
  assert(p2->ppid == p1->pid);

  // Should not conflict
  assert(p1->pid != p2->pid);

  // Fields should be initialized correctly
  assert(p2->priority >= 0 && p2->priority <= 2);
  assert(p2->sched_next == NULL);
  assert(p2->cmd == NULL || p2->cmd[0] != '\0');

  printf("test_proc_create: OK\n");
  close_logger();
}