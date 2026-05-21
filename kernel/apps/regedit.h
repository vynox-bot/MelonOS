#pragma once

/*
 * regedit.h — Registry Editor application
 *
 * Two-pane window: left = key tree, right = values list.
 * Supports selecting keys/values, editing values, creating new values,
 * and deleting values.
 *
 * Call regedit_open() to open (or focus) the window.
 * Call regedit_key(c) from the kernel event loop when text input is active.
 *
 * Call regedit_maybe_shutdown() before launching any app — it checks the
 * HKCU\Software\MelonOS :: ShutOnApp value and powers off if it equals "1".
 */
void regedit_open(void);
int  regedit_key(char c);
void regedit_maybe_shutdown(void);
