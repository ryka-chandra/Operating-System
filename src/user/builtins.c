/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of built-in shell commands. Provides filesystem
 *          commands (cat, ls, touch, mv, cp, rm, chmod), process management
 *          commands (ps, kill0, nice0, jobs, bg, fg), system utilities (echo,
 *          sleep0, busy), and test utilities (zombify, hang, nohang, recur).
 *          Handles command-line argument parsing and integrates with the
 *          filesystem and process management APIs.
 */

#define _GNU_SOURCE
#include "builtins.h"
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>
#include "jobs.h"
#include "logger.h"  // ensure PCB_H is defined before including sprocess.h
#include "sys/p_errno.h"
#include "sys/s_fs.h"
#include "sys/sprocess.h"

#include "stress.h"

#define BUF_SZ 256

// local builtin lookup
static void* (*find_builtin(const char* name))(void*) {
  extern void* cat(void*);
  extern void* echo(void*);
  extern void* ls(void*);
  extern void* touch(void*);
  extern void* mv(void*);
  extern void* cp(void*);
  extern void* rm(void*);
  extern void* chmod(void*);
  extern void* sleep0(void*);
  extern void* busy(void*);
  extern void* ps(void*);
  extern void* kill0(void*);
  extern void* zombify_main(void*);
  extern void* orphanify_main(void*);
  extern void* nice0(void*);
  extern void* nice_pid(void*);
  extern void* hang(void*);
  extern void* nohang(void*);
  extern void* recur(void*);
  extern void* jobs(void*);
  extern void* bg(void*);
  extern void* fg(void*);
  extern void* man(void*);

  struct {
    const char* name;
    void* (*func)(void*);
  } table[] = {{"cat", cat},
               {"echo", echo},
               {"ls", ls},
               {"touch", touch},
               {"mv", mv},
               {"cp", cp},
               {"rm", rm},
               {"chmod", chmod},
               {"sleep", sleep0},
               {"busy", busy},
               {"ps", ps},
               {"kill", kill0},
               {"zombify", zombify_main},
               {"orphanify", orphanify_main},
               {"nice", nice0},
               {"nice_pid", nice_pid},
               {"hang", hang},
               {"nohang", nohang},
               {"recur", recur},
               {"jobs", jobs},
               {"bg", bg},
               {"fg", fg},
               {"man", man},
               {NULL, NULL}};

  for (int i = 0; table[i].name != NULL; i++) {
    if (strcmp(name, table[i].name) == 0)
      return table[i].func;
  }
  return NULL;
}

/**********************************************************
 * CAT
 **********************************************************/

// Helper function to get the current process's stdin/stdout from PCB
// Returns the redirected file descriptor if set, otherwise returns the standard
// fd
static int get_stdin_fd(void) {
  return s_get_stdin_fd();
}

static int get_stdout_fd(void) {
  return s_get_stdout_fd();
}

// Helper function to write all bytes, handling partial writes
// Tries s_write first (for PennOS files), falls back to host write (for host
// fds)
int write_all(int fd, const char* buf, int n) {
  int written = 0;
  while (written < n) {
    int r = s_write(fd, buf + written, n - written);
    if (r < 0) {
      // If s_write fails, try host write (for host file descriptors like
      // terminal)
      ssize_t host_r = write(fd, buf + written, (size_t)(n - written));
      if (host_r < 0) {
        return -1;  // Both failed
      }
      written += (int)host_r;
    } else {
      written += r;
    }
  }
  return written;
}

void* cat(void* arg) {
  char** argv = (char**)arg;

  // Get the actual stdin/stdout file descriptors (may be redirected)
  int stdin_fd = get_stdin_fd();
  int stdout_fd = get_stdout_fd();

  // No files → read stdin continuously
  if (argv[1] == NULL) {
    char buf[BUF_SZ];
    int n;

    if (stdin_fd == STDIN_FILENO) {
      // Reading from the host terminal: use host read(). Note that stdin
      // is non-blocking (set by the shell), so handle EAGAIN/EWOULDBLOCK
      // by yielding and retrying.
      for (;;) {
        n = (int)read(STDIN_FILENO, buf, BUF_SZ);
        if (n > 0) {
          if (write_all(stdout_fd, buf, n) < 0) {
            break;  // Write error
          }
          continue;
        }
        if (n == 0) {
          // EOF (Ctrl+D)
          break;
        }
        // n < 0
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
          // No data yet: yield to scheduler so other threads can run
          spthread_suspend_self();
          continue;
        }
        if (errno == EINTR) {
          // Interrupted by signal: retry
          continue;
        }
        // Any other error: stop reading
        break;
      }
    } else {
      // Reading from a PennFAT file (e.g., via redirection): use s_read()
      while ((n = s_read(stdin_fd, BUF_SZ, buf)) > 0) {
        if (write_all(stdout_fd, buf, n) < 0) {
          break;  // Write error
        }
      }
    }
    return NULL;
  }

  // Concatenate each file
  for (int i = 1; argv[i]; i++) {
    int fd = s_open(argv[i], F_READ);
    if (fd < 0) {
      // Check if filesystem is mounted
      if (errno == ENODEV) {
        const char* msg = "cat: filesystem not mounted\n";
        write_all(stdout_fd, msg, (int)strlen(msg));
      } else {
        const char* msg = "cat: cannot open file: ";
        write_all(stdout_fd, msg, (int)strlen(msg));
        write_all(stdout_fd, argv[i], (int)strlen(argv[i]));
        const char* nl = "\n";
        write_all(stdout_fd, nl, 1);
      }
      continue;
    }

    char buf[BUF_SZ];
    int n;
    while ((n = s_read(fd, BUF_SZ, buf)) > 0) {
      if (write_all(stdout_fd, buf, n) < 0) {
        break;  // Write error
      }
    }
    if (n < 0) {
      u_perror("cat");
    }

    if (s_close(fd) < 0) {
      u_perror("cat");
    }
  }

  return NULL;
}

/**********************************************************
 * SLEEP
 **********************************************************/
void* sleep0(void* arg) {
  char** argv = (char**)arg;

  if (!argv[1])
    return NULL;

  int seconds = atoi(argv[1]);
  int ticks = seconds * TICKS_PER_SECOND;

  if (ticks > 0)
    s_sleep(ticks);

  return NULL;
}

/**********************************************************
 * BUSY (infinite loop, only stops via signals)
 **********************************************************/
void* busy(void* arg) {
  (void)arg;
  volatile unsigned long endless = 0;
  pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, NULL);
  pthread_setcanceltype(PTHREAD_CANCEL_DEFERRED, NULL);

  while (1) {
    endless++;
    pthread_testcancel();  // cancellation point
  }

  return NULL;
}

/**********************************************************
 * ECHO
 **********************************************************/
void* echo(void* arg) {
  char** argv = (char**)arg;

  int stdout_fd = get_stdout_fd();

  for (int i = 1; argv[i]; i++) {
    write_all(stdout_fd, argv[i], (int)strlen(argv[i]));
    if (argv[i + 1]) {
      write_all(stdout_fd, " ", 1);
    }
  }
  write_all(stdout_fd, "\n", 1);
  return NULL;
}

/**********************************************************
 * LS
 **********************************************************/
void* ls(void* arg) {
  char** argv = (char**)arg;

  if (s_ls(argv[1]) < 0) {
    u_perror("ls");
  }

  return NULL;
}

/**********************************************************
 * TOUCH
 * - open file with F_WRITE; this truncates.
 **********************************************************/
void* touch(void* arg) {
  char** argv = (char**)arg;

  for (int i = 1; argv[i]; i++) {
    int fd = s_open(argv[i], F_WRITE);
    if (fd < 0) {
      u_perror("touch");
      continue;
    }
    if (s_close(fd) < 0) {
      u_perror("touch");
    }
  }
  return NULL;
}

/**********************************************************
 * MV → use s_mv (wraps kernel k_mv)
 **********************************************************/
