#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "doomtype.h"
#include "d_ticcmd.h"
#include "i_system.h"
#include "i_timer.h"
#include "i_joystick.h"
#include "doomgeneric_shim.h"

void *malloc(size_t size);
int printf(const char *fmt, ...);
int vsnprintf(char *buffer, size_t buflen, const char *fmt, va_list args);

typedef struct {
    atexit_func_t func;
    boolean run_on_error;
} doom_exit_func_t;

static doom_exit_func_t s_exit_funcs[16];
static int s_exit_count = 0;
static ticcmd_t s_empty_ticcmd;

void I_Init(void)
{
    I_InitTimer();
    I_InitJoystick();
}

byte *I_ZoneBase(int *size)
{
    int want = 8 * 1024 * 1024;
    byte *mem = (byte *)malloc((size_t)want);
    if (!mem) {
        want = 6 * 1024 * 1024;
        mem = (byte *)malloc((size_t)want);
    }
    if (size)
        *size = mem ? want : 0;
    return mem;
}

boolean I_ConsoleStdout(void)
{
    return false;
}

ticcmd_t *I_BaseTiccmd(void)
{
    return &s_empty_ticcmd;
}

void I_Quit(void)
{
    for (int i = s_exit_count - 1; i >= 0; i--)
        s_exit_funcs[i].func();
}

void I_Error(char *error, ...)
{
    char buffer[256];
    va_list args;
    va_start(args, error);
    vsnprintf(buffer, sizeof(buffer), error, args);
    va_end(args);
    printf("DOOM ERROR: %s\n", buffer);
    for (int i = s_exit_count - 1; i >= 0; i--) {
        if (s_exit_funcs[i].run_on_error)
            s_exit_funcs[i].func();
    }
    /* Signal the shim so it stops calling doomgeneric_Tick() — this prevents
     * locking up the whole OS event loop on a fatal Doom engine error.
     * On MelonOS we return instead of halting; the shim's s_doom_fatal flag
     * ensures we are never called back into the engine after this point. */
    doomgeneric_shim_signal_error(buffer);
    doomgeneric_shim_abort();  /* longjmps to setjmp in doomgeneric_shim_start */
}

void I_Tactile(int on, int off, int total)
{
    (void)on;
    (void)off;
    (void)total;
}

boolean I_GetMemoryValue(unsigned int offset, void *value, int size)
{
    (void)offset;
    (void)value;
    (void)size;
    return false;
}

void I_AtExit(atexit_func_t func, boolean run_if_error)
{
    if (s_exit_count >= (int)(sizeof(s_exit_funcs) / sizeof(s_exit_funcs[0])))
        return;
    s_exit_funcs[s_exit_count].func = func;
    s_exit_funcs[s_exit_count].run_on_error = run_if_error;
    s_exit_count++;
}

void I_BindVariables(void)
{
}

void I_PrintStartupBanner(char *gamedescription)
{
    printf("%s\n", gamedescription);
}

void I_PrintBanner(char *text)
{
    printf("%s\n", text);
}

void I_PrintDivider(void)
{
    printf("----------------------------------------\n");
}