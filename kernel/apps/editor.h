#pragma once

#define EDITOR_TEXT_MAX  8192

/*
 * editor.h — Simple text editor for virtual filesystem files.
 */
void editor_open(int node_idx);

/*
 * Return non-zero when the node can be opened in the text editor.
 */
int editor_can_open(int node_idx);

/*
 * Feed one key into the active editor window.
 * Returns non-zero if the key was consumed.
 */
int editor_key(char c);