void* mv(void* arg) {
  char** argv = (char**)arg;
  if (!argv[1] || !argv[2])
    return NULL;

  int stdout_fd = get_stdout_fd();

  // Check source file exists and has read permission
  unsigned char src_perm = 0;
  if (s_getperm(argv[1], &src_perm) < 0) {
    if (P_ERRNO == P_ENOENT) {
      const char* msg = "mv: src_file is not a file that exists\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    } else {
      const char* msg = "mv: error\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    }
    return NULL;
  }
  if ((src_perm & 4) == 0) {
    const char* msg = "mv: src_file does not have read permissions\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  // Check destination file permissions if it already exists
  unsigned char dst_perm = 0;
  if (s_getperm(argv[2], &dst_perm) == 0) {
    // Destination exists: require write permission to overwrite
    if ((dst_perm & 2) == 0) {
      const char* msg =
          "mv: dst_file already exists but does not have write permissions\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
      return NULL;
    }
  } else {
    // If dst does not exist, that's fine; other errors are reported generically
    if (P_ERRNO != P_ENOENT) {
      const char* msg = "mv: error\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
      return NULL;
    }
  }

  // All checks passed; perform the rename
  if (s_mv(argv[1], argv[2]) < 0) {
    u_perror("mv");
  }

  return NULL;
}

/**********************************************************
 * CP (copy using s_read/s_write)
 **********************************************************/
void* cp(void* arg) {
  char** argv = (char**)arg;
  if (!argv[1] || !argv[2])
    return NULL;

  int stdout_fd = get_stdout_fd();

  int fd_src = s_open(argv[1], F_READ);
  if (fd_src < 0) {
    if (P_ERRNO == P_ENOENT) {
      const char* msg = "cp: src_file is not a file that exists\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    } else if (P_ERRNO == EACCES) {
      const char* msg = "cp: src_file does not have read permissions\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    } else {
      const char* msg = "cp: src_file does not have read permissions\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    }
    return NULL;
  }

  int fd_dst = s_open(argv[2], F_WRITE);
  if (fd_dst < 0) {
    if (P_ERRNO == EACCES) {
      const char* msg =
          "cp: dst_file already exists but does not have write permissions\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    } else {
      const char* msg = "cp: cannot open dst_file\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    }
    s_close(fd_src);
    return NULL;
  }

  char buf[BUF_SZ];
  int n;

  while ((n = s_read(fd_src, BUF_SZ, buf)) > 0) {
    if (s_write(fd_dst, buf, n) < 0) {
      u_perror("cp");
      break;
    }
  }
  if (n < 0) {
    u_perror("cp");
  }

  if (s_close(fd_src) < 0) {
    u_perror("cp");
  }
  if (s_close(fd_dst) < 0) {
    u_perror("cp");
  }

  return NULL;
}

/**********************************************************
 * RM
 **********************************************************/
void* rm(void* arg) {
  char** argv = (char**)arg;

  for (int i = 1; argv[i]; i++) {
    if (s_unlink(argv[i]) < 0) {
      u_perror("rm");
    }
  }

  return NULL;
}

/**********************************************************
 * CHMOD
 * - Symbolic permissions: "+x", "+rw", "-wx", etc
 **********************************************************/
void* chmod(void* arg) {
  char** argv = (char**)arg;

  if (!argv[1] || !argv[2])
    return NULL;

  const char* op = argv[1];
  const char* file = argv[2];

  int stdout_fd = get_stdout_fd();

  // Validate perms string: must be of form [+/-][rwx]+
  if (op[0] != '+' && op[0] != '-') {
    const char* msg = "chmod: invalid permissions\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }
  if (!op[1]) {
    const char* msg = "chmod: invalid permissions\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }
  for (const char* p = op + 1; *p; p++) {
    if (*p != 'r' && *p != 'w' && *p != 'x') {
      const char* msg = "chmod: invalid permissions\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
      return NULL;
    }
  }

  // Fetch current permissions via system call
  unsigned char cur_perm = 0;
  if (s_getperm(file, &cur_perm) < 0) {
    if (errno == ENOENT) {
      const char* msg = "chmod: file does not exist\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    } else {
      const char* msg = "chmod: error\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    }
    return NULL;
  }

  // Apply symbolic operations
  for (const char* p = op + 1; *p; p++) {
    uint8_t bit = 0;
    if (*p == 'r')
      bit = 4;
    else if (*p == 'w')
      bit = 2;
    else if (*p == 'x')
      bit = 1;

    if (op[0] == '+')
      cur_perm |= bit;
    else
      cur_perm &= (unsigned char)~bit;
  }

  // Apply new permissions via s_chmod using an octal string
  char perm_str[4];
  snprintf(perm_str, sizeof(perm_str), "%o", cur_perm & 7);
  if (s_chmod(file, perm_str) < 0) {
    const char* msg = "chmod: error\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
  }

  return NULL;
}

/**********************************************************
 * PS
 * - Use s_listprocs → returns array of procinfo_t
 **********************************************************/

void* ps(void* arg) {
  (void)arg;  // argv not used for ps

  // Get the actual stdout file descriptor (may be redirected)
  int stdout_fd = get_stdout_fd();

  // Write header
  const char* header = "PID\tPPID\tPRI\tSTAT\tCMD\n";
  write_all(stdout_fd, header, (int)strlen(header));

  procinfo_t* list;
  int count = s_listprocs(&list);
  if (count < 0) {
    u_perror("ps");
    return NULL;
  }

  // Format and write each process line
  char line[256];
  for (int i = 0; i < count; i++) {
    int len =
        snprintf(line, sizeof(line), "%d\t%d\t%d\t%s\t%s\n", list[i].pid,
                 list[i].ppid, list[i].priority, list[i].state, list[i].cmd);
    if (len > 0 && len < (int)sizeof(line)) {
      write_all(stdout_fd, line, len);
    }
  }

  free(list);
  return NULL;
}

// Helper to check if a given PID is currently STOPPED in the kernel.
static int is_pid_stopped(pid_t pid) {
  procinfo_t* list = NULL;
  int count = s_listprocs(&list);
  int stopped = 0;
  for (int i = 0; i < count; i++) {
    if (list[i].pid == pid) {
      if (strcmp(list[i].state, "S") == 0) {
        stopped = 1;
      }
      break;
    }
  }
  free(list);
  return stopped;
}

/**********************************************************
 * JOBS
 * - List current jobs tracked by the shell job table.
 **********************************************************/

typedef struct {
  job_t* jobs[64];
  int count;
} jobs_collect_ctx_t;

static void jobs_collect_cb(const job_t* job, void* ctx_void) {
  jobs_collect_ctx_t* ctx = (jobs_collect_ctx_t*)ctx_void;
  if (ctx->count >= 64)
    return;
  ctx->jobs[ctx->count++] = (job_t*)job;
}

// Helper context/callback to find the most recent STOPPED job
// for the bg builtin when no explicit job is specified.
typedef struct {
  job_t* best;
} bg_find_ctx_t;

static void bg_find_stopped_cb(const job_t* job, void* ctx_void) {
  bg_find_ctx_t* ctx = (bg_find_ctx_t*)ctx_void;
  if (!is_pid_stopped(job->pid))
    return;
  if (!ctx->best || job->seq > ctx->best->seq) {
    ctx->best = (job_t*)job;
  }
}

void* jobs(void* arg) {
  (void)arg;

  int stdout_fd = get_stdout_fd();

  jobs_collect_ctx_t ctx = {0};
  jobs_foreach(jobs_collect_cb, &ctx);
  if (ctx.count == 0)
    return NULL;

  // Determine recency markers based on seq
  int best_seq = -1;
  int second_seq = -1;
  for (int i = 0; i < ctx.count; i++) {
    job_t* j = ctx.jobs[i];
    if (j->seq > best_seq) {
      second_seq = best_seq;
      best_seq = j->seq;
    } else if (j->seq > second_seq) {
      second_seq = j->seq;
    }
  }

  // Snapshot of current processes to derive running/suspended
  procinfo_t* plist = NULL;
  int pcount = s_listprocs(&plist);

  for (int i = 0; i < ctx.count; i++) {
    job_t* j = ctx.jobs[i];
    const char* state_str = "running";

    for (int k = 0; k < pcount; k++) {
      if (plist[k].pid == j->pid) {
        if (strcmp(plist[k].state, "S") == 0) {
          state_str = "suspended";
        } else {
          state_str = "running";
        }
        break;
      }
    }

    char marker = ' ';
    if (j->seq == best_seq)
      marker = '+';
    else if (j->seq == second_seq)
      marker = '-';

    char line[256];
    int len = snprintf(line, sizeof(line), "[%d] %c %-9s %s\n", j->job_id,
                       marker, state_str, j->cmd);
    if (len > 0 && len < (int)sizeof(line)) {
      write_all(stdout_fd, line, len);
    }
  }

  free(plist);
  return NULL;
}

/**********************************************************
 * KILL
 **********************************************************/

/*
kill0 pid1 pid2 ... : send P_SIGTERM to all PIDs

kill0 -stop pid1 pid2 ... : send P_SIGSTOP to all PIDs

kill0 -cont pid1 pid2 ... : send P_SIGCONT to all PIDs

kill0 -term pid1 pid2 ... : send P_SIGTERM to all PIDs
*/
void* kill0(void* arg) {
  char** argv = (char**)arg;
  if (!argv[1])
    return NULL;

  int sig = P_SIGTERM;
  int start = 1;

  if (argv[1][0] == '-') {
    if (!strcmp(argv[1], "-term"))
      sig = P_SIGTERM;
    else if (!strcmp(argv[1], "-stop"))
      sig = P_SIGSTOP;
    else if (!strcmp(argv[1], "-cont"))
      sig = P_SIGCONT;
    start = 2;
  }

  for (int i = start; argv[i]; i++) {
    if (s_kill(atoi(argv[i]), sig) < 0) {
      u_perror("kill");
    }
  }

  return NULL;
}

/**********************************************************
 * BG
 **********************************************************/

void* bg(void* arg) {
  char** argv = (char**)arg;

  int stdout_fd = get_stdout_fd();

  job_t* target = NULL;
  if (argv[1]) {
    int job_id = atoi(argv[1]);
    target = jobs_find_by_id(job_id);
  } else {
    // No explicit job specified: choose the most recent STOPPED job.
    // If there are no stopped jobs to resume, print the required message.
    bg_find_ctx_t ctx = {.best = NULL};
    jobs_foreach(bg_find_stopped_cb, &ctx);
    target = ctx.best;
  }

  if (!target) {
    const char* msg = "bg: no such job\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  // Reject resuming interactive `cat` (reading from stdin) in the background.
  // We detect this by checking the job metadata: if the command string is
  // exactly "cat" and the job's stdin was the terminal (STDIN_FILENO), it is
  // an interactive cat.
  if (strcmp(target->cmd, "cat") == 0 && target->stdin_fd == STDIN_FILENO) {
    const char* msg =
        "bg: cannot resume 'cat' in background when reading from stdin\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  if (s_kill(target->pid, P_SIGCONT) < 0) {
    u_perror("bg");
  }
  jobs_mark_recent(target->job_id);
  return NULL;
}

/**********************************************************
 * FG
 **********************************************************/

void* fg(void* arg) {
  char** argv = (char**)arg;

  int stdout_fd = get_stdout_fd();

  job_t* target = NULL;
  if (argv[1]) {
    int job_id = atoi(argv[1]);
    target = jobs_find_by_id(job_id);
  } else {
    target = jobs_find_most_recent();
  }

  if (!target) {
    const char* msg = "fg: no such job\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  jobs_mark_recent(target->job_id);

  // Bring job to foreground: ensure it is running, then wait for completion.
  if (s_kill(target->pid, P_SIGCONT) < 0) {
    u_perror("fg");
  }

  extern volatile pid_t shell_foreground_pid;
  shell_foreground_pid = target->pid;

  int status = 0;
  pid_t waited = s_waitpid(target->pid, &status, false);
  if (waited < 0 && P_ERRNO != P_ECHILD) {
    u_perror("fg");
  }

  shell_foreground_pid = -1;

  if (waited > 0) {
    if (is_pid_stopped(waited)) {
      // Stopped again (e.g., via Ctrl+Z) - keep job and mark it recent
      jobs_mark_recent(target->job_id);
      char msg[256];
      int len = snprintf(msg, sizeof(msg), "[%d] suspended %s\n",
                         target->job_id, target->cmd);
      write_all(stdout_fd, msg, len);
    } else {
      int job_id = 0;
      char cmd[128];
      if (jobs_remove(waited, &job_id, cmd, sizeof(cmd))) {
        char msg[256];
        int len = snprintf(msg, sizeof(msg), "[%d] Done %s\n", job_id, cmd);
        write_all(stdout_fd, msg, len);
      }
    }
  }

  return NULL;
}

/**********************************************************
 * NICE (override priority and run a builtin)
 **********************************************************/
void* nice0(void* arg) {
  char** argv = (char**)arg;

  int stdout_fd = get_stdout_fd();

  if (!argv[1]) {
    const char* msg = "usage: nice <priority> <cmd> [args...]\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  int prio = atoi(argv[1]);
  if (prio < 0 || prio > 2) {
    const char* msg = "nice: priority must be 0,1,2\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  if (!argv[2]) {
    const char* msg = "nice: missing command\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  int argc = 0;
  while (argv[argc])
    argc++;
  int background = 0;
  if (argc > 3 && strcmp(argv[argc - 1], "&") == 0) {
    background = 1;
    argv[argc - 1] = NULL;
  }

  void* (*cmd)(void*) = find_builtin(argv[2]);
  if (!cmd) {
    const char* msg = "nice: unknown command\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  pid_t pid = s_spawn(cmd, &argv[2], STDIN_FILENO, STDOUT_FILENO);
  if (pid < 0) {
    const char* msg = "nice: failed to spawn\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  // Set the child's scheduling priority via the system call interface.
  if (s_nice(pid, prio) < 0) {
    const char* msg = "nice: failed to set priority\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
  }

  if (background) {
    // Build command string for the job table (skip "nice" and priority)
    char cmd_buf[128];
    cmd_buf[0] = '\0';
    for (int i = 2; argv[i]; i++) {
      if (i > 2)
        strncat(cmd_buf, " ", sizeof(cmd_buf) - strlen(cmd_buf) - 1);
      strncat(cmd_buf, argv[i], sizeof(cmd_buf) - strlen(cmd_buf) - 1);
    }

    int job_id = jobs_add(pid, cmd_buf, STDIN_FILENO);
    if (job_id < 0)
      job_id = 1;  // Fallback if allocation failed

    char msg[64];
    snprintf(msg, sizeof(msg), "[%d] %d\n", job_id, pid);
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  int status;
  pid_t waited = s_waitpid(pid, &status, false);
  if (waited < 0 && P_ERRNO != P_ECHILD) {
    u_perror("nice");
  }
  if (waited > 0) {
    if (is_pid_stopped(waited)) {
      // Foreground nice child was stopped; it was not a background job,
      // so just report suspension without adding to the job table.
      const char* msg = "nice: child suspended\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    } else {
      int job_id = 0;
      char cmd_buf[128];
      if (jobs_remove(waited, &job_id, cmd_buf, sizeof(cmd_buf))) {
        char msg[256];
        int len = snprintf(msg, sizeof(msg), "[%d] Done %s\n", job_id, cmd_buf);
        write_all(stdout_fd, msg, len);
      }
    }
  }
  return NULL;
}

/**********************************************************
 * NICE_PID (adjust priority of existing process)
 **********************************************************/
void* nice_pid(void* arg) {
  char** argv = (char**)arg;

  int stdout_fd = get_stdout_fd();

  if (!argv[1] || !argv[2]) {
    const char* msg = "usage: nice_pid <priority> <pid>\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  int prio = atoi(argv[1]);
  if (prio < 0 || prio > 2) {
    const char* msg = "nice_pid: priority must be 0,1,2\n";
    write_all(stdout_fd, msg, (int)strlen(msg));
    return NULL;
  }

  pid_t pid = (pid_t)atoi(argv[2]);
  if (s_nice(pid, prio) < 0) {
    if (P_ERRNO == P_ESRCH) {
      const char* msg = "nice_pid: no such process\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    } else if (P_ERRNO == P_EINVAL) {
      const char* msg = "nice_pid: invalid priority\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    } else {
      const char* msg = "nice_pid: error\n";
      write_all(stdout_fd, msg, (int)strlen(msg));
    }
  }

  return NULL;
}

/**********************************************************
 * MAN - Lists all available commands with their parameters
 **********************************************************/
void* man(void* arg) {
  (void)arg;  // Unused

  int stdout_fd = get_stdout_fd();

  // Print header
  const char* header = "Available commands:\n\n";
  write_all(stdout_fd, header, (int)strlen(header));

  // List of commands with their usage information
  struct {
    const char* name;
    const char* usage;
  } commands[] = {{"bg", "bg [JOB_ID]"},
                  {"busy", "busy"},
                  {"cat", "cat [FILE...]"},
                  {"chmod", "chmod FILE PERM"},
                  {"cp", "cp SRC DST"},
                  {"echo", "echo [ARG...]"},
                  {"fg", "fg [JOB_ID]"},
                  {"hang", "hang"},
                  {"jobs", "jobs"},
                  {"kill", "kill [-term|-stop|-cont] PID..."},
                  {"ls", "ls [FILE|DIR]"},
                  {"man", "man"},
                  {"mv", "mv SRC DST"},
                  {"nice", "nice PRIORITY CMD [ARGS...]"},
                  {"nohang", "nohang"},
                  {"orphanify", "orphanify"},
                  {"ps", "ps"},
                  {"recur", "recur"},
                  {"rm", "rm FILE..."},
                  {"sleep", "sleep SECONDS"},
                  {"touch", "touch FILE..."},
                  {"zombify", "zombify"},
                  {NULL, NULL}};

  // Print each command with its usage
  for (int i = 0; commands[i].name != NULL; i++) {
    write_all(stdout_fd, "  ", 2);
    write_all(stdout_fd, commands[i].usage, (int)strlen(commands[i].usage));
    write_all(stdout_fd, "\n", 1);
  }

  // Also mention shell built-ins
  const char* shell_builtins = "\nShell built-ins:\n  exit\n  logout\n";
  write_all(stdout_fd, shell_builtins, (int)strlen(shell_builtins));

  return NULL;
}
