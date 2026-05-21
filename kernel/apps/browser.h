#pragma once

/*
 * browser.h — Simple HTTP browser app.
 *
 * Fetches a URL over plain TCP/HTTP and displays the response
 * in a resizable window. Opens from the Start menu.
 */
void browser_open(void);

/* Open browser and render an HTML file directly from the VFS.
 * node_idx: vfs node index of the .html/.htm file. */
void browser_open_vfs(int node_idx);

/* Called from the kernel event loop for every keypress.
 * Returns 1 if the browser is open+focused and consumed the key. */
int  browser_key(char c);
