#pragma once

/* Returns the current UTC offset in minutes (e.g. +60 for UTC+1). */
int  timezone_offset_minutes(void);

/* Set the UTC offset in minutes (called by settings). */
void timezone_set_offset(int minutes);
