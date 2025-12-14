/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Standalone PennFAT filesystem tool and command-line interface.
 *          Provides a user-friendly CLI for filesystem operations including
 *          formatting (mkfs), mounting/unmounting, and file operations (ls,
 *          touch, cat, mv, etc.). Can run independently or be integrated into
 *          the PennOS shell environment.
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "k_fs.h"
#include "parser.h"

static void install_signals(void) {
  struct sigaction sa = {0};
  sa.sa_handler = SIG_IGN;  // ignore Ctrl-C and Ctrl-Z
  sigaction(SIGINT, &sa, NULL);
  sigaction(SIGTSTP, &sa, NULL);
}

static void perr(const char* msg) {
  dprintf(STDERR_FILENO, "error: %s (FS_ERRNO=%d)\n", msg, FS_ERRNO);
}

/* ---------- helpers for cat ---------- */

/* host stdout/stderr writer (fd is a host fd like 1) */
static int cat_files_to_host_fd(int outfd, int argc, char** argv) {
  char buf[4096];
  for (int i = 0; i < argc; i++) {
    int fd = k_open(argv[i], F_READ);
    if (fd < 0) {
      dprintf(STDERR_FILENO, "%s error: cannot open the file\n",
              argv[i]);  // print to STDERR
      return -1;
    }
    while (1) {
      int r = k_read(fd, (int)sizeof(buf), buf);
      if (r < 0) {
        perr("read");
        k_close(fd);
        return -1;
      }
      if (r == 0)
        break;
      ssize_t off = 0;
      while (off < r) {
        ssize_t w = write(outfd, buf + off, (size_t)(r - off));
        if (w < 0) {
          perror("write");
          k_close(fd);
          return -1;
        }
        off += w;
      }
    }
    k_close(fd);
  }
  return 0;
}

/* PennFAT file writer (outfd is a PennFAT fd) */
static int cat_files_to_fs_fd(int outfsfd, int argc, char** argv) {
  char buf[4096];
  for (int i = 0; i < argc; i++) {
    int fd = k_open(argv[i], F_READ);
    if (fd < 0) {
      dprintf(STDERR_FILENO, "%s error: cannot open the file\n",
              argv[i]);  // print to STDERR
      perr("open");
      return -1;
    }
    while (1) {
      int r = k_read(fd, (int)sizeof(buf), buf);
      if (r < 0) {
        perr("read");
        k_close(fd);
        return -1;
      }
      if (r == 0)
        break;
      int off = 0;
      while (off < r) {
        int w = k_write(outfsfd, buf + off, r - off);
        if (w < 0) {
          perr("k_write");
          k_close(fd);
          return -1;
        }
        off += w;
      }
    }
    k_close(fd);
  }
  return 0;
}

/* ---------- helper for cp ---------- */

