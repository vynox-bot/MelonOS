#pragma once

/*
 * files.h — Virtual filesystem browser window
 */
void files_open(void);

/*
 * Feed one key into the Files app when it is waiting for text input.
 * Returns non-zero if the key was consumed.
 */
int files_key(char c);
