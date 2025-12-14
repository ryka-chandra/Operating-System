/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: PennOS signal definitions. Defines the internal signals used for
 *          inter-process communication and process control (stop, continue,
 *          terminate). These signals are used by both kernel and system-level
 *          code.
 */

#ifndef SIGNAL_H
#define SIGNAL_H

/**
 * @brief Signals defined for PennOS
 */
#define P_SIGSTOP 1  ///< Stop signal (e.g., Ctrl+Z) - suspends process execution
#define P_SIGCONT 2  ///< Continue signal - resumes a stopped process
#define P_SIGTERM 3  ///< Termination signal (e.g., Ctrl+C) - terminates process

#endif  // SIGNAL_H