static void cmd_cp(int argc, char** argv) {
  const size_t BUFSZ = 4096;
  char buf[4096];

  /* cp -h SRC DEST   (host -> PennFAT) */
  if (argc == 4 && strcmp(argv[1], "-h") == 0) {
    const char *src = argv[2], *dst = argv[3];
    int hfd = open(src, O_RDONLY);
    if (hfd < 0) {
      perror("cp host open");
      return;
    }
    if (!k_is_mounted()) {
      fprintf(stderr, "cp: filesystem not mounted\n");
      close(hfd);
      return;
    }
    int ffd = k_open(dst, F_WRITE);
    if (ffd < 0) {
      perr("k_open dst");
      close(hfd);
      return;
    }

    ssize_t n;
    while ((n = read(hfd, buf, BUFSZ)) > 0) {
      int off = 0;
      while (off < n) {
        int w = k_write(ffd, buf + off, (int)(n - off));
        if (w < 0) {
          perr("k_write");  // error occurred here while writing due to running
                            // out of space
          k_close(ffd);
          close(hfd);
          return;
        }
        off += w;
      }
    }
    if (n < 0)
      perror("cp host read");

    k_close(ffd);
    close(hfd);
    return;
  }

  /* cp SRC -h DEST   (PennFAT -> host) */
  if (argc == 4 && strcmp(argv[2], "-h") == 0) {
    const char *src = argv[1], *dst = argv[3];
    if (!k_is_mounted()) {
      fprintf(stderr, "cp: filesystem not mounted\n");
      return;
    }
    int ffd = k_open(src, F_READ);
    if (ffd < 0) {
      dprintf(STDERR_FILENO, "%s error: cannot open the file\n",
              src);  // print to STDERR
      return;
    }
    int hfd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (hfd < 0) {
      perror("cp host create");
      k_close(ffd);
      return;
    }

    while (1) {
      int r = k_read(ffd, (int)BUFSZ, buf);
      if (r < 0) {
        perr("k_read");
        break;
      }
      if (r == 0)
        break;
      int off = 0;
      while (off < r) {
        ssize_t w = write(hfd, buf + off, (size_t)(r - off));
        if (w < 0) {
          perror("cp host write");
          k_close(ffd);
          close(hfd);
          return;
        }
        off += (int)w;
      }
    }

    close(hfd);
    k_close(ffd);
    return;
  }

  if (argc == 3) {
    const char *src = argv[1], *dst = argv[2];
    if (!k_is_mounted()) {
      fprintf(stderr, "cp: filesystem not mounted\n");
      return;
    }
    int in = k_open(src, F_READ);
    if (in < 0) {
      dprintf(STDERR_FILENO, "%s error: cannot open the file\n",
              src);  // print to STDERR
      return;
    }
    int out = k_open(dst, F_WRITE);
    if (out < 0) {
      perr("k_open dst");
      k_close(in);
      return;
    }

    while (1) {
      int r = k_read(in, (int)BUFSZ, buf);
      if (r < 0) {
        perr("k_read");
        break;
      }
      if (r == 0)
        break;
      int off = 0;
      while (off < r) {
        int w = k_write(out, buf + off, r - off);
        if (w < 0) {
          perr("k_write");
          k_close(in);
          k_close(out);
          return;
        }
        off += w;
      }
    }
    k_close(out);
    k_close(in);
    return;
  }

  fprintf(stderr, "cp: usage: cp [-h] SRC DEST  |  cp SRC -h DEST\n");
}

