/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Event logging interface for PennOS. Defines logging functions for
 *          process lifecycle events, scheduling events, and system state
 *          changes. Provides thread-safe event logging to disk for debugging
 *          and analysis of process management and scheduling behavior.
 */

#ifndef LOGGER_H
#define LOGGER_H

#include "kernel/pcb.h"

// Initialize logging; writes to log/<filename>
void init_logger(const char* filename);

// Close logger
void close_logger(void);

// Generic print
void log_event(const char* fmt, ...);

// ------------------------
// TICK / SCHEDULE
// ------------------------

// [ticks] TICK running=PID   (diagnostic only)
void logger_log_tick(int tick, int running_pid);

// [ticks] SCHEDULE PID QUEUE PROCESS_NAME
void logger_log_schedule(int tick, pcb_t* p, int queue);

// ------------------------
// LIFE-CYCLE EVENTS
// ------------------------

void logger_event_create(int tick, pcb_t* p);
void logger_event_signaled(int tick, pcb_t* p);
void logger_event_exited(int tick, pcb_t* p);
void logger_event_zombie(int tick, pcb_t* p);
void logger_event_orphan(int tick, pcb_t* p);
void logger_event_waited(int tick, pcb_t* p, pid_t reaper_pid);

// ------------------------
// NICE EVENT
// ------------------------

// [ticks] NICE PID OLD_NICE NEW_NICE NAME
void logger_event_nice(int tick, pcb_t* p, int old_nice, int new_nice);

// ------------------------
// BLOCK / UNBLOCK
// ------------------------

void logger_event_blocked(int tick, pcb_t* p);
void logger_event_unblocked(int tick, pcb_t* p);

// ------------------------
// STOP / CONTINUE
// ------------------------

void logger_event_stopped(int tick, pcb_t* p);
void logger_event_continued(int tick, pcb_t* p);

#endif  // LOGGER_H
