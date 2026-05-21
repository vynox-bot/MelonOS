#pragma once
#include <stdint.h>

/*
 * MelonScript — a small scripting language built into MelonOS.
 *
 * Syntax quick-reference:
 *   x = 42                              # assignment
 *   s = "hello" + " world"             # string concatenation
 *   print(x, s)                        # print with newline
 *   write(x)                           # print without newline
 *   if x > 5 then ... elif ... else ... end
 *   while x > 0 do ... end
 *   for i = 1 to 10 do ... end
 *   for i = 10 to 1 step -1 do ... end
 *   fn add(a, b) return a + b end
 *   break                              # exit innermost loop
 *   # this is a comment
 *
 * Built-in functions:
 *   print(...)  write(...)  str(x)  int(x)  bool(x)
 *   len(s)  type(x)  abs(n)  min(a,b)  max(a,b)  exit()
 *   input([prompt])  readfile(path)  writefile(path, data)
 *   push(arr, val)  pop(arr)
 *   http_get(url)    → string: first 95 chars of HTTP body (or "" on fail)
 *   http_status(url) → int:    HTTP status code, e.g. 200 (or 0 on fail)
 */

typedef struct script_ctx script_ctx_t;

/*
 * Called by the interpreter whenever it produces output (one line at a time). */
typedef void (*script_output_fn)(const char *text, void *ud);

/*
 * Called by input() to read a line from the user.
 * The implementation should block until Enter is pressed.
 * buf is NUL-terminated on return, at most maxlen-1 chars.
 */
typedef void (*script_input_fn)(char *buf, int maxlen, void *ud);

/*
 * Called at the top of every while/for loop iteration and from busy-wait
 * event loops.  Should drain PS/2 hardware (mouse_poll + keyboard_update)
 * and return 1 if Ctrl+C should cancel the script (e.g. terminal is focused
 * and Ctrl+C is held), 0 otherwise.  Pass NULL to disable.
 */
typedef int (*script_ctrlc_fn)(void *ud);

/* Create a new persistent interpreter context. */
script_ctx_t *script_create(script_output_fn out_fn, void *out_ud);

/* Free all resources. */
void script_destroy(script_ctx_t *ctx);

/* Clear variables, functions, and AST arena — start fresh. */
void script_reset(script_ctx_t *ctx);

/* Execute source code string. Returns 0 on success, -1 on error. */
int  script_exec(script_ctx_t *ctx, const char *src);

/* Return last error message (valid until next script_exec call). */
const char *script_errmsg(script_ctx_t *ctx);

/* Register an input callback used by the input() built-in. */
void script_set_input_fn(script_ctx_t *ctx, script_input_fn in_fn, void *in_ud);

/* Register the Ctrl+C / focus-gate callback (called each loop iteration). */
void script_set_ctrlc_fn(script_ctx_t *ctx, script_ctrlc_fn fn, void *ud);

/*
 * Set an optional pointer to a cancellation flag.  The interpreter
 * checks *p_cancelled at the start of every while/for iteration;
 * set *p_cancelled = 1 from outside (e.g. Ctrl+C) to abort the script.
 * Pass NULL to disable.
 */
void script_set_cancelled(script_ctx_t *ctx, int *p_cancelled);

/*
 * Destroy all GUI windows that were created by the script and are still
 * open.  Call this after script_exec() when running a file.
 */
void script_close_gui_wins(script_ctx_t *ctx);
