/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Event logging system for PennOS. Provides logging of process
 *          lifecycle events (create, exit, zombie, orphan, waited), scheduling
 *          events, signal events, priority changes, and blocking/unblocking.
 *          Thread-safe logging to files in the log/ directory for debugging
 *          and system analysis.
 */

#define _GNU_SOURCE
#include "logger.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

// ------------------------
// LOGGER STATE
// ------------------------

static FILE* logf = NULL;
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

// ------------------------
// LOGGER SETUP
// ------------------------

void init_logger(const char* filename) {
  pthread_mutex_lock(&log_lock);

  mkdir("log", 0755);

  char fullpath[512];
  snprintf(fullpath, sizeof(fullpath), "log/%s", filename);

  logf = fopen(fullpath, "w");
  if (!logf) {
    perror("logger fopen");
    pthread_mutex_unlock(&log_lock);
    exit(1);
  }

  pthread_mutex_unlock(&log_lock);
}

void close_logger(void) {
  pthread_mutex_lock(&log_lock);
  if (logf)
    fclose(logf);
  logf = NULL;
  pthread_mutex_unlock(&log_lock);
}

// ------------------------
// LOW-LEVEL PRINT
// ------------------------

void log_event(const char* fmt, ...) {
  pthread_mutex_lock(&log_lock);
  if (!logf) {
    pthread_mutex_unlock(&log_lock);
    return;
  }

  va_list ap;
  va_start(ap, fmt);
  vfprintf(logf, fmt, ap);
  va_end(ap);

  fprintf(logf, "\n");
  fflush(logf);

  pthread_mutex_unlock(&log_lock);
}

// ------------------------
// TICK (diagnostic)
// ------------------------

void logger_log_tick(int tick, int running_pid) {
  log_event("[%4d] TICK running=%d", tick, running_pid);
}

// ------------------------
// SCHEDULE EVENT
// ------------------------
// [ticks] SCHEDULE PID QUEUE NAME

void logger_log_schedule(int tick, pcb_t* p, int queue) {
  log_event("[%4d]\tSCHEDULE\t%d\t%d\t%s", tick, p->pid, queue, p->cmd);
}

// ------------------------
// CREATE EVENT
// ------------------------
// [ticks] CREATE PID NICE NAME

void logger_event_create(int tick, pcb_t* p) {
  log_event("[%4d]\tCREATE\t%d\t%d\t%s", tick, p->pid, p->priority, p->cmd);
}

// ------------------------
// SIGNALED
// ------------------------
// [ticks] SIGNALED PID NICE NAME

void logger_event_signaled(int tick, pcb_t* p) {
  log_event("[%4d]\tSIGNALED\t%d\t%d\t%s", tick, p->pid, p->priority, p->cmd);
}

// ------------------------
// EXITED
// ------------------------
// [ticks] EXITED PID NICE NAME

void logger_event_exited(int tick, pcb_t* p) {
  log_event("[%4d]\tEXITED\t%d\t%d\t%s", tick, p->pid, p->priority, p->cmd);
}

// ------------------------
// ZOMBIE
// ------------------------

void logger_event_zombie(int tick, pcb_t* p) {
  log_event("[%4d]\tZOMBIE\t%d\t%d\t%s", tick, p->pid, p->priority,
            p->cmd ? p->cmd : "NULL");
}

// ------------------------
// ORPHAN
// ------------------------

void logger_event_orphan(int tick, pcb_t* p) {
  log_event("[%4d]\tORPHAN\t%d\t%d\t%s", tick, p->pid, p->priority,
            p->cmd ? p->cmd : "NULL");
}

// ------------------------
// WAITED
// ------------------------
// Format: [ticks] WAITED pid status cmd (by ppid)

void logger_event_waited(int tick, pcb_t* p, pid_t reaper_pid) {
  log_event("[%4d]\tWAITED\t%d\t%d\t%s\t(by %d)", tick, p->pid, p->priority,
            p->cmd ? p->cmd : "NULL", reaper_pid);
}

// ------------------------
// NICE
// ------------------------
// [ticks] NICE PID OLD NEW NAME

void logger_event_nice(int tick, pcb_t* p, int old_nice, int new_nice) {
  log_event("[%4d]\tNICE\t%d\t%d\t%d\t%s", tick, p->pid, old_nice, new_nice,
            p->cmd);
}

// ------------------------
// BLOCK / UNBLOCK
// ------------------------

void logger_event_blocked(int tick, pcb_t* p) {
  log_event("[%4d]\tBLOCKED\t%d\t%d\t%s", tick, p->pid, p->priority, p->cmd);
}

void logger_event_unblocked(int tick, pcb_t* p) {
  log_event("[%4d]\tUNBLOCKED\t%d\t%d\t%s", tick, p->pid, p->priority, p->cmd);
}

// ------------------------
// STOP / CONTINUE
// ------------------------

void logger_event_stopped(int tick, pcb_t* p) {
  log_event("[%4d]\tSTOPPED\t%d\t%d\t%s", tick, p->pid, p->priority, p->cmd);
}

void logger_event_continued(int tick, pcb_t* p) {
  log_event("[%4d]\tCONTINUED\t%d\t%d\t%s", tick, p->pid, p->priority, p->cmd);
}
