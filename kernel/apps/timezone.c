/*
 * timezone.c — UTC offset state (UI lives in settings.c, Date & Time tab).
 */
#include "timezone.h"

static int s_offset_min = 0;

int  timezone_offset_minutes(void) { return s_offset_min; }
void timezone_set_offset(int min)  { s_offset_min = min; }
