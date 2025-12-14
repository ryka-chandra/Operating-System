/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of job control for the shell. Maintains a linked list
 *          of jobs (background/foreground processes), assigns job IDs, tracks
 *          command strings and file descriptors, and provides lookup and
 *          iteration functions. Supports job management commands like jobs,
 *          bg, and fg.
 */

#include "jobs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Simple singly-linked list of jobs.
static job_t* jobs_head = NULL;
static job_t* jobs_tail = NULL;
static int next_job_id = 1;
static int next_seq = 0;

static void recompute_recency(void) {
  // Currently, recency is derived from seq on demand.
  (void)0;
}

void jobs_init(void) {
  jobs_head = NULL;
  jobs_tail = NULL;
  next_job_id = 1;
  next_seq = 0;
}

int jobs_add(pid_t pid, const char* cmd, int stdin_fd) {
  job_t* j = (job_t*)malloc(sizeof(job_t));
  if (!j)
    return -1;

  j->job_id = next_job_id++;
  j->pid = pid;
  j->seq = next_seq++;
   j->stdin_fd = stdin_fd;
  if (cmd && *cmd) {
    snprintf(j->cmd, sizeof(j->cmd), "%s", cmd);
  } else {
    j->cmd[0] = '\0';
  }
  j->next = NULL;

  if (!jobs_head) {
    jobs_head = jobs_tail = j;
  } else {
    jobs_tail->next = j;
    jobs_tail = j;
  }

  recompute_recency();
  return j->job_id;
}

int jobs_remove(pid_t pid, int* out_job_id, char* out_cmd, size_t cmd_size) {
  job_t* prev = NULL;
  job_t* cur = jobs_head;
  while (cur) {
    if (cur->pid == pid) {
      if (out_job_id)
        *out_job_id = cur->job_id;
      if (out_cmd && cmd_size > 0) {
        strncpy(out_cmd, cur->cmd, cmd_size - 1);
        out_cmd[cmd_size - 1] = '\0';
      }

      if (prev) {
        prev->next = cur->next;
      } else {
        jobs_head = cur->next;
      }
      if (jobs_tail == cur) {
        jobs_tail = prev;
      }

      free(cur);
      recompute_recency();
      return 1;
    }
    prev = cur;
    cur = cur->next;
  }
  return 0;
}

job_t* jobs_find_by_id(int job_id) {
  for (job_t* j = jobs_head; j; j = j->next) {
    if (j->job_id == job_id)
      return j;
  }
  return NULL;
}

job_t* jobs_find_by_pid(pid_t pid) {
  for (job_t* j = jobs_head; j; j = j->next) {
    if (j->pid == pid)
      return j;
  }
  return NULL;
}

job_t* jobs_find_most_recent(void) {
  job_t* best = NULL;
  for (job_t* j = jobs_head; j; j = j->next) {
    if (!best || j->seq > best->seq) {
      best = j;
    }
  }
  return best;
}

void jobs_mark_recent(int job_id) {
  for (job_t* j = jobs_head; j; j = j->next) {
    if (j->job_id == job_id) {
      j->seq = next_seq++;
      break;
    }
  }
  recompute_recency();
}

void jobs_foreach(void (*fn)(const job_t* job, void* ctx), void* ctx) {
  for (job_t* j = jobs_head; j; j = j->next) {
    fn(j, ctx);
  }
}
