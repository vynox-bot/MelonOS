#pragma once
#include <stdint.h>
/*
 * desktop.h — Desktop wallpaper + taskbar painter + desktop icons.
 */
void desktop_draw(void);
void desktop_draw_region(int32_t rx, int32_t ry, uint32_t rw, uint32_t rh);
void desktop_load_config(void);
void desktop_set_theme(int theme);
int  desktop_get_theme(void);

/* Desktop icons — drawn on the wallpaper, clickable shortcuts */
void desktop_draw_icons(void);
int  desktop_icon_hit(uint32_t cx, uint32_t cy);   /* returns icon index or -1 */
void desktop_icon_launch(int idx);                  /* launch the app at index */
int  desktop_icon_dblclick(uint32_t cx, uint32_t cy, uint32_t tick); /* returns 1 if double-click launched */