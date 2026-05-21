#include "syscall.h"

int main(void)
{
    const char *msg = "hello from melonos!\n";

    /* use _strlen */
    int len = _strlen(msg);

    /* use sys_write */
    sys_write(STDOUT_FILENO, msg, len);

    /* use print */
    print("using print()\n");

    /* use println */
    println("using println()");

    /* use _syscall3 directly */
    _syscall3(
        SYS_WRITE,
        STDOUT_FILENO,
        (uint64_t)(uintptr_t)"using _syscall3\n",
        18
    );

    /* use _syscall1 safely with SYS_EXIT */
    _syscall1(SYS_EXIT, 0);

    return 0;
}