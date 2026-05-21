#pragma once

/*
 * settings.h — Settings window
 * Tabs: About | Display | Theme | Date & Time
 */

/* Open settings (last active tab). */
void settings_open(void);

/* Open settings and switch directly to the Date & Time (timezone) tab. */
void settings_open_datetime(void);

/* Forward keypresses from the main loop. Returns 1 if consumed. */
int  settings_key(char k);