int main(void) {
  install_signals();

  char* line = NULL;
  size_t cap = 0;

  for (;;) {
    dprintf(STDOUT_FILENO, "pennfat# ");
    ssize_t r = getline(&line, &cap, stdin);
    if (r < 0) {
      dprintf(STDOUT_FILENO, "\n");
      break;
    }  // Ctrl+D

    struct parsed_command* pcmd = NULL;
    int perrno = parse_command(line, &pcmd);
    if (perrno != 0) {
      switch (perrno) {
        case UNEXPECTED_FILE_INPUT:
          dprintf(STDERR_FILENO, "parse: unexpected '<'\n");
          break;
        case UNEXPECTED_FILE_OUTPUT:
          dprintf(STDERR_FILENO, "parse: unexpected '>'\n");
          break;
        case UNEXPECTED_PIPELINE:
          dprintf(STDERR_FILENO, "parse: unexpected '|'\n");
          break;
        case UNEXPECTED_AMPERSAND:
          dprintf(STDERR_FILENO, "parse: unexpected '&'\n");
          break;
        case EXPECT_INPUT_FILENAME:
          dprintf(STDERR_FILENO, "parse: expected input filename\n");
          break;
        case EXPECT_OUTPUT_FILENAME:
          dprintf(STDERR_FILENO, "parse: expected output filename\n");
          break;
        case EXPECT_COMMANDS:
          dprintf(STDERR_FILENO, "parse: expected command\n");
          break;
        default:
          perror("parse_command");
      }
      continue;
    }
    if (pcmd == NULL || pcmd->num_commands == 0) {
      free(pcmd);
      continue;
    }
    if (pcmd->num_commands > 1) {
      dprintf(STDERR_FILENO, "pipelines not supported in standalone pennfat\n");
      free(pcmd);
      continue;
    }

    char** args = pcmd->commands[0];
    if (args == NULL || args[0] == NULL) {
      free(pcmd);
      continue;
    }

    /* --- special: mkfs/mount/unmount (allowed even when not mounted) --- */
    if (strcmp(args[0], "mkfs") == 0) {
      if (args[1] && args[2] && args[3] && !args[4]) {
        int fb = atoi(args[2]);
        int cfg = atoi(args[3]);
        if (k_mkfs(args[1], fb, cfg) < 0)
          perr("mkfs");
      } else {
        dprintf(STDERR_FILENO,
                "usage: mkfs FS_NAME FAT_BLOCKS BLK_CFG(0..4)\n");
      }
      free(pcmd);
      continue;
    }
    if (strcmp(args[0], "mount") == 0) {
      if (args[1] && !args[2]) {
        if (k_is_mounted())
          dprintf(STDERR_FILENO, "unexpected command (already mounted)\n");
        else if (k_fat_mount(args[1]) < 0)
          perr("mount");
      } else {
        dprintf(STDERR_FILENO, "usage: mount FS_NAME\n");
      }
      free(pcmd);
      continue;
    }
    if (strcmp(args[0], "unmount") == 0) {
      if (args[1]) {
        dprintf(STDERR_FILENO, "usage: unmount\n");
      } else if (!k_is_mounted()) {
        dprintf(STDERR_FILENO, "unexpected command (no fs mounted)\n");
      } else if (k_fat_unmount() < 0) {
        perr("unmount");
      }
      free(pcmd);
      continue;
    }

    /* Beyond this point, FS must be mounted */
    if (!k_is_mounted()) {
      dprintf(STDERR_FILENO, "unexpected command (no fs mounted)\n");
      free(pcmd);
      continue;
    }

    /* --- dispatch built-ins --- */
    if (strcmp(args[0], "ls") == 0) {
      if (!args[1]) {
        if (k_ls(NULL) < 0)
          perr("ls");
      } else {
        for (int i = 1; args[i]; i++)
          if (k_ls(args[i]) < 0)
            perr("ls");
      }
      free(pcmd);
      continue;
    }

    if (strcmp(args[0], "touch") == 0) {
      if (!args[1])
        dprintf(STDERR_FILENO, "usage: touch FILE...\n");
      else
        for (int i = 1; args[i]; i++)
          if (k_touch(args[i]) < 0)
            perr("touch");
      free(pcmd);
      continue;
    }

    if (strcmp(args[0], "mv") == 0) {
      if (args[1] && args[2] && !args[3]) {
        if (k_mv(args[1], args[2]) < 0)
          dprintf(STDERR_FILENO, "mv error: cannot rename %s to %s \n", args[1],
                  args[2]);  // print to STDERR
      } else {
        dprintf(STDERR_FILENO, "usage: mv SRC DST\n");
      }
      free(pcmd);
      continue;
    }

    if (strcmp(args[0], "rm") == 0) {
      if (!args[1])
        dprintf(STDERR_FILENO, "usage: rm FILE...\n");
      for (int i = 1; args[i]; i++)
        if (k_unlink(args[i]) < 0)
          dprintf(STDERR_FILENO, "rm error: cannot remove %s\n",
                  args[1]);  // print to STDERR
      free(pcmd);
      continue;
    }

    if (strcmp(args[0], "chmod") == 0) {
      if (args[1] && args[2] && !args[3]) {
        int perm = (int)strtol(args[1], NULL, 8);
        if (k_chmod(args[2], (uint8_t)perm) < 0)
          perr("chmod");
      } else {
        dprintf(STDERR_FILENO,
                "usage: chmod PERM FILE  (PERM octal: 6, 4, 7)\n");
      }
      free(pcmd);
      continue;
    }

    /*
         cat -w OUT: read from stdin, overwrite OUT
         cat -a OUT: read from stdin, append to OUT
    */
    if (strcmp(args[0], "cat") == 0) {
      /* Supported forms:
       *   cat                     -> read from stdin, print to stdout
       *   cat FILE ...            -> print to stdout
       *   cat FILE ... -w OUT     -> overwrite OUT
       *   cat FILE ... -a OUT     -> append to OUT
       *   cat -w OUT              -> read from stdin, overwrite OUT
       *   cat -a OUT              -> read from stdin, append to OUT
       */
      int argc_cat = 0;
      while (args[argc_cat])
        argc_cat++;

      if (argc_cat < 2 && !pcmd->stdin_file) {
        // No args: read from stdin, print to stdout (until EOF / Ctrl+D)
        char buf[4096];
        for (;;) {
          ssize_t r = read(STDIN_FILENO, buf, sizeof buf);
          if (r < 0) {
            if (errno == EINTR)
              continue;  // retry if interrupted
            perror("cat: read stdin");
            break;
          }
          if (r == 0)
            break;  // EOF

          ssize_t off = 0;
          while (off < r) {
            ssize_t w = write(STDOUT_FILENO, buf + off, (size_t)(r - off));
            if (w < 0) {
              if (errno == EINTR)
                continue;  // retry write
              perror("cat: write stdout");
              free(pcmd);
              continue;
            }
            off += w;
          }
        }
        free(pcmd);
        continue;
      }

      /* Handle: cat -w OUT   or   cat -a OUT  (read from terminal) */
      if (argc_cat == 3 &&
          (strcmp(args[1], "-w") == 0 || strcmp(args[1], "-a") == 0)) {
        int mode = (strcmp(args[1], "-w") == 0) ? F_WRITE : F_APPEND;
        const char* outname = args[2];

        int outfs = k_open(outname, mode);
        if (outfs < 0) {
          perr("cat: open out");
          free(pcmd);
          continue;
        }

        char buf[4096];
        for (;;) {
          ssize_t r = read(STDIN_FILENO, buf,
                           sizeof(buf));  // read from terminal (stdin)
          if (r < 0) {
            perror("cat stdin read");
            break;
          }
          if (r == 0)  // EOF (Ctrl+D)
            break;

          int off = 0;
          while (off < r) {
            int w = k_write(outfs, buf + off, (int)(r - off));
            if (w < 0) {
              perr("cat: k_write");
              k_close(outfs);
              free(pcmd);
              continue;
            }
            off += w;
          }
        }

        k_close(outfs);
        free(pcmd);
        continue;
      }

      /* Otherwise: cat FILE... [ -w OUT | -a OUT ] */

      int mode = 0;
      const char* outname = NULL;
      int first_file = 1;
      int last_file = argc_cat - 1;  // inclusive

      /* Check for trailing -w OUT / -a OUT */
      if (argc_cat >= 4 && (strcmp(args[argc_cat - 2], "-w") == 0 ||
                            strcmp(args[argc_cat - 2], "-a") == 0)) {
        mode = (strcmp(args[argc_cat - 2], "-w") == 0) ? F_WRITE : F_APPEND;
        outname = args[argc_cat - 1];
        last_file = argc_cat - 3;  // files are args[1..last_file]
      }

      if (last_file < first_file) {
        dprintf(STDERR_FILENO,
                "usage: cat FILE... [-w OUT] | cat FILE... [-a OUT] | "
                "cat -w OUT | cat -a OUT\n");
        free(pcmd);
        continue;
      }

      int in_argc = last_file - first_file + 1;
      char** in_argv = &args[first_file];

      if (mode == 0) {
        /* cat FILE... -> stdout */
        (void)cat_files_to_host_fd(1, in_argc, in_argv);
      } else {
        /* cat FILE... -w OUT  or  cat FILE... -a OUT */
        int outfs = k_open(outname, mode);
        if (outfs < 0) {
          perr("cat: open out");
          free(pcmd);
          continue;
        }
        (void)cat_files_to_fs_fd(outfs, in_argc, in_argv);
        k_close(outfs);
      }

      free(pcmd);
      continue;
    }

    if (strcmp(args[0], "cp") == 0) {
      /* Route to helper. Argc for this stage is the count until NULL */
      int argc_stage = 0;
      while (args[argc_stage])
        argc_stage++;
      cmd_cp(argc_stage, args);
      free(pcmd);
      continue;
    }

    dprintf(STDERR_FILENO, "pennfat: command not found: %s\n", args[0]);
    free(pcmd);
  }

  free(line);
  return 0;
}
