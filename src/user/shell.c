/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Implementation of the interactive shell for PennOS. Provides
 *          command-line interface for executing commands, handling input/output
 *          redirection, pipelines, background jobs, and built-in commands.
 *          Manages job control, foreground/background process execution, and
 *          script execution. Integrates with the command parser and process
 *          management system.
 */

#define _GNU_SOURCE
#include "shell.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "builtins.h"
#include "jobs.h"
#include "logger.h"
#include "orphanify.h"
#include "stress.h"
#include "sys/p_errno.h"
#include "sys/s_fs.h"
#include "sys/sprocess.h"
#include "util/spthread.h"
#include "zombify.h"

#define SHELL_BUF_SIZE 256

// Global shutdown flag defined in pennos.c
extern volatile sig_atomic_t shutdown_flag;
// Global variable for signal handling - accessible from main process
volatile pid_t shell_foreground_pid = -1;

// Forward declarations for helpers used before their definitions.
static int handle_reaped_child(pid_t child_pid);
static void* (*lookup_builtin(const char* name))(void*);

// Builtin command lookup table
typedef struct {
  const char* name;
  void* (*func)(void*);
} builtin_cmd_t;

static const builtin_cmd_t builtins[] = {
    {"cat", cat},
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
    {"crash", crash},
    {NULL, NULL}  // sentinel
};

