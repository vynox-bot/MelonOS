#pragma once

#include <stdint.h>

/* Start the DoomGeneric engine once, optionally passing an IWAD path. */
int doomgeneric_shim_start(const char *iwad_path);

/* Return non-zero after the engine start call has been issued. */
int doomgeneric_shim_started(void);

/* Run one DoomGeneric engine frame when linked and started. */
void doomgeneric_shim_run_frame(void);

/* Pump raw keyboard events into the DoomGeneric key queue. */
void doomgeneric_shim_tick(void);

/* Enable or disable raw keyboard capture for Doom input. */
void doomgeneric_shim_set_capture_input(int enabled);

/* Return non-zero when raw keyboard capture is enabled. */
int doomgeneric_shim_capture_input(void);

/* Return non-zero if DoomGeneric engine symbols are linked into the kernel. */
int doomgeneric_shim_engine_linked(void);

/* Return the last window title requested by the DoomGeneric engine. */
void doomgeneric_shim_get_title(char *out, int maxlen);

/* Return the latest staged Doom frame buffer and its dimensions. */
const uint32_t *doomgeneric_shim_framebuffer(uint32_t *width_out,
											 uint32_t *height_out);

/* Return the number of frames staged through DG_DrawFrame(). */
uint32_t doomgeneric_shim_frame_counter(void);

/* Return the current number of queued DoomGeneric key events. */
uint32_t doomgeneric_shim_queue_depth(void);

/* Return the last mapped DoomGeneric key code and whether it was a press. */
unsigned char doomgeneric_shim_last_key(void);
int doomgeneric_shim_last_pressed(void);

/* Convert a DoomGeneric key code to a short printable label. */
void doomgeneric_shim_key_name(unsigned char key, char *out, int maxlen);

/* Error signalling — I_Error calls signal_error() instead of halting.
 * doom.c polls has_error() and shows the message in the window. */
void        doomgeneric_shim_signal_error(const char *msg);
int         doomgeneric_shim_has_error(void);
const char *doomgeneric_shim_error_msg(void);

/* Abort the running doomgeneric_Create() call via longjmp. Call from I_Error
 * to safely unwind back to doomgeneric_shim_start() without returning from a
 * noreturn function (which would crash the OS). */
void doomgeneric_shim_abort(void) __attribute__((noreturn));