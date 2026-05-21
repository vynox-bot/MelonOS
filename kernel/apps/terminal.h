#pragma once
#include <stdint.h>

/*
 * terminal.h — Simple terminal window
 *
 * Open the terminal by clicking "Terminal" on the taskbar or start menu.
 * The window has a "> " prompt and accepts typed text.  Pressing Enter
 * runs the command; unrecognised commands print "Unknown command: <cmd>".
 */

/* Open (or bring to front if already open) the terminal window. */
void terminal_open(void);

/*
 * Open the terminal, then run the MelonScript file at the given VFS path.
 * Output from the script streams into the terminal window line by line.
 */
void terminal_run_file(const char *vfs_path);

/*
 * Feed one character from keyboard_poll() into the active terminal.
 * Does nothing if no terminal window is open.
 */
void terminal_key(char c);

/*
 * Write len bytes from buf to the terminal output, splitting on newlines.
 * Intended for use by the syscall handler (SYS_WRITE fd=1).
 * Opens the terminal window if it is not already open.
 */
void terminal_write(const char *buf, int len);
