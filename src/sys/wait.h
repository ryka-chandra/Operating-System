/*
 * CS5480 PennOS
 *
 * Authors: Angelina Zheng, Millie Gu, Grace Ye, Ryka Chandra
 *
 * Purpose: Wait status encoding macros for s_waitpid(). Provides macros to
 *          interpret the status value returned by s_waitpid(), similar to
 *          POSIX WIFEXITED, WIFSTOPPED, and WIFSIGNALED macros. Defines the
 *          bit encoding scheme used to represent process termination status.
 */

#ifndef WAIT_H
#define WAIT_H

// Exit status encoding: Normal exits use 0-255. Signal terminations use
// P_EXIT_STATUS_SIGNAL_BASE + signal_number to distinguish from normal exits.
#define P_EXIT_STATUS_SIGNAL_BASE 256  ///< Base value for encoding signal terminations

// Status encoding bit positions
#define P_STATUS_STOPPED_BIT  (1 << 8)   ///< Bit 8: process was stopped
#define P_STATUS_SIGNALED_BIT (1 << 9)   ///< Bit 9: process was killed by signal
#define P_STATUS_MASK         ((1 << 8) | (1 << 9))  ///< Bits 8-9: state indicator mask

/**
 * @brief Return true if the child terminated normally (by s_exit or returning)
 *
 * @param status The status value returned by s_waitpid()
 */
#define P_WIFEXITED(status) (((status) & P_STATUS_MASK) == 0)

/**
 * @brief Return true if the child was stopped by a signal (via s_kill with
 *        P_SIGSTOP)
 *
 * @param status The status value returned by s_waitpid()
 */
#define P_WIFSTOPPED(status) (((status) & P_STATUS_STOPPED_BIT) != 0)

/**
 * @brief Return true if the child was terminated by a signal (via s_kill with
 *        P_SIGTERM)
 *
 * @param status The status value returned by s_waitpid()
 */
#define P_WIFSIGNALED(status) (((status) & P_STATUS_SIGNALED_BIT) != 0)

#endif  // WAIT_H