// Helper to execute a single script line as if it were typed at the shell
// prompt. This is a simplified path used for running executable scripts like
// "./run.sh". The script_in_fd / script_out_fd are used for child processes
// so that redirections on the script invocation (e.g., "script > out") are
// respected.
static void shell_exec_script_line(const char* line,
                                   int script_in_fd,
                                   int script_out_fd) {
  // Make a writable copy
  char buf[SHELL_BUF_SIZE];
  strncpy(buf, line, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = '\0';

  // Trim leading whitespace
  char* p = buf;
  while (*p == ' ' || *p == '\t') {
    p++;
  }
  if (*p == '\0')
    return;

  // Parse into argv (no redirection or background handling for scripts)
  char* argv[8];
  int argc = 0;
  char* saveptr = NULL;
  char* tok = strtok_r(p, " \t", &saveptr);
  while (tok && argc < 7) {
    argv[argc++] = tok;
    tok = strtok_r(NULL, " \t", &saveptr);
  }
  argv[argc] = NULL;
  if (!argv[0])
    return;

  // Handle builtin exit/logout inside scripts by setting shutdown_flag
  if (strcmp(argv[0], "exit") == 0 || strcmp(argv[0], "logout") == 0) {
    shutdown_flag = 1;
    return;
  }

  void* (*builtin_func)(void*) = lookup_builtin(argv[0]);
  if (!builtin_func) {
    const char* msg = "shell: command not found: ";
    write(STDOUT_FILENO, msg, strlen(msg));
    write(STDOUT_FILENO, argv[0], strlen(argv[0]));
    write(STDOUT_FILENO, "\n", 1);
    return;
  }

  if (strcmp(argv[0], "nice") == 0 || strcmp(argv[0], "fg") == 0 ||
      strcmp(argv[0], "bg") == 0 || strcmp(argv[0], "jobs") == 0) {
    // Special builtins run directly in the shell.
    builtin_func(argv);
  } else {
    // Normal builtin: spawn and wait in the foreground, using the same
    // input/output fds as the script invocation so that redirections on the
    // script apply to its commands. Use s_spawn_noclose so that the shell
    // (which owns script_in_fd/script_out_fd) can close them after the whole
    // script finishes.
    pid_t pid =
        s_spawn_noclose(builtin_func, argv, script_in_fd, script_out_fd);
    if (pid < 0) {
      const char* msg = "shell: failed to spawn process\n";
      write(STDOUT_FILENO, msg, strlen(msg));
      return;
    }

    shell_foreground_pid = pid;
    int status = 0;
    pid_t waited = s_waitpid(pid, &status, false);
    shell_foreground_pid = -1;

    if (waited > 0) {
      // Treat as completion (no job control for script commands)
      (void)handle_reaped_child(waited);
    }
  }

  // Reap any zombies after each script line.
  int status = 0;
  pid_t reaped;
  while ((reaped = s_waitpid(-1, &status, true)) > 0) {
    (void)handle_reaped_child(reaped);
  }
}

// Execute a script file when invoked as a command (e.g., "script" or
// "./script"). Returns 0 if we handled it (success or printed error),
// -1 if this does not look like an executable script in PennFAT.
static int run_script(const char* path, int script_in_fd, int script_out_fd) {
  if (!path || path[0] == '\0')
    return -1;

  // Strip leading "./" if present for PennFAT lookup
  const char* fname = path;
  if (fname[0] == '.' && fname[1] == '/' && fname[2] != '\0') {
    fname += 2;
  }

  // Check execute permission bit via system call
  unsigned char perm = 0;
  if (s_getperm(fname, &perm) < 0) {
    // Not a file we can stat in PennFAT; treat as "not a script"
    return -1;
  }
  if (!(perm & 1)) {
    const char* msg = "shell: permission denied: ";
    write(STDOUT_FILENO, msg, strlen(msg));
    write(STDOUT_FILENO, path, strlen(path));
    write(STDOUT_FILENO, "\n", 1);
    return 0;
  }

  int fd = s_open(fname, F_READ);
  if (fd < 0) {
    return -1;
  }

  char content[1024];
  int len = 0;
  int n;
  while ((n = s_read(fd, (int)(sizeof(content) - 1 - len), content + len)) >
         0) {
    len += n;
    if (len >= (int)sizeof(content) - 1)
      break;
  }
  s_close(fd);

  if (len <= 0)
    return 0;  // empty script

  content[len] = '\0';

  char* saveptr = NULL;
  char* line = strtok_r(content, "\n", &saveptr);
  while (line && !shutdown_flag) {
    // Skip empty/comment lines
    char* p = line;
    while (*p == ' ' || *p == '\t') {
      p++;
    }
    if (*p != '\0' && *p != '#') {
      shell_exec_script_line(p, script_in_fd, script_out_fd);
    }
    line = strtok_r(NULL, "\n", &saveptr);
  }

  return 0;
}

// Helper to handle completed children: remove from job table and report.
// Returns 1 if a "Done" line was printed, 0 otherwise.
static int handle_reaped_child(pid_t child_pid) {
  if (child_pid <= 0)
    return 0;
  int job_id = 0;
  char cmd[128];
  if (jobs_remove(child_pid, &job_id, cmd, sizeof(cmd))) {
    char msg[256];
    int len = snprintf(msg, sizeof(msg), "[%d] Done %s\n", job_id, cmd);
    write(STDOUT_FILENO, msg, (size_t)len);
    return 1;
  }
  return 0;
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

// Look up a builtin function by name
static void* (*lookup_builtin(const char* name))(void*) {
  for (int i = 0; builtins[i].name; i++) {
    if (strcmp(builtins[i].name, name) == 0) {
      return builtins[i].func;
    }
  }
  return NULL;
}

// Parse command line and handle redirection operators
// Returns: 0 on success, -1 on error
// Sets: input_fd, output_fd, and modifies argv to remove redirection operators
// Sets: same_file_handled to 1 if we handled same-file overwrite case
static int parse_args_with_redirection(char* buf,
                                       char* argv[],
                                       int max,
                                       int* input_fd,
                                       int* output_fd,
                                       int* same_file_handled) {
  *input_fd = STDIN_FILENO;
  *output_fd = STDOUT_FILENO;
  *same_file_handled = 0;

  char* input_file = NULL;
  char* output_file = NULL;
  int is_append = 0;

  // Tokenize the command line
  char* tokens[16];
  int token_count = 0;
  char* saveptr = NULL;
  char* tok = strtok_r(buf, " \t", &saveptr);

  while (tok && token_count < 16 - 1) {
    tokens[token_count++] = tok;
    tok = strtok_r(NULL, " \t", &saveptr);
  }
  tokens[token_count] = NULL;

  // Find redirection operators and extract filenames
  for (int i = 0; i < token_count; i++) {
    if (strcmp(tokens[i], "<") == 0) {
      if (i + 1 < token_count) {
        input_file = tokens[i + 1];
        tokens[i] = NULL;      // Mark for removal
        tokens[i + 1] = NULL;  // Mark filename for removal
        i++;                   // Skip the filename
      }
    } else if (strcmp(tokens[i], ">") == 0) {
      if (i + 1 < token_count) {
        output_file = tokens[i + 1];
        is_append = 0;
        tokens[i] = NULL;      // Mark for removal
        tokens[i + 1] = NULL;  // Mark filename for removal
        i++;                   // Skip the filename
      }
    } else if (strcmp(tokens[i], ">>") == 0) {
      if (i + 1 < token_count) {
        output_file = tokens[i + 1];
        is_append = 1;
        tokens[i] = NULL;      // Mark for removal
        tokens[i + 1] = NULL;  // Mark filename for removal
        i++;                   // Skip the filename
      }
    }
  }

  // Build argv without redirection operators and filenames
  int argc = 0;
  for (int i = 0; i < token_count && argc < max - 1; i++) {
    if (tokens[i] != NULL) {
      argv[argc++] = tokens[i];
    }
  }
  argv[argc] = NULL;

  // Check edge case: input and output cannot be the same file when appending
  // Regular overwrite (> file) is allowed, but append (>> file) is not
  if (input_file && output_file && strcmp(input_file, output_file) == 0 &&
      is_append) {
    // Check if this is a cat command to provide the appropriate error message
    int is_cat = (argc > 0 && argv[0] && strcmp(argv[0], "cat") == 0);
    if (is_cat) {
      const char* msg =
          "cat: input and output cannot be the same when appending\n";
      write(STDOUT_FILENO, msg, strlen(msg));
    } else {
      const char* msg =
          "shell: input and output cannot be the same when appending\n";
      write(STDOUT_FILENO, msg, strlen(msg));
    }
    return -1;
  }

  // Additional edge case: check if any file argument matches the output file
  // when appending (e.g., "cat file >> file" should be caught, but "cat file >
  // file" is allowed)
  if (output_file && is_append && argc > 0) {
    for (int i = 1; i < argc; i++) {
      if (argv[i] && strcmp(argv[i], output_file) == 0) {
        int is_cat = (argv[0] && strcmp(argv[0], "cat") == 0);
        if (is_cat) {
          const char* msg =
              "cat: input and output cannot be the same when appending\n";
          write(STDOUT_FILENO, msg, strlen(msg));
        } else {
          const char* msg =
              "shell: input and output cannot be the same when appending\n";
          write(STDOUT_FILENO, msg, strlen(msg));
        }
        return -1;
      }
    }
  }

  // Check for same-file overwrite BEFORE opening files
  int same_file_overwrite =
      (input_file && output_file && strcmp(input_file, output_file) == 0 &&
       !is_append);

  // Special handling for same-file overwrite: truncate file to zero bytes
  // For cat < file > file, the expected behavior is to erase the file (truncate
  // to 0)
  if (same_file_overwrite) {
    // Open for writing (this truncates the file to 0 bytes)
    int write_fd = s_open(output_file, F_WRITE);
    if (write_fd < 0) {
      u_perror("shell");
      return -1;
    }

    // Close immediately - file is now truncated to 0 bytes
    if (s_close(write_fd) < 0) {
      u_perror("shell");
    }

    // Mark that we've handled this case - cat should NOT run
    *same_file_handled = 1;

    // Set to standard fds (won't be used since we skip the command)
    *input_fd = STDIN_FILENO;
    *output_fd = STDOUT_FILENO;

    return 0;
  }

  // Normal case: open files for redirection
  if (input_file && *input_file) {
    *input_fd = s_open(input_file, F_READ);
    if (*input_fd < 0) {
      u_perror("shell");
      return -1;
    }
  }

  if (output_file && *output_file) {
    int mode = is_append ? F_APPEND : F_WRITE;
    *output_fd = s_open(output_file, mode);
    if (*output_fd < 0) {
      u_perror("shell");
      if (*input_fd != STDIN_FILENO) {
        s_close(*input_fd);
      }
      return -1;
    }
  }

  return 0;
}

void* shell_main(void* arg) {
  (void)arg;  // unused for now

  char buf[SHELL_BUF_SIZE];

  // Initialize job table once at shell start
  jobs_init();

  // Make stdin non-blocking so we can poll for background job completion
  // while still checking for user input using plain read().
  int stdin_flags = fcntl(STDIN_FILENO, F_GETFL, 0);
  if (stdin_flags == -1) {
    log_event("SHELL_ERROR\tfcntl_getfl");
  } else if (!(stdin_flags & O_NONBLOCK)) {
    if (fcntl(STDIN_FILENO, F_SETFL, stdin_flags | O_NONBLOCK) == -1) {
      log_event("SHELL_ERROR\tfcntl_setfl_nonblock");
    }
  }

  for (;;) {
    const char* prompt = "$ ";
    // write prompt and flush to ensure it's visible
    ssize_t pw = write(STDOUT_FILENO, prompt, strlen(prompt));
    (void)pw;              // ignore errors for now
    fsync(STDOUT_FILENO);  // Ensure prompt is visible before reading

    // Done block start
    int status_before = 0;
    pid_t reaped_before;
    int printed_done_before = 0;
    while ((reaped_before = s_waitpid(-1, &status_before, true)) > 0) {
      if (handle_reaped_child(reaped_before)) {
        printed_done_before = 1;
      }
    }
    if (printed_done_before) {
      // Re-print prompt after reporting completed background jobs.
      write(STDOUT_FILENO, prompt, strlen(prompt));
      fsync(STDOUT_FILENO);
    }
    // Done block end

    ssize_t n;

    // Poll for input using non-blocking read(), reaping completed background
    // jobs between attempts so we can print "Done" even while sitting at the
    // prompt
    while (1) {
      // Reap any completed children (non-blocking) before checking for input.
      int status_poll = 0;
      pid_t reaped_poll;
      int printed_done_poll = 0;
      while ((reaped_poll = s_waitpid(-1, &status_poll, true)) > 0) {
        if (handle_reaped_child(reaped_poll)) {
          printed_done_poll = 1;
        }
      }
      if (printed_done_poll) {
        // Re-print prompt after reporting completed background jobs.
        write(STDOUT_FILENO, prompt, strlen(prompt));
        fsync(STDOUT_FILENO);
      }

      n = read(STDIN_FILENO, buf, sizeof(buf) - 1);

      if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
          // No user input ready yet: yield so other processes (including
          // children) can run, then poll again.
          spthread_suspend_self();
          continue;
        }
        if (errno == EINTR) {
          // Interrupted by a signal: just loop; we'll reap any children at
          // the top of the loop.
          continue;
        }
        // Real error: log and exit shell.
        log_event("SHELL_EXIT\tread_error");
        return NULL;
      }

      // n >= 0 -> got something or EOF
      break;
    }

    if (n == 0) {
      // EOF (Ctrl+D)
      log_event("SHELL_EXIT\tEOF");
      write(STDOUT_FILENO, "\n", 1);
      shutdown_flag = 1;  // request global shutdown
      return NULL;
    }

    buf[n] = '\0';

    // strip trailing newline
    char* nl = strchr(buf, '\n');
    if (nl) {
      *nl = '\0';
    }

    // skip empty line
    if (buf[0] == '\0') {
      continue;
    }

    // Check for background operator before parsing (handle both "cmd &" and
    // "cmd&")
    // Check if this is a "nice" command before we strip '&'
    int is_nice = 0;
    if ((strncmp(buf, "nice", 4) == 0 && (buf[4] == ' ' || buf[4] == '\0')) ||
        (strncmp(buf, "nice_pid", 8) == 0 &&
         (buf[8] == ' ' || buf[8] == '\0'))) {
      is_nice = 1;
    }

    // Check for background operator before parsing (handle "cmd &" and "cmd&")
    int background = 0;
    size_t buf_len = strlen(buf);
    if (buf_len > 0 && buf[buf_len - 1] == '&') {
      background = 1;

      if (!is_nice) {
        // For normal commands, strip '&' (and spaces before it) so argv doesn't
        // see it
        buf[buf_len - 1] = '\0';
        while (buf_len > 1 && buf[buf_len - 2] == ' ') {
          buf[buf_len - 2] = '\0';
          buf_len--;
        }
      }
    }

    // Parse command with redirection support
    char* argv[8];
    int input_fd = STDIN_FILENO;
    int output_fd = STDOUT_FILENO;
    int same_file_handled =
        0;  // Flag to track if we handled same-file overwrite

    // Make a working copy of buf for parsing (parse_args_with_redirection
    // modifies it)
    char buf_work[SHELL_BUF_SIZE];
    strncpy(buf_work, buf, sizeof(buf_work) - 1);
    buf_work[sizeof(buf_work) - 1] = '\0';

    if (parse_args_with_redirection(buf_work, argv, 8, &input_fd, &output_fd,
                                    &same_file_handled) < 0) {
      // Error message already printed
      continue;
    }

    // If we already handled same-file overwrite, skip running the command
    if (same_file_handled) {
      continue;
    }

    if (argv[0] == NULL) {
      // Close file descriptors if they were opened
      if (input_fd != STDIN_FILENO) {
        s_close(input_fd);
      }
      if (output_fd != STDOUT_FILENO) {
        s_close(output_fd);
      }
      continue;
    }

    // Build a simple command string from argv (without redirection) for jobs
    char job_cmd[SHELL_BUF_SIZE];
    job_cmd[0] = '\0';
    for (int i = 0; argv[i]; i++) {
      if (i > 0) {
        strncat(job_cmd, " ", sizeof(job_cmd) - strlen(job_cmd) - 1);
      }
      strncat(job_cmd, argv[i], sizeof(job_cmd) - strlen(job_cmd) - 1);
    }

    // Handle builtin exit/logout (run directly in shell, don't spawn)
    if (strcmp(argv[0], "exit") == 0 || strcmp(argv[0], "logout") == 0) {
      // Close file descriptors if they were opened
      if (input_fd != STDIN_FILENO) {
        s_close(input_fd);
      }
      if (output_fd != STDOUT_FILENO) {
        s_close(output_fd);
      }
      log_event("SHELL_EXIT\tuser_requested");
      // Signal the scheduler/main loop to shut down PennOS
      shutdown_flag = 1;
      return NULL;
    }

    // Look up builtin command
    void* (*builtin_func)(void*) = lookup_builtin(argv[0]);

    if (builtin_func) {
      if (strcmp(argv[0], "nice") == 0 || strcmp(argv[0], "fg") == 0 ||
          strcmp(argv[0], "bg") == 0 || strcmp(argv[0], "jobs") == 0) {
        // Special-case builtins that run directly in the shell process.
        if (input_fd != STDIN_FILENO) {
          s_close(input_fd);
        }
        if (output_fd != STDOUT_FILENO) {
          s_close(output_fd);
        }
        builtin_func(argv);
      } else {
        // If this is a background `cat` that would read from stdin (no file
        // arguments, no input redirection), print an error and do not start a
        // background job.
        if (background && strcmp(argv[0], "cat") == 0 && argv[1] == NULL &&
            input_fd == STDIN_FILENO) {
          const char* msg =
              "cat: cannot run in background when reading from stdin\n";
          write(STDOUT_FILENO, msg, strlen(msg));
          if (input_fd != STDIN_FILENO) {
            s_close(input_fd);
          }
          if (output_fd != STDOUT_FILENO) {
            s_close(output_fd);
          }
          continue;
        }

        // Normal builtin: spawn as a separate process with redirection
        pid_t pid = s_spawn(builtin_func, argv, input_fd, output_fd);

        if (pid < 0) {
          u_perror("shell");
          // Close file descriptors if spawn failed
          if (input_fd != STDIN_FILENO) {
            s_close(input_fd);
          }
          if (output_fd != STDOUT_FILENO) {
            s_close(output_fd);
          }
          continue;
        }

        if (background) {
          // Background job: register in job table, print job number and PID,
          // don't wait
          int job_id = jobs_add(pid, job_cmd, input_fd);
          if (job_id < 0)
            job_id = 1;  // Fallback if allocation failed

          char msg[64];
          int len = snprintf(msg, sizeof(msg), "[%d] %d\n", job_id, pid);
          write(STDOUT_FILENO, msg, (size_t)len);

          int status = 0;
          pid_t reaped;
          while ((reaped = s_waitpid(-1, &status, true)) > 0) {
            (void)handle_reaped_child(reaped);
          }
          // Note: s_waitpid returns 0 when nohang=true and no child ready, or
          // -1 on error We only report errors that aren't expected (like ECHILD
          // when no children)
          if (reaped < 0 && P_ERRNO != P_ECHILD) {
            u_perror("shell");
          }
        } else {
          // Foreground job: wait for it to finish
          shell_foreground_pid = pid;
          int status = 0;
          pid_t waited = s_waitpid(pid, &status, false);
          shell_foreground_pid = -1;
          if (waited < 0 && P_ERRNO != P_ECHILD) {
            u_perror("shell");
          }
          if (waited > 0) {
            if (is_pid_stopped(waited)) {
              // Child was stopped (Ctrl+Z) - ensure it is a tracked job
              job_t* existing = jobs_find_by_pid(waited);
              int job_id;
              const char* cmd_str;
              if (!existing) {
                job_id = jobs_add(waited, job_cmd, input_fd);
                if (job_id < 0)
                  job_id = 1;
                cmd_str = job_cmd;
              } else {
                jobs_mark_recent(existing->job_id);
                job_id = existing->job_id;
                cmd_str = existing->cmd;
              }
              char msg[256];
              int len = snprintf(msg, sizeof(msg), "[%d] suspended %s\n",
                                 job_id, cmd_str);
              write(STDOUT_FILENO, msg, (size_t)len);
            } else {
              // Child exited - treat as completion
              (void)handle_reaped_child(waited);
            }
          }
        }
        // Note: File descriptors are closed by the child process after dup2
      }
    } else {
      // Unknown command: try to run it as an executable script stored in
      // PennFAT. If run_script returns 0, it has handled execution or printed
      // an error (including permission denied); in that case, skip the
      // "command not found" message.
      int script_result = run_script(argv[0], input_fd, output_fd);
      if (script_result != 0) {
        // Not a script - log and report "command not found".
        log_event("SHELL_CMD\t%s", buf);
        const char* msg = "shell: command not found: ";
        write(STDOUT_FILENO, msg, strlen(msg));
        write(STDOUT_FILENO, argv[0], strlen(argv[0]));
        write(STDOUT_FILENO, "\n", 1);
      }

      // Close file descriptors if they were opened (for both script and
      // non-script cases).
      if (input_fd != STDIN_FILENO) {
        if (s_close(input_fd) < 0) {
          u_perror("shell");
        }
      }
      if (output_fd != STDOUT_FILENO) {
        if (s_close(output_fd) < 0) {
          u_perror("shell");
        }
      }
    }

    // Reap any zombies (SIGCHLD handling) after each command
    int status = 0;
    pid_t reaped;
    while ((reaped = s_waitpid(-1, &status, true)) > 0) {
      (void)handle_reaped_child(reaped);
    }
    // Note: s_waitpid returns 0 when nohang=true and no child ready, or -1 on
    // error We only report errors that aren't expected (like ECHILD when no
    // children)
    if (reaped < 0 && P_ERRNO != P_ECHILD) {
      u_perror("shell");
    }
  }

  return NULL;
}
