
# PennOS

PennOS is a user‑level teaching operating system implementing process management, scheduling, system calls, a FAT‑style file system, and a functional shell supporting job control, redirection, and script execution. The system is built in C and uses user‑level threading to simulate kernel preemption and process switching.

# Team Members

Millie Gu (gumillie)  
Ryka Chandra (ryka)  
Grace Ye (yegrace)  
Angelina Zheng (a7zheng)

# Submitted Source Files

```
Makefile
README.md
bin/
d1/
d2/
d3/
doc/
  README.md
log/
  pennos.log
  test-shell-sigusr2-log
midfs/
obj/
  builtins/
  kernel/
    kprocess.o
    scheduler.o
  pennfat/
    k_fs.o
    parser.o
  sys/
    s_fs.o
    sprocess.o
  util/
    spthread.o
src/
  init.o
  kernel/
    kprocess.c
    kprocess.h
    pcb.h
    scheduler.c
    scheduler.h
    signal.h
  logger.c
  logger.h
  pennfat/
    k_fs.c
    k_fs.h
    parser.c
    parser.h
    pennfat.c
    pennfat.o
  pennos.c
  shell.o
  stress.o
  sys/
    builtins.o
    jobs.o
    orphanify.o
    p_errno.c
    p_errno.h
    perrno.o
    s_fs.c
    s_fs.h
    sprocess.c
    sprocess.h
    wait.h
    zombify.o
  user/
    builtins.c
    builtins.h
    init.c
    init.h
    jobs.c
    jobs.h
    orphanify.c
    orphanify.h
    shell.c
    shell.h
    stress.c
    stress.h
    zombify.c
    zombify.h
  util/
    spthread.c
    spthread.h
test-shell-log/
tests/
  sched-demo.c
  test-prio.c
  test-proc-create.c
  test-sched-switch.c
  test-scheduler.c
  test-shell-sigusr2.c
  test-shell.c
```

# Compilation Instructions

Build the system

```
make clean
make
```

Run PennOS

```
./bin/pennos
```

Test binaries can also be run

```
./bin/sched-demo
./bin/test-shell
./bin/test-shell-sigusr2
./bin/test-prio
```

Exit PennOS

```
exit
```

# Overview of Work Accomplished

We implemented a complete user‑level OS including  
* process creation and cleanup  
* parent–child relationships, zombie reaping, and orphan reassignment  
* signal handling for stop, continue, and termination  
* a multilevel priority scheduler with round‑robin inside each level  
* timer‑based preemption  
* sleep and wakeup using tick counters  
* job control and background execution in the shell  
* command parsing with support for redirection and pipelines  
* shell script execution with persistent redirection  
* a FAT‑style file system with linked block allocation and automatic growth  
* user‑level threads to simulate process switching and blocking  

# Description of Code and Code Layout

## src/kernel
Implements PCB management, process creation, cleanup, waitpid, signal transitions, scheduling policies, tick‑based preemption, sleep, and wakeup. It is responsible for RUNNABLE, RUNNING, BLOCKED, STOPPED, and ZOMBIED state handling.

## src/sys
System call layer used by user programs and the shell. Provides the interface for spawning processes, waiting, killing, sleeping, and file operations.

## src/user
Implements user‑level programs and shell components including builtins, stress tests, zombify, orphanify, and the interactive shell. Handles parsing, job control, scripts, and redirection.

## src/pennfat
Implements FAT‑style file system operations including block allocation, directory entry management, file metadata, and read/write traversal of FAT chains.

## src/util
Contains spthread (user‑level threading), queues, and logging utilities used throughout the kernel and shell.

## tests
Includes test harnesses for the scheduler, process creation, switching, and shell behavior.

## bin, obj, log
bin contains compiled executables  
obj contains intermediate build objects  
log stores runtime logs used for evaluation and debugging

# General Comments

The system was designed to ensure correct synchronization across all scheduler and kernel operations. All state updates and queue modifications occur under appropriate locks to prevent race conditions when processes block, wake, or exit mid‑quantum. Redirection in scripts is preserved across lines. Comprehensive logging is included to help validate scheduling fairness and correct process behavior across all demos. The implementation is stable across stress tests and conforms to CIS 5480 specifications.
