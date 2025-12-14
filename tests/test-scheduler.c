// test-scheduler.c
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "../src/kernel/kprocess.h"
#include "../src/kernel/scheduler.h"
#include "../src/util/spthread.h"

#define MAX_TICKS 2000

volatile int cnt0 = 0;
volatile int cnt1 = 0;
volatile int cnt2 = 0;

static FILE* logf = NULL;

void* spin(void* arg) {
  while (1) {
    asm volatile("" ::: "memory");
  }
  return NULL;
}

// logs a line each time the tick changes
static void dump_line(void) {
  int t = scheduler_get_tick();
  int pid = scheduler_get_last_pid();
  fprintf(logf, "TICK %d PID %d COUNTS c0=%d c1=%d c2=%d\n", t, pid, cnt0, cnt1,
          cnt2);
  fflush(logf);
}

int main() {
  printf("Starting scheduler test...\n");
  scheduler_init();

  logf = fopen("log/sched.log", "w");
  if (!logf) {
    perror("fopen");
    exit(1);
  }

  // ---------- Create 3 spawned processes ----------
  char* a0[] = {"p0", NULL};
  pid_t p0 = s_spawn(spin, a0, 0, 1);
  pcb_t* pcb0 = process_lookup(p0);
  pcb0->priority = 0;
  pcb0->test_counter = &cnt0;

  char* a1[] = {"p1", NULL};
  pid_t p1 = s_spawn(spin, a1, 0, 1);
  pcb_t* pcb1 = process_lookup(p1);
  pcb1->priority = 1;
  pcb1->test_counter = &cnt1;

  char* a2[] = {"p2", NULL};
  pid_t p2 = s_spawn(spin, a2, 0, 1);
  pcb_t* pcb2 = process_lookup(p2);
  pcb2->priority = 2;
  pcb2->test_counter = &cnt2;

  printf("Spawned processes: p0=%d p1=%d p2=%d\n", p0, p1, p2);

  // ---------- Run scheduler manually for MAX_TICKS ----------
  int last_tick = scheduler_get_tick();

  while (scheduler_get_tick() < MAX_TICKS) {
    scheduler_step_one();

    int now = scheduler_get_tick();
    if (now != last_tick) {
      last_tick = now;
      dump_line();
    }
  }

  fclose(logf);
  printf("Finished. See sched.log.\n");
  return 0;
}
