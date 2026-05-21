#pragma once

#include <stdint.h>

/* Open or focus the Doom window, using the first WAD found in /wads/. */
void doom_open(void);

/* Open or focus the Doom window, launching with a specific VFS path. */
void doom_open_wad(const char *vfs_path);

/* Periodic refresh/update hook driven by timer ticks. */
void doom_tick(uint32_t elapsed_ticks);

/* Return non-zero while the focused Doom window should swallow text input. */
int doom_consumes_text_input(void);