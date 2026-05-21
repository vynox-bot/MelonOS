#include "terminal.h"
#include "keyboard.h"
#include "mouse.h"
#include "window.h"
#include "fb.h"
#include "font.h"
#include "taskbar.h"    /* TASKBAR_H for vertical placement */
#include "bsod.h"
#include "port.h"
#include "sound.h"
#include "ac97.h"
#include "ata.h"
#include "vfs.h"
#include "script.h"
#include "http.h"
#include "../net/net.h"

/* ── Package manager (Supabase backend) — fill in your project details ───── */
#define PKG_SUPABASE_HOST  "wapjzsofpgzatnovqyyf.supabase.co"
#define PKG_ANON_KEY       "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJpc3MiOiJzdXBhYmFzZSIsInJlZiI6IndhcGp6c29mcGd6YXRub3ZxeXlmIiwicm9sZSI6ImFub24iLCJpYXQiOjE3NzgwNzI4NTEsImV4cCI6MjA5MzY0ODg1MX0.M91Kv_iBW0WybkMWvga-pzHm6acfhB2JcESjd-swE_Y"
#define PKG_LIST_PATH      "/rest/v1/packages?select=name,description,version&order=name"
#define PKG_INSTALL_PATH   "/rest/v1/packages?name=eq."  /* append name, then &select=filename */
#define PKG_STORAGE_PATH   "/storage/v1/object/public/melonscript-libs/"
#define PKG_AUTH_HDR       "apikey: " PKG_ANON_KEY "\r\nAuthorization: Bearer " PKG_ANON_KEY

/* Startup audio location on disk (written by Makefile via embed_audio tool) */
#define AUDIO_DISK_LBA      2048u   /* fixed sector — always after any kernel */
#define AUDIO_DISK_SECTORS  750u    /* ceil(384000 / 512)  = 2s stereo 48kHz  */
#define AUDIO_CHUNK_SECTORS  94u    /* ~48 KB per DMA chunk (fits in s_pcm_buf) */

static int16_t s_audio_buf[AUDIO_CHUNK_SECTORS * 256u];  /* 48128 bytes — streaming buffer */

/* ── Layout / appearance ─────────────────────────────────────────────────── */
#define TERM_WIN_W      560
#define TERM_WIN_H      320
#define TERM_WIN_X       60    /* default left edge */
#define TERM_WIN_Y       40    /* default top  edge */

#define TERM_PAD          4    /* pixels of inner padding          */
#define TERM_MAX_LINES   64    /* history ring-buffer depth        */
#define TERM_LINE_W     120    /* max chars stored per history line */
#define TERM_INPUT_MAX   80    /* max chars in the input buffer    */
#define TERM_CMD_HIST    32    /* command history ring-buffer depth */

/* Colours */
#define TERM_BG         RGB(0x08, 0x08, 0x0E)
#define TERM_FG         RGB(0xCC, 0xFF, 0xCC)
#define TERM_FG_DIM     RGB(0x44, 0x88, 0x66)
#define TERM_FG_ERR     RGB(0xFF, 0x88, 0x44)
#define TERM_FG_PROMPT  RGB(0x44, 0xDD, 0xFF)
#define TERM_FG_INPUT   RGB(0xFF, 0xFF, 0xFF)
#define TERM_CURSOR_CLR RGB(0xCC, 0xFF, 0xCC)
#define TERM_SEP_CLR    RGB(0x22, 0x44, 0x33)

/* ── State ───────────────────────────────────────────────────────────────── */
static char     s_lines[TERM_MAX_LINES][TERM_LINE_W];
static uint32_t s_line_fg[TERM_MAX_LINES];
static int      s_head  = 0;   /* next write slot (circular)   */
static int      s_count = 0;   /* total lines in history       */

static char     s_input[TERM_INPUT_MAX + 1];
static int      s_input_len = 0;
static int      s_cursor    = 0;   /* insertion point within s_input */

/* Scrollback: how many lines scrolled up from the bottom (0 = bottom) */
static int      s_scroll = 0;

/* Command history */
static char     s_hist[TERM_CMD_HIST][TERM_INPUT_MAX + 1];
static int      s_hist_count = 0;   /* entries stored (max TERM_CMD_HIST) */
static int      s_hist_head  = 0;   /* ring write pointer                 */
static int      s_hist_pos   = -1;  /* -1 = not browsing                  */
static char     s_hist_saved[TERM_INPUT_MAX + 1]; /* saved draft while browsing */

/* Current working directory */
static char     s_cwd[128];

static window_t *s_win = NULL;

/* When non-zero, the input bar is replaced with "Press any key to close"
 * and the next keystroke closes the window instead of typing. */
static int s_waiting_keyclose = 0;

/* Ctrl+C cancellation flag: set while a script is running so the interpreter
 * can abort.  Cleared before each script_exec call. */
static int s_cancelled = 0;

/* ── MelonScript REPL state ──────────────────────────────────────────────── */
static void term_push(const char *text, uint32_t fg);   /* forward decl */

static script_ctx_t *s_script_ctx = NULL;

/* Output callback: each line of script output becomes a terminal line. */
static void script_out_fn(const char *text, void *ud)
{
    (void)ud;
    term_push(text, TERM_FG);
}

/*
 * Input callback for MelonScript's input() built-in.
 * Uses the bottom input bar directly — saves the current bar state,
 * reads a line via busy-wait, then restores the original state.
 * Uses win_draw() (not scene_repaint()) to avoid re-entrancy issues.
 */
static void term_input_fn(char *buf, int maxlen, void *ud)
{
    (void)ud;
    if (maxlen <= 0) return;
    buf[0] = '\0';

    /* Save current bar state */
    char saved_input[TERM_INPUT_MAX + 1];
    int  saved_len = s_input_len;
    int  saved_cur = s_cursor;
    for (int i = 0; i <= s_input_len; i++) saved_input[i] = s_input[i];

    /* Clear bar for the script prompt */
    s_input[0] = '\0';
    s_input_len = 0;
    s_cursor    = 0;
    win_draw(s_win);

    /* Busy-wait: read keys, echo into the bottom bar.
     * We must also drain mouse packets on each iteration because the 8042
     * shares one output buffer.  If mouse data sits unread, keyboard_update()
     * sees ST_AUX and returns 0 without consuming the byte, blocking forever. */
    while (1) {
        mouse_packet_t mpkt;
        mouse_poll(&mpkt);      /* drain any pending AUX byte */
        keyboard_update();
        char c = keyboard_poll();
        if (!c) continue;

        if (c == KEY_ENTER || c == '\n') break;
        if (c == KEY_ESCAPE) { s_input[0] = '\0'; s_input_len = 0; s_cursor = 0; goto done; }

        /* Ctrl+C — cancel the script (only honored via ctrlc hook, not here directly) */
        if (c == 'c' && keyboard_is_down(KBD_RAW_LEFTCTRL)) {
            s_cancelled = 1;
            s_input[0] = '\0'; s_input_len = 0; s_cursor = 0;
            goto done;
        }

        if (c == KEY_BACKSPACE) {
            if (s_cursor > 0) {
                for (int i = s_cursor - 1; i < s_input_len - 1; i++)
                    s_input[i] = s_input[i + 1];
                s_input_len--;
                s_cursor--;
                s_input[s_input_len] = '\0';
            }
        } else if (c == KEY_LEFT) {
            if (s_cursor > 0) s_cursor--;
        } else if (c == KEY_RIGHT) {
            if (s_cursor < s_input_len) s_cursor++;
        } else if ((unsigned char)c >= 0x20u && (unsigned char)c < 0x7Fu
                   && s_input_len < TERM_INPUT_MAX) {
            for (int i = s_input_len; i > s_cursor; i--)
                s_input[i] = s_input[i - 1];
            s_input[s_cursor] = c;
            s_input_len++;
            s_cursor++;
            s_input[s_input_len] = '\0';
        }
        win_draw(s_win);
    }

    /* Copy result to caller's buffer */
    {
        int n = s_input_len < maxlen - 1 ? s_input_len : maxlen - 1;
        for (int i = 0; i < n; i++) buf[i] = s_input[i];
        buf[n] = '\0';
    }

done:
    /* Restore original bar content */
    for (int i = 0; i <= saved_len; i++) s_input[i] = saved_input[i];
    s_input_len = saved_len;
    s_cursor    = saved_cur;
    win_draw(s_win);
}

/*
 * Ctrl+C hook called by the interpreter at the top of every loop iteration
 * and from busy-wait event polls.  Drains the PS/2 buffer and only signals
 * cancellation when the terminal window is focused.
 */
static int term_ctrlc_hook(void *ud)
{
    (void)ud;
    mouse_packet_t mpkt;
    mouse_poll(&mpkt);      /* drain AUX byte so keyboard_update sees keyboard data */
    keyboard_update();
    /* Only fire if the terminal window is focused */
    if (!s_win || !win_is_focused(s_win)) return 0;
    if (keyboard_is_down(KBD_RAW_LEFTCTRL) && keyboard_is_down(KBD_RAW_C)) {
        s_cancelled = 1;
        return 1;
    }
    return 0;
}

static script_ctx_t *get_script_ctx(void)
{
    if (!s_script_ctx) {
        s_script_ctx = script_create(script_out_fn, NULL);
        script_set_input_fn(s_script_ctx, term_input_fn, NULL);
        script_set_ctrlc_fn(s_script_ctx, term_ctrlc_hook, NULL);
    }
    return s_script_ctx;
}

/* ── String helpers (no libc in freestanding builds) ────────────────────── */
static int tm_strlen(const char *s)
{
    int n = 0;
    while (*s++) n++;
    return n;
}
static void tm_strcpy(char *d, const char *s, int max)
{
    int i = 0;
    while (i < max - 1 && s[i]) { d[i] = s[i]; i++; }
    d[i] = '\0';
}
static void tm_strcat(char *d, const char *s, int max)
{
    int dl = tm_strlen(d);
    int i  = 0;
    while (dl + i < max - 1 && s[i]) { d[dl + i] = s[i]; i++; }
    d[dl + i] = '\0';
}
static int tm_streq(const char *a, const char *b)
{
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == *b;
}
/* Skip leading spaces, return pointer to first non-space (or end). */
static const char *tm_skip_spaces(const char *s)
{
    while (*s == ' ') s++;
    return s;
}
/* Copy the first word from s into out (max maxlen), return ptr past word. */
static const char *tm_next_word(const char *s, char *out, int maxlen)
{
    s = tm_skip_spaces(s);
    int i = 0;
    while (*s && *s != ' ' && i < maxlen - 1) out[i++] = *s++;
    out[i] = '\0';
    return s;
}

/* ── Path resolver ───────────────────────────────────────────────────────── */
/* Build absolute path from cwd + user-supplied path into out (maxlen bytes).
 * If path starts with '/' it is used as-is.  Otherwise it is appended to cwd.
 * Trailing slashes are stripped.  No ".." resolution. */
static void tm_resolve(const char *path, char *out, int maxlen)
{
    path = tm_skip_spaces(path);
    if (!path || !path[0]) {
        tm_strcpy(out, s_cwd, maxlen);
        return;
    }
    if (path[0] == '/') {
        tm_strcpy(out, path, maxlen);
    } else {
        tm_strcpy(out, s_cwd, maxlen);
        int ol = tm_strlen(out);
        if (ol > 1 && out[ol - 1] != '/') {
            if (ol < maxlen - 1) { out[ol++] = '/'; out[ol] = '\0'; }
        }
        tm_strcat(out, path, maxlen);
    }
    /* Strip trailing slash unless root */
    int l = tm_strlen(out);
    while (l > 1 && out[l - 1] == '/') out[--l] = '\0';

    /* Resolve ".." components: for each "/.." segment, strip the preceding
     * directory component so "cd .." and "cd ../foo" both work correctly. */
    char tmp[128];
    int ti = 0;
    const char *p = out;
    while (*p && ti < (int)sizeof(tmp) - 1) {
        if (p[0] == '/' && p[1] == '.' && p[2] == '.' && (p[3] == '/' || p[3] == '\0')) {
            /* Back up one component in tmp */
            while (ti > 1 && tmp[ti - 1] != '/') ti--;
            if (ti > 1) ti--;  /* remove the '/' we stopped at, except root */
            p += 3;            /* skip /.. */
        } else {
            tmp[ti++] = *p++;
        }
    }
    tmp[ti] = '\0';
    if (ti == 0) { tmp[0] = '/'; tmp[1] = '\0'; }
    /* Strip trailing slash from result unless root */
    while (ti > 1 && tmp[ti - 1] == '/') tmp[--ti] = '\0';
    int oi = 0;
    while (tmp[oi] && oi < maxlen - 1) { out[oi] = tmp[oi]; oi++; }
    out[oi] = '\0';
}

/* ── Ring-buffer push ────────────────────────────────────────────────────── */
static void term_push(const char *text, uint32_t fg)
{
    tm_strcpy(s_lines[s_head], text, TERM_LINE_W);
    s_line_fg[s_head] = fg;
    s_head = (s_head + 1) % TERM_MAX_LINES;
    if (s_count < TERM_MAX_LINES) s_count++;
    s_scroll = 0;   /* new output always snaps view to bottom */
}

/* ── Public write from syscall handler ───────────────────────────────────── */
void terminal_write(const char *buf, int len)
{
    if (!s_win)
        terminal_open();

    static char lb[TERM_LINE_W];
    static int  ll = 0;

    for (int i = 0; i < len; i++) {
        char c = buf[i];
        if (c == '\n' || ll >= TERM_LINE_W - 1) {
            lb[ll] = '\0';
            term_push(lb, TERM_FG);
            ll = 0;
            if (c == '\n') continue;
        }
        if (c != '\r')
            lb[ll++] = c;
    }
    if (s_win)
        win_draw(s_win);
}

/* ── Extra string helpers ───────────────────────────────────────────────── */
/* Returns 1 if s starts with prefix. */
static int tm_startswith(const char *s, const char *prefix)
{
    while (*prefix) {
        if (*s != *prefix) return 0;
        s++; prefix++;
    }
    return 1;
}

/* Returns 1 if the word needle appears as a whitespace-separated token in s. */
static int tm_has_flag(const char *s, const char *needle)
{
    int nlen = (int)tm_strlen(needle);
    while (*s) {
        /* skip whitespace */
        while (*s == ' ') s++;
        if (!*s) break;
        /* check match */
        int match = 1;
        for (int i = 0; i < nlen; i++) {
            if (s[i] != needle[i]) { match = 0; break; }
        }
        if (match && (s[nlen] == ' ' || s[nlen] == '\0')) return 1;
        /* advance past this token */
        while (*s && *s != ' ') s++;
    }
    return 0;
}

/* ── Command dispatcher ──────────────────────────────────────────────────── */
static void term_run_command(const char *cmd)
{
    /* -- shutdown --------------------------------------------------------- */
    if (tm_startswith(cmd, "shutdown")) {
        /* /db /bs  → debug BSOD */
        if (tm_has_flag(cmd, "/db") && tm_has_flag(cmd, "/bs")) {
            bsod_trigger("0xDEADC0DE", "DEBUG_KERNEL_PANIC");
            /* never returns */
        }
        /* /s or bare "shutdown" → power off */
        term_push("Shutting down...", TERM_FG_DIM);
        win_draw(s_win);
        for (volatile uint64_t _i = 0; _i < 300000000ULL; _i++) {}
        fb_fill_rect(0, 0, fb_width(), fb_height(), RGB(0x00, 0x00, 0x00));
        font_puts_centered(fb_height() / 2 - 10, "Shutting down...", RGB(0xCC, 0xCC, 0xFF));
        for (volatile uint64_t _j = 0; _j < 500000000ULL; _j++) {}
        outw(0x604, 0x2000);
        outw(0xB004, 0x2000);
        __asm__ volatile ("cli; hlt");
        return;
    }

    /* -- reboot ----------------------------------------------------------- */
    if (tm_startswith(cmd, "reboot")) {
        term_push("Rebooting...", TERM_FG_DIM);
        win_draw(s_win);
        for (volatile uint64_t _i = 0; _i < 300000000ULL; _i++) {}
        fb_fill_rect(0, 0, fb_width(), fb_height(), RGB(0x00, 0x00, 0x00));
        font_puts_centered(fb_height() / 2 - 10, "Rebooting...", RGB(0xCC, 0xFF, 0xCC));
        for (volatile uint64_t _j = 0; _j < 400000000ULL; _j++) {}
        /* Pulse keyboard controller reset line (works in QEMU and real hardware) */
        __asm__ volatile ("cli");
        uint8_t _v;
        do { __asm__ volatile ("inb $0x64,%0" : "=a"(_v)); } while (_v & 2);
        __asm__ volatile ("outb %0,$0x64" : : "a"((uint8_t)0xFE));
        for (volatile uint64_t _k = 0; _k < 100000000ULL; _k++) {}
        __asm__ volatile ("hlt");
        return;
    }

    /* -- dbg -------------------------------------------------------------- */
    if (tm_startswith(cmd, "dbg")) {
        /* dbg /sound /1  → play test tone at current volume */
        if (tm_has_flag(cmd, "/sound") && tm_has_flag(cmd, "/1")) {
            static char vol_msg[32];
            /* build "Playing test sound (vol=80)" */
            const char *pre = "Playing test sound (vol=";
            int mi = 0;
            while (pre[mi]) { vol_msg[mi] = pre[mi]; mi++; }
            uint8_t v = sound_get_volume();
            if (v == 100) { vol_msg[mi++]='1'; vol_msg[mi++]='0'; vol_msg[mi++]='0'; }
            else if (v >= 10) { vol_msg[mi++]=(char)('0'+v/10); vol_msg[mi++]=(char)('0'+v%10); }
            else { vol_msg[mi++]=(char)('0'+v); }
            vol_msg[mi++]=')';
            vol_msg[mi] = '\0';
            term_push(vol_msg, TERM_FG);
            win_draw(s_win);
            /* C4 – E4 – G4 – C5 short arpeggio */
            sound_play_ms(262, 120);
            sound_play_ms(  0,  40);
            sound_play_ms(330, 120);
            sound_play_ms(  0,  40);
            sound_play_ms(392, 120);
            sound_play_ms(  0,  40);
            sound_play_ms(523, 200);
            return;
        }
        term_push("dbg: unknown flag. Try: dbg /sound /1", TERM_FG_ERR);
        return;
    }

    /* -- play ------------------------------------------------------------- */
    if (tm_startswith(cmd, "play")) {
        /* Lazy AC97 init — first call only */
        if (!ac97_available()) {
            ac97_init();
            ac97_set_volume(sound_get_volume());
        }
        if (!ac97_available()) {
            term_push("play: no AC97 audio device found", TERM_FG_ERR);
            return;
        }
        term_push("Playing startup2.mp3...", TERM_FG);
        win_draw(s_win);

        /* Stream audio from disk in AUDIO_CHUNK_SECTORS-sized blocks */
        uint32_t lba      = AUDIO_DISK_LBA;
        uint32_t sectors  = AUDIO_DISK_SECTORS;
        while (sectors > 0u) {
            uint32_t chunk = (sectors > AUDIO_CHUNK_SECTORS) ? AUDIO_CHUNK_SECTORS : sectors;
            ata_read_sectors(lba, chunk, s_audio_buf);
            ac97_play_pcm(s_audio_buf, chunk * 256u);  /* 256 int16 per sector */
            lba     += chunk;
            sectors -= chunk;
        }

        term_push("Done.", TERM_FG_DIM);
        return;
    }

    /* -- ls --------------------------------------------------------------- */
    if (tm_startswith(cmd, "ls")) {
        char target[128];
        const char *arg = tm_skip_spaces(cmd + 2);
        if (*arg)
            tm_resolve(arg, target, sizeof(target));
        else
            tm_strcpy(target, s_cwd, sizeof(target));

        int dir_idx = vfs_find_dir(target);
        if (dir_idx < 0) {
            static char ls_err[160];
            tm_strcpy(ls_err, "ls: not a directory: ", sizeof(ls_err));
            tm_strcat(ls_err, target, sizeof(ls_err));
            term_push(ls_err, TERM_FG_ERR);
            return;
        }
        int children[VFS_MAX_NODES];
        int n = vfs_list(dir_idx, children, VFS_MAX_NODES);
        if (n <= 0) {
            term_push("(empty)", TERM_FG_DIM);
            return;
        }
        for (int i = 0; i < n; i++) {
            const vfs_node_t *nd = vfs_node(children[i]);
            if (!nd) continue;
            static char ls_line[VFS_NAME_MAX + 8];
            int li = 0;
            if (nd->type == VFS_DIR) {
                ls_line[li++] = '[';
                int ni = 0;
                while (nd->name[ni] && li < (int)sizeof(ls_line) - 3)
                    ls_line[li++] = nd->name[ni++];
                ls_line[li++] = ']';
                ls_line[li] = '\0';
                term_push(ls_line, TERM_FG_PROMPT);
            } else {
                tm_strcpy(ls_line, nd->name, sizeof(ls_line));
                term_push(ls_line, TERM_FG);
            }
        }
        return;
    }

    /* -- cd --------------------------------------------------------------- */
    if (tm_startswith(cmd, "cd")) {
        const char *arg = tm_skip_spaces(cmd + 2);
        char target[128];
        if (!*arg) {
            tm_strcpy(s_cwd, "/", sizeof(s_cwd));
            return;
        }
        tm_resolve(arg, target, sizeof(target));
        if (vfs_find_dir(target) < 0) {
            static char cd_err[160];
            tm_strcpy(cd_err, "cd: no such directory: ", sizeof(cd_err));
            tm_strcat(cd_err, target, sizeof(cd_err));
            term_push(cd_err, TERM_FG_ERR);
            return;
        }
        tm_strcpy(s_cwd, target, sizeof(s_cwd));
        return;
    }

    /* -- cat -------------------------------------------------------------- */
    if (tm_startswith(cmd, "cat")) {
        const char *arg = tm_skip_spaces(cmd + 3);
        if (!*arg) {
            term_push("Usage: cat <file>", TERM_FG_ERR);
            return;
        }
        char target[128];
        tm_resolve(arg, target, sizeof(target));
        int fidx = vfs_find_file(target);
        if (fidx < 0) {
            static char cat_err[160];
            tm_strcpy(cat_err, "cat: not found: ", sizeof(cat_err));
            tm_strcat(cat_err, target, sizeof(cat_err));
            term_push(cat_err, TERM_FG_ERR);
            return;
        }
        const vfs_node_t *fn = vfs_node(fidx);
        if (!fn || fn->size == 0) {
            term_push("(empty file)", TERM_FG_DIM);
            return;
        }
        /* Read and split into lines for display */
        static char cat_buf[VFS_DATA_MAX];
        int rlen = vfs_read(fidx, cat_buf, (int)sizeof(cat_buf) - 1);
        if (rlen < 0) { term_push("cat: read error", TERM_FG_ERR); return; }
        cat_buf[rlen] = '\0';
        /* Emit one terminal line per newline (or wrap at TERM_LINE_W) */
        static char cat_line[TERM_LINE_W];
        int ci = 0, li = 0;
        while (ci <= rlen) {
            char ch = cat_buf[ci++];
            if (ch == '\n' || ch == '\r' || ch == '\0' || li >= TERM_LINE_W - 1) {
                cat_line[li] = '\0';
                term_push(cat_line, TERM_FG);
                li = 0;
                if (ch == '\0') break;
            } else {
                cat_line[li++] = ch;
            }
        }
        if (fn->size > (uint32_t)sizeof(cat_buf) - 1)
            term_push("...(truncated)", TERM_FG_DIM);
        return;
    }

    /* -- mkdir ------------------------------------------------------------ */
    if (tm_startswith(cmd, "mkdir")) {
        const char *arg = tm_skip_spaces(cmd + 5);
        if (!*arg) {
            term_push("Usage: mkdir <path>", TERM_FG_ERR);
            return;
        }
        char target[128];
        tm_resolve(arg, target, sizeof(target));
        if (vfs_create_dir(target) < 0) {
            static char mkdir_err[160];
            tm_strcpy(mkdir_err, "mkdir: failed: ", sizeof(mkdir_err));
            tm_strcat(mkdir_err, target, sizeof(mkdir_err));
            term_push(mkdir_err, TERM_FG_ERR);
            return;
        }
        return;
    }

    /* -- rm --------------------------------------------------------------- */
    if (tm_startswith(cmd, "rm")) {
        const char *arg = tm_skip_spaces(cmd + 2);
        if (!*arg) {
            term_push("Usage: rm <path>", TERM_FG_ERR);
            return;
        }
        char target[128];
        tm_resolve(arg, target, sizeof(target));
        /* Try file first, then directory */
        int idx = vfs_find_file(target);
        if (idx < 0)
            idx = vfs_find_dir(target);
        if (idx < 0) {
            static char rm_err[160];
            tm_strcpy(rm_err, "rm: not found: ", sizeof(rm_err));
            tm_strcat(rm_err, target, sizeof(rm_err));
            term_push(rm_err, TERM_FG_ERR);
            return;
        }
        if (vfs_delete(idx) < 0) {
            term_push("rm: delete failed", TERM_FG_ERR);
            return;
        }
        return;
    }

    /* -- touch ------------------------------------------------------------ */
    if (tm_startswith(cmd, "touch")) {
        const char *arg = tm_skip_spaces(cmd + 5);
        if (!*arg) {
            term_push("Usage: touch <file>", TERM_FG_ERR);
            return;
        }
        char target[128];
        tm_resolve(arg, target, sizeof(target));
        /* Already exists? fine. */
        if (vfs_find_file(target) >= 0) return;
        /* Build dir path */
        char dir[128];
        int ti = tm_strlen(target) - 1;
        while (ti > 0 && target[ti] != '/') ti--;
        if (ti == 0) {
            dir[0] = '/'; dir[1] = '\0';
        } else {
            int di = 0;
            while (di < ti && di < (int)sizeof(dir) - 1) { dir[di] = target[di]; di++; }
            dir[di] = '\0';
        }
        const char *fname = target + ti + (ti == 0 ? 1 : 1);
        int dir_idx = vfs_find_dir(dir);
        if (dir_idx < 0) { term_push("touch: parent dir not found", TERM_FG_ERR); return; }
        if (vfs_create_file(dir_idx, fname, "") < 0)
            term_push("touch: failed", TERM_FG_ERR);
        return;
    }

    /* -- pwd -------------------------------------------------------------- */
    if (tm_streq(cmd, "pwd") || tm_startswith(cmd, "pwd ")) {
        term_push(s_cwd, TERM_FG);
        return;
    }

    /* -- clear ------------------------------------------------------------ */
    if (tm_streq(cmd, "clear") || tm_startswith(cmd, "clear ")) {
        s_head  = 0;
        s_count = 0;
        s_scroll = 0;
        return;
    }

    /* -- help ------------------------------------------------------------- */
    /* -- run <file> ------------------------------------------------------- */
    if (tm_startswith(cmd, "run") && (cmd[3] == ' ' || cmd[3] == '\0')) {
        const char *arg = tm_skip_spaces(cmd + 3);
        if (!*arg) { term_push("Usage: run <file.ms>", TERM_FG_ERR); return; }
        char target[128];
        tm_resolve(arg, target, sizeof(target));
        int fidx = vfs_find_file(target);
        if (fidx < 0) {
            static char re[160];
            tm_strcpy(re, "run: file not found: ", sizeof(re));
            tm_strcat(re, target, sizeof(re));
            term_push(re, TERM_FG_ERR); return;
        }
        /* Read script source (up to 4 KB — typical script size) */
        static char src_buf[4096];
        int rlen = vfs_read(fidx, src_buf, (int)sizeof(src_buf) - 1);
        if (rlen < 0) { term_push("run: read error", TERM_FG_ERR); return; }
        src_buf[rlen] = '\0';
        script_ctx_t *sctx = get_script_ctx();
        if (!sctx) { term_push("run: out of memory", TERM_FG_ERR); return; }
        s_cancelled = 0;
        script_reset(sctx);
        script_set_cancelled(sctx, &s_cancelled);
        if (script_exec(sctx, src_buf) < 0) {
            static char se[160];
            tm_strcpy(se, "script error: ", sizeof(se));
            tm_strcat(se, script_errmsg(sctx), sizeof(se));
            term_push(se, TERM_FG_ERR);
        }
        script_set_cancelled(sctx, NULL);
        script_close_gui_wins(sctx);
        return;
    }

    /* -- script [reset | <code>] ----------------------------------------- */
    if (tm_startswith(cmd, "script") && (cmd[6] == ' ' || cmd[6] == '\0')) {
        const char *arg = tm_skip_spaces(cmd + 6);
        script_ctx_t *sctx = get_script_ctx();
        if (!sctx) { term_push("script: out of memory", TERM_FG_ERR); return; }
        if (tm_streq(arg, "reset")) {
            script_reset(sctx);
            term_push("MelonScript context reset.", TERM_FG_DIM);
            return;
        }
        if (!*arg) {
            term_push("MelonScript REPL — type code, or: run <file.ms>", TERM_FG_DIM);
            term_push("  script reset   clear variables and functions",   TERM_FG_DIM);
            return;
        }
        s_cancelled = 0;
        script_set_cancelled(sctx, &s_cancelled);
        if (script_exec(sctx, arg) < 0) {
            static char se2[160];
            tm_strcpy(se2, "script error: ", sizeof(se2));
            tm_strcat(se2, script_errmsg(sctx), sizeof(se2));
            term_push(se2, TERM_FG_ERR);
        }
        script_set_cancelled(sctx, NULL);
        return;
    }

    /* -- pkg list / pkg install / pkg info -------------------------------- */
    if (tm_startswith(cmd, "pkg") && (cmd[3] == ' ' || cmd[3] == '\0')) {
        const char *sub = cmd + 3;
        while (*sub == ' ') sub++;

        /* ---- pkg list ---- */
        if (tm_startswith(sub, "list")) {
            if (net_ip == 0) { term_push("pkg: no network", TERM_FG_ERR); return; }
            term_push("Fetching package list...", TERM_FG_DIM);
            static char pkg_buf[4096];
            int n = https_get(PKG_SUPABASE_HOST, PKG_LIST_PATH, PKG_AUTH_HDR,
                              pkg_buf, (int)sizeof(pkg_buf));
            if (n <= 0) { term_push("pkg list: network error", TERM_FG_ERR); return; }
            /* Simple JSON array parser: find "name":"...", "description":"..." */
            /* Format: [{"name":"math","description":"Math helpers","version":"1.0"},...]  */
            char *p = pkg_buf;
            int found = 0;
            while (*p) {
                /* Find next "name":" */
                char *ns = p;
                while (*ns && !(ns[0]=='"' && ns[1]=='n' && ns[2]=='a' && ns[3]=='m' &&
                                ns[4]=='e' && ns[5]=='"' && ns[6]==':')) ns++;
                if (!*ns) break;
                ns += 8; /* skip "name":" */
                char name_v[32]; int ni = 0;
                while (*ns && *ns != '"' && ni < 31) name_v[ni++] = *ns++;
                name_v[ni] = '\0';
                /* Find "version":" */
                char *vs = ns;
                while (*vs && !(vs[0]=='"' && vs[1]=='v' && vs[2]=='e' && vs[3]=='r' &&
                                vs[4]=='s' && vs[5]=='i' && vs[6]=='o' && vs[7]=='n' &&
                                vs[8]=='"' && vs[9]==':')) vs++;
                char ver_v[16] = "?"; int vi = 0;
                if (*vs) { vs += 11; while (*vs && *vs != '"' && vi < 15) ver_v[vi++] = *vs++; ver_v[vi] = '\0'; }
                /* Find "description":" */
                char *ds = ns;
                while (*ds && !(ds[0]=='"' && ds[1]=='d' && ds[2]=='e' && ds[3]=='s')) ds++;
                char desc_v[64] = ""; int di = 0;
                if (*ds) {
                    while (*ds && *ds != ':') ds++;
                    if (*ds == ':') { ds++; if (*ds == '"') ds++; }
                    while (*ds && *ds != '"' && di < 63) desc_v[di++] = *ds++;
                    desc_v[di] = '\0';
                }
                if (name_v[0]) {
                    static char row[96];
                    tm_strcpy(row, "  ", sizeof(row));
                    tm_strcat(row, name_v, sizeof(row));
                    tm_strcat(row, " v", sizeof(row));
                    tm_strcat(row, ver_v, sizeof(row));
                    tm_strcat(row, "  — ", sizeof(row));
                    tm_strcat(row, desc_v, sizeof(row));
                    term_push(row, TERM_FG);
                    found++;
                }
                p = *ns ? ns + 1 : ns;
            }
            if (!found) term_push("  (no packages found)", TERM_FG_DIM);
            return;
        }

        /* ---- pkg info / pkg install: parse name ---- */
        int is_install = tm_startswith(sub, "install");
        int is_info    = !is_install && tm_startswith(sub, "info");
        int is_remove  = !is_install && !is_info && tm_startswith(sub, "remove");
        int is_update  = !is_install && !is_info && !is_remove && tm_startswith(sub, "update");

        /* ---- pkg remove ---- */
        if (is_remove) {
            const char *name_arg = sub + 6;
            while (*name_arg == ' ') name_arg++;
            if (!*name_arg) { term_push("Usage: pkg remove <name>", TERM_FG_ERR); return; }
            static char rm_path[64];
            tm_strcpy(rm_path, "/system/MelonScript/libs/", sizeof(rm_path));
            tm_strcat(rm_path, name_arg, sizeof(rm_path));
            tm_strcat(rm_path, ".ms", sizeof(rm_path));
            int fidx = vfs_find_file(rm_path);
            if (fidx < 0) {
                term_push("pkg remove: library not installed", TERM_FG_ERR);
                return;
            }
            vfs_delete(fidx);
            static char rm_msg[64];
            tm_strcpy(rm_msg, "Removed: ", sizeof(rm_msg));
            tm_strcat(rm_msg, name_arg, sizeof(rm_msg));
            term_push(rm_msg, TERM_FG);
            return;
        }

        /* ---- pkg update (re-download latest version) ---- */
        if (is_update) {
            const char *name_arg = sub + 6;
            while (*name_arg == ' ') name_arg++;
            if (!*name_arg) { term_push("Usage: pkg update <name>", TERM_FG_ERR); return; }
            if (net_ip == 0) { term_push("pkg: no network", TERM_FG_ERR); return; }

            /* Fetch metadata to get filename */
            static char pkg_buf2[2048];
            static char meta_path2[128];
            tm_strcpy(meta_path2, PKG_INSTALL_PATH, sizeof(meta_path2));
            tm_strcat(meta_path2, name_arg, sizeof(meta_path2));
            tm_strcat(meta_path2, "&select=filename,version", sizeof(meta_path2));
            int n2 = https_get(PKG_SUPABASE_HOST, meta_path2, PKG_AUTH_HDR,
                               pkg_buf2, (int)sizeof(pkg_buf2));
            if (n2 <= 0) { term_push("pkg: metadata fetch failed", TERM_FG_ERR); return; }

            char filename_u[64] = "", ver_u[16] = "";
            char *fp2 = pkg_buf2;
            while (*fp2 && !(fp2[0]=='"' && fp2[1]=='f' && fp2[2]=='i' && fp2[3]=='l' &&
                             fp2[4]=='e' && fp2[5]=='n' && fp2[6]=='a' && fp2[7]=='m' &&
                             fp2[8]=='e' && fp2[9]=='"' && fp2[10]==':')) fp2++;
            if (*fp2) { fp2 += 12; int i=0; while(*fp2 && *fp2!='"' && i<63) filename_u[i++]=*fp2++; filename_u[i]='\0'; }
            char *vp2 = pkg_buf2;
            while (*vp2 && !(vp2[0]=='"' && vp2[1]=='v' && vp2[2]=='e' && vp2[3]=='r' &&
                             vp2[4]=='s' && vp2[5]=='i' && vp2[6]=='o' && vp2[7]=='n' &&
                             vp2[8]=='"' && vp2[9]==':')) vp2++;
            if (*vp2) { vp2 += 11; int i=0; while(*vp2 && *vp2!='"' && i<15) ver_u[i++]=*vp2++; ver_u[i]='\0'; }

            if (!filename_u[0]) { term_push("pkg: package not found in registry", TERM_FG_ERR); return; }

            /* Download new version */
            static char dl_path2[128];
            tm_strcpy(dl_path2, PKG_STORAGE_PATH, sizeof(dl_path2));
            tm_strcat(dl_path2, filename_u, sizeof(dl_path2));
            term_push("Downloading update...", TERM_FG_DIM);
            static char lib_src2[4096];
            int dl2 = https_get(PKG_SUPABASE_HOST, dl_path2, NULL,
                                lib_src2, (int)sizeof(lib_src2));
            if (dl2 <= 0) { term_push("pkg: download failed", TERM_FG_ERR); return; }

            /* Overwrite local file */
            static char lib_path2[64];
            tm_strcpy(lib_path2, "/system/MelonScript/libs/", sizeof(lib_path2));
            tm_strcat(lib_path2, name_arg, sizeof(lib_path2));
            tm_strcat(lib_path2, ".ms", sizeof(lib_path2));
            int fidx2 = vfs_find_file(lib_path2);
            if (fidx2 >= 0) {
                vfs_write(fidx2, lib_src2, dl2);
            } else {
                /* Not installed yet — same as install */
                int diridx2 = vfs_find_dir("/system/MelonScript/libs");
                if (diridx2 < 0) diridx2 = vfs_create_dir("/system/MelonScript/libs");
                if (diridx2 < 0) { term_push("pkg: cannot create libs dir", TERM_FG_ERR); return; }
                static char ms_name2[48];
                tm_strcpy(ms_name2, name_arg, sizeof(ms_name2));
                tm_strcat(ms_name2, ".ms", sizeof(ms_name2));
                fidx2 = vfs_create_file(diridx2, ms_name2, lib_src2);
                if (fidx2 < 0) { term_push("pkg: cannot write library", TERM_FG_ERR); return; }
            }

            static char upd_msg[80];
            tm_strcpy(upd_msg, "Updated: ", sizeof(upd_msg));
            tm_strcat(upd_msg, name_arg, sizeof(upd_msg));
            if (ver_u[0]) { tm_strcat(upd_msg, " -> v", sizeof(upd_msg)); tm_strcat(upd_msg, ver_u, sizeof(upd_msg)); }
            term_push(upd_msg, TERM_FG);
            return;
        }

        if (is_install || is_info) {
            const char *name_arg = sub + (is_install ? 7 : 4);
            while (*name_arg == ' ') name_arg++;
            if (!*name_arg) {
                term_push(is_install ? "Usage: pkg install <name>" : "Usage: pkg info <name>",
                          TERM_FG_ERR);
                return;
            }
            if (net_ip == 0) { term_push("pkg: no network", TERM_FG_ERR); return; }

            /* Fetch package metadata */
            static char pkg_buf[2048];
            static char meta_path[128];
            tm_strcpy(meta_path, PKG_INSTALL_PATH, sizeof(meta_path));
            tm_strcat(meta_path, name_arg, sizeof(meta_path));
            tm_strcat(meta_path, "&select=name,description,version,filename",
                      sizeof(meta_path));
            int n = https_get(PKG_SUPABASE_HOST, meta_path, PKG_AUTH_HDR,
                              pkg_buf, (int)sizeof(pkg_buf));
            if (n <= 0) { term_push("pkg: metadata fetch failed", TERM_FG_ERR); return; }

            /* Helper macro: scan pkg_buf for "key":" and copy value into dst */
#define PKG_EXTRACT(key, dst, dstsz) do { \
    char *_p = pkg_buf; \
    while (*_p && !(_p[0]=='"' && _p[1]==key[0] && _p[1] && \
                    _p[sizeof(key)-1]=='"' && _p[sizeof(key)]==':')) _p++; \
    dst[0] = '\0'; \
    if (*_p) { _p += sizeof(key)+1; if(*_p=='"') _p++; int _i=0; \
        while(*_p && *_p!='"' && _i<(int)(dstsz)-1) dst[_i++]=*_p++; dst[_i]='\0'; } \
} while(0)

            /* Extract fields by scanning for key strings */
            char filename_v[64] = "", ver_v[16] = "", desc_v[80] = "";
            /* filename */
            char *fp = pkg_buf;
            while (*fp && !(fp[0]=='"' && fp[1]=='f' && fp[2]=='i' && fp[3]=='l' &&
                            fp[4]=='e' && fp[5]=='n' && fp[6]=='a' && fp[7]=='m' &&
                            fp[8]=='e' && fp[9]=='"' && fp[10]==':')) fp++;
            if (*fp) { fp += 12; int i=0; while(*fp && *fp!='"' && i<63) filename_v[i++]=*fp++; filename_v[i]='\0'; }
            /* version */
            char *vp = pkg_buf;
            while (*vp && !(vp[0]=='"' && vp[1]=='v' && vp[2]=='e' && vp[3]=='r' &&
                            vp[4]=='s' && vp[5]=='i' && vp[6]=='o' && vp[7]=='n' &&
                            vp[8]=='"' && vp[9]==':')) vp++;
            if (*vp) { vp += 11; int i=0; while(*vp && *vp!='"' && i<15) ver_v[i++]=*vp++; ver_v[i]='\0'; }
            /* description */
            char *dp = pkg_buf;
            while (*dp && !(dp[0]=='"' && dp[1]=='d' && dp[2]=='e' && dp[3]=='s' &&
                            dp[4]=='c' && dp[5]=='r' && dp[6]=='i' && dp[7]=='p' &&
                            dp[8]=='t' && dp[9]=='i' && dp[10]=='o' && dp[11]=='n' &&
                            dp[12]=='"' && dp[13]==':')) dp++;
            if (*dp) { dp += 15; int i=0; while(*dp && *dp!='"' && i<79) desc_v[i++]=*dp++; desc_v[i]='\0'; }

            if (!filename_v[0]) {
                term_push("pkg: package not found", TERM_FG_ERR);
                return;
            }

            if (is_info) {
                static char info_row[128];
                tm_strcpy(info_row, "Name:    ", sizeof(info_row)); tm_strcat(info_row, name_arg, sizeof(info_row));
                term_push(info_row, TERM_FG);
                tm_strcpy(info_row, "Version: ", sizeof(info_row)); tm_strcat(info_row, ver_v[0] ? ver_v : "?", sizeof(info_row));
                term_push(info_row, TERM_FG);
                tm_strcpy(info_row, "Desc:    ", sizeof(info_row)); tm_strcat(info_row, desc_v[0] ? desc_v : "—", sizeof(info_row));
                term_push(info_row, TERM_FG);
                tm_strcpy(info_row, "File:    ", sizeof(info_row)); tm_strcat(info_row, filename_v, sizeof(info_row));
                term_push(info_row, TERM_FG_DIM);
                return;
            }

            /* ---- pkg install: download file from storage ---- */
            static char dl_path[128];
            tm_strcpy(dl_path, PKG_STORAGE_PATH, sizeof(dl_path));
            tm_strcat(dl_path, filename_v, sizeof(dl_path));

            term_push("Downloading...", TERM_FG_DIM);
            static char lib_src[4096];
            int dl = https_get(PKG_SUPABASE_HOST, dl_path, NULL,
                               lib_src, (int)sizeof(lib_src));
            if (dl <= 0) { term_push("pkg: download failed", TERM_FG_ERR); return; }

            /* Write to /system/MelonScript/libs/<name>.ms */
            static char lib_path[64];
            tm_strcpy(lib_path, "/system/MelonScript/libs/", sizeof(lib_path));
            tm_strcat(lib_path, name_arg, sizeof(lib_path));
            tm_strcat(lib_path, ".ms", sizeof(lib_path));

            int fidx = vfs_find_file(lib_path);
            if (fidx >= 0) {
                vfs_write(fidx, lib_src, dl);
            } else {
                int diridx = vfs_find_dir("/system/MelonScript/libs");
                if (diridx < 0) {
                    /* Create the libs directory if it doesn't exist */
                    diridx = vfs_create_dir("/system/MelonScript/libs");
                }
                if (diridx < 0) { term_push("pkg: cannot create libs dir", TERM_FG_ERR); return; }
                static char ms_name[48];
                tm_strcpy(ms_name, name_arg, sizeof(ms_name));
                tm_strcat(ms_name, ".ms", sizeof(ms_name));
                fidx = vfs_create_file(diridx, ms_name, lib_src);
                if (fidx < 0) { term_push("pkg: cannot write library", TERM_FG_ERR); return; }
            }

            static char ok_msg[64];
            tm_strcpy(ok_msg, "Installed: ", sizeof(ok_msg));
            tm_strcat(ok_msg, name_arg, sizeof(ok_msg));
            term_push(ok_msg, TERM_FG);
            return;
        }

        term_push("Usage: pkg list | pkg install <name> | pkg info <name> | pkg remove <name> | pkg update <name>", TERM_FG_ERR);
        return;
    }

    if (tm_streq(cmd, "help") || tm_startswith(cmd, "help ")) {
        term_push("Commands: ls  cd  cat  mkdir  rm  touch  pwd  clear",      TERM_FG_DIM);
        term_push("          run <file>  script <code>  script reset",         TERM_FG_DIM);
        term_push("          play  dbg /sound /1  shutdown  reboot  help",     TERM_FG_DIM);
        term_push("          exec <path>  (run an ELF64 user-space binary)",   TERM_FG_DIM);
        term_push("          pkg list  pkg install <name>  pkg info <name>",   TERM_FG_DIM);
        term_push("          pkg remove <name>  pkg update <name>",            TERM_FG_DIM);
        term_push("PgUp/PgDn = scroll  Up/Down = history",                    TERM_FG_DIM);
        return;
    }

    /* -- exec <vfs_path> -------------------------------------------------- */
    if (tm_startswith(cmd, "exec ")) {
        const char *arg = cmd + 5;
        while (*arg == ' ') arg++;
        if (!*arg) { term_push("Usage: exec <vfs path>", TERM_FG_ERR); return; }
        char path[128];
        tm_resolve(arg, path, (int)sizeof(path));
        extern int  process_exec(const char *vfs_path);
        extern void console_begin(const char *prog_name);
        extern void console_end(int exit_code);
        console_begin(arg);
        if (process_exec(path) < 0)
            console_end(-1);   /* load failed; on success console_end is called by process_do_exit */
        return;
    }

    /* -- Unknown command -------------------------------------------------- */
    static char err[TERM_INPUT_MAX + 24];
    const char *pfx = "Unknown command: ";
    int pi = 0;
    while (pfx[pi]) { err[pi] = pfx[pi]; pi++; }
    err[pi] = '\0';
    tm_strcat(err, cmd, (int)sizeof(err));
    term_push(err, TERM_FG_ERR);
}

/* ── Paint callback (called by window manager on every scene repaint) ────── */
static void term_paint(window_t *win, void *ud)
{
    (void)ud;
    uint32_t cx, cy, cw, ch;
    win_content_rect(win, &cx, &cy, &cw, &ch);

    fb_fill_rect(cx, cy, cw, ch, TERM_BG);

    if (ch < (uint32_t)(TERM_PAD * 3 + FONT_H * 2 + 3)) return;

    /* ── Bottom input bar ───────────────────────────────────────────── */
    uint32_t input_y = cy + ch - TERM_PAD - FONT_H;

    if (input_y > cy + TERM_PAD + 2)
        fb_hline(cx + 2, input_y - 2, cw - 4, TERM_SEP_CLR);

    if (s_waiting_keyclose) {
        /* Replace the input bar with a "press any key" hint */
        const char *msg = "Press any key to close...";
        font_puts_at(cx + TERM_PAD, input_y, msg, TERM_FG_DIM);
        goto draw_history;
    }

    /* Build prompt: "melon:/cwd> " */
    static char prompt[160];
    {
        int pi = 0;
        const char *pre = "melon:";
        while (pre[pi]) { prompt[pi] = pre[pi]; pi++; }
        int ci = 0;
        while (s_cwd[ci] && pi < (int)sizeof(prompt) - 3)
            prompt[pi++] = s_cwd[ci++];
        prompt[pi++] = '>';
        prompt[pi++] = ' ';
        prompt[pi]   = '\0';
    }
    int prompt_w = tm_strlen(prompt);
    font_puts_at(cx + TERM_PAD, input_y, prompt, TERM_FG_PROMPT);

    uint32_t text_x = cx + TERM_PAD + (uint32_t)prompt_w * FONT_W;

    /* Text left of cursor */
    if (s_cursor > 0) {
        char lbuf[TERM_INPUT_MAX + 1];
        int li = 0;
        for (; li < s_cursor; li++) lbuf[li] = s_input[li];
        lbuf[li] = '\0';
        font_puts_at(text_x, input_y, lbuf, TERM_FG_INPUT);
    }

    /* Cursor block */
    uint32_t cur_x = text_x + (uint32_t)s_cursor * FONT_W;
    if (cur_x + FONT_W <= cx + cw) {
        fb_fill_rect(cur_x, input_y, FONT_W, FONT_H, TERM_CURSOR_CLR);
        if (s_cursor < s_input_len) {
            char uch[2] = { s_input[s_cursor], '\0' };
            font_puts_at(cur_x, input_y, uch, TERM_BG);
        }
    }

    /* Text right of cursor */
    if (s_cursor < s_input_len) {
        char rbuf[TERM_INPUT_MAX + 1];
        int ri = 0;
        for (int i = s_cursor + 1; s_input[i]; i++) rbuf[ri++] = s_input[i];
        rbuf[ri] = '\0';
        if (ri > 0)
            font_puts_at(cur_x + FONT_W, input_y, rbuf, TERM_FG_INPUT);
    }

    /* ── History lines ────────────────────────────────────────────────── */
draw_history:;
    uint32_t hist_top = cy + TERM_PAD;
    uint32_t hist_bot = (input_y > TERM_PAD + 2u) ? input_y - TERM_PAD - 2u : 0u;

    if (hist_bot <= hist_top || s_count == 0) return;

    int vis = (int)((hist_bot - hist_top) / FONT_H);
    if (vis <= 0) return;

    int max_scroll = s_count - vis;
    if (max_scroll < 0) max_scroll = 0;
    if (s_scroll > max_scroll) s_scroll = max_scroll;

    int draw  = (s_count < vis) ? s_count : vis;
    int first = s_count - draw - s_scroll;
    if (first < 0) { draw += first; first = 0; }
    if (draw <= 0) return;

    for (int i = 0; i < draw; i++) {
        int idx = ((s_head - s_count + first + i) % TERM_MAX_LINES
                   + TERM_MAX_LINES) % TERM_MAX_LINES;
        uint32_t ly = hist_top + (uint32_t)i * FONT_H;
        if (ly + FONT_H > hist_bot) break;
        font_puts_at(cx + TERM_PAD, ly, s_lines[idx], s_line_fg[idx]);
    }

    if (s_scroll > 0) {
        const char *si = "^scroll^";
        font_puts_at(cx + cw - (uint32_t)(tm_strlen(si) * FONT_W) - TERM_PAD,
                     hist_top, si, TERM_FG_DIM);
    }
}

/* ── Public API ──────────────────────────────────────────────────────────── */

static int term_on_close(window_t *w, void *ud)
{
    (void)w; (void)ud;
    s_win = NULL;
    s_waiting_keyclose = 0;
    return 1;
}

static void term_scroll_cb(window_t *w, int8_t delta, void *ud)
{
    (void)w; (void)ud;
    /* delta < 0 = wheel up = show older history (increase s_scroll) */
    s_scroll -= (int)delta;
    if (s_scroll < 0) s_scroll = 0;
    win_draw(s_win);
}

void terminal_open(void)
{
    /* If the window is already visible, just bring it into focus by redrawing */
    if (s_win != NULL && s_win->active && s_win->paint == term_paint) {
        win_focus(s_win);
        win_draw(s_win);
        return;
    }

    /* ── Reset all state for a fresh session ─────────────────────────────── */
    s_head             = 0;
    s_count            = 0;
    s_input[0]         = '\0';
    s_input_len        = 0;
    s_cursor           = 0;
    s_scroll           = 0;
    s_hist_count       = 0;
    s_hist_head        = 0;
    s_hist_pos         = -1;
    s_hist_saved[0]    = '\0';
    s_waiting_keyclose = 0;
    s_cancelled        = 0;
    s_script_ctx       = NULL;

    /* Reset CWD to root on every new session */
    s_cwd[0] = '/';
    s_cwd[1] = '\0';

    /* Welcome banner */
    term_push("MelonOS Terminal",                    TERM_FG);
    term_push("Type 'help' for available commands.", TERM_FG_DIM);
    term_push("",                                    TERM_FG_DIM);

    int32_t wx = TERM_WIN_X;
    int32_t wy = TERM_WIN_Y;

    s_win = win_create(wx, wy, TERM_WIN_W, TERM_WIN_H,
                       "Terminal", term_paint, NULL);
    if (s_win) {
        s_win->on_close  = term_on_close;
        s_win->on_scroll = term_scroll_cb;
    }
}

/* Extract the filename (last path component) from a VFS path */
static const char *tm_basename(const char *path)
{
    const char *last = path;
    for (const char *p = path; *p; p++)
        if (*p == '/') last = p + 1;
    return last;
}

void terminal_run_file(const char *vfs_path)
{
    /* Always open a fresh terminal window for script runs */
    if (s_win && s_win->active) {
        /* Close the old one silently so we get a clean window with the right title */
        win_destroy(s_win);
        s_win = NULL;
    }

    /* Build title: "<name>.ms - Terminal" */
    static char win_title[48];
    const char *base = tm_basename(vfs_path);
    tm_strcpy(win_title, base, sizeof(win_title));
    tm_strcat(win_title, " - Terminal", sizeof(win_title));

    /* Ensure CWD is initialised */
    if (!s_cwd[0]) { s_cwd[0] = '/'; s_cwd[1] = '\0'; }

    s_win = win_create(TERM_WIN_X, TERM_WIN_Y, TERM_WIN_W, TERM_WIN_H,
                       win_title, term_paint, NULL);
    if (!s_win) return;
    s_win->on_close  = term_on_close;
    s_win->on_scroll = term_scroll_cb;

    /* Echo a "run <path>" line so the user knows what's running */
    static char run_echo[160];
    tm_strcpy(run_echo, "run ", sizeof(run_echo));
    tm_strcat(run_echo, vfs_path, sizeof(run_echo));
    term_push(run_echo, TERM_FG_PROMPT);

    /* Read the script source */
    int fidx = vfs_find_file(vfs_path);
    if (fidx < 0) {
        static char err[160];
        tm_strcpy(err, "run: file not found: ", sizeof(err));
        tm_strcat(err, vfs_path, sizeof(err));
        term_push(err, TERM_FG_ERR);
        win_draw(s_win);
        return;
    }
    static char src_buf[4096];
    int rlen = vfs_read(fidx, src_buf, (int)sizeof(src_buf) - 1);
    if (rlen < 0) { term_push("run: read error", TERM_FG_ERR); win_draw(s_win); return; }
    src_buf[rlen] = '\0';

    script_ctx_t *sctx = get_script_ctx();
    if (!sctx) { term_push("run: out of memory", TERM_FG_ERR); win_draw(s_win); return; }
    s_cancelled = 0;
    script_reset(sctx);
    script_set_cancelled(sctx, &s_cancelled);
    if (script_exec(sctx, src_buf) < 0) {
        static char se[160];
        tm_strcpy(se, "script error: ", sizeof(se));
        tm_strcat(se, script_errmsg(sctx), sizeof(se));
        term_push(se, TERM_FG_ERR);
    } else {
        term_push("Script finished.", TERM_FG_DIM);
    }
    script_set_cancelled(sctx, NULL);
    script_close_gui_wins(sctx);

    /* Prompt the user to close the window */
    term_push("", TERM_FG_DIM);
    term_push("Press any key to close.", TERM_FG_DIM);
    s_waiting_keyclose = 1;
    win_draw(s_win);
}

/* Push current input to command history ring buffer */
static void hist_push(const char *cmd)
{
    tm_strcpy(s_hist[s_hist_head], cmd, TERM_INPUT_MAX + 1);
    s_hist_head = (s_hist_head + 1) % TERM_CMD_HIST;
    if (s_hist_count < TERM_CMD_HIST) s_hist_count++;
}

/* Load a history entry (offset 1 = most recent) into the input buffer */
static void hist_load(int offset)
{
    if (offset < 1 || offset > s_hist_count) return;
    int idx = ((s_hist_head - offset) % TERM_CMD_HIST + TERM_CMD_HIST) % TERM_CMD_HIST;
    tm_strcpy(s_input, s_hist[idx], TERM_INPUT_MAX + 1);
    s_input_len = tm_strlen(s_input);
    s_cursor = s_input_len;   /* cursor to end after history load */
}

void terminal_key(char c)
{
    /* Silently drop input when the terminal window is not open */
    if (s_win == NULL || !s_win->active || !win_is_focused(s_win))
        return;

    /* Press-any-key-to-close mode */
    if (s_waiting_keyclose) {
        s_waiting_keyclose = 0;
        if (s_win) { win_destroy(s_win); s_win = NULL; }
        return;
    }

    /* Ctrl+C — push a visible ^C marker (keyboard_is_down reflects current state) */
    if (c == 'c' && keyboard_is_down(KBD_RAW_LEFTCTRL)) {
        s_cancelled = 1;
        term_push("^C", TERM_FG_ERR);
        s_input[0] = '\0'; s_input_len = 0; s_cursor = 0;
        win_draw(s_win);
        return;
    }

    /* ── Scrollback ──────────────────────────────────────────────────── */
    if (c == KEY_PGUP) {
        s_scroll += 5;
        win_draw(s_win);
        return;
    }
    if (c == KEY_PGDN) {
        s_scroll -= 5;
        if (s_scroll < 0) s_scroll = 0;
        win_draw(s_win);
        return;
    }

    /* ── Command history navigation ──────────────────────────────────── */
    if (c == KEY_UP) {
        if (s_hist_count == 0) { win_draw(s_win); return; }
        if (s_hist_pos == -1) {
            /* Save current draft */
            tm_strcpy(s_hist_saved, s_input, sizeof(s_hist_saved));
            s_hist_pos = 1;
        } else if (s_hist_pos < s_hist_count) {
            s_hist_pos++;
        }
        hist_load(s_hist_pos);
        win_draw(s_win);
        return;
    }
    if (c == KEY_DOWN) {
        if (s_hist_pos == -1) { win_draw(s_win); return; }
        s_hist_pos--;
        if (s_hist_pos <= 0) {
            s_hist_pos = -1;
            tm_strcpy(s_input, s_hist_saved, sizeof(s_input));
            s_input_len = tm_strlen(s_input);
        } else {
            hist_load(s_hist_pos);
        }
        win_draw(s_win);
        return;
    }

    /* ── Normal editing ──────────────────────────────────────────────── */
    if (c == KEY_LEFT) {
        if (s_cursor > 0) s_cursor--;
        win_draw(s_win);
        return;
    }
    if (c == KEY_RIGHT) {
        if (s_cursor < s_input_len) s_cursor++;
        win_draw(s_win);
        return;
    }

    if (c == KEY_BACKSPACE) {
        if (s_cursor > 0) {
            for (int i = s_cursor - 1; i < s_input_len - 1; i++)
                s_input[i] = s_input[i + 1];
            s_input_len--;
            s_cursor--;
            s_input[s_input_len] = '\0';
        }
        s_hist_pos = -1;

    } else if (c == KEY_ENTER) {
        if (s_input_len > 0) {
            /* Build echo with prompt */
            static char echo[TERM_INPUT_MAX + 160];
            int ei = 0;
            const char *pr = "melon:";
            while (pr[ei]) { echo[ei] = pr[ei]; ei++; }
            int ci = 0;
            while (s_cwd[ci] && ei < (int)sizeof(echo) - 4)
                echo[ei++] = s_cwd[ci++];
            echo[ei++] = '>'; echo[ei++] = ' '; echo[ei] = '\0';
            tm_strcat(echo, s_input, (int)sizeof(echo));
            term_push(echo, TERM_FG_PROMPT);

            hist_push(s_input);
            s_hist_pos = -1;
            s_hist_saved[0] = '\0';

            /* Dispatch the command */
            term_run_command(s_input);
        }
        /* Clear input buffer */
        s_input_len = 0;
        s_input[0]  = '\0';
        s_cursor    = 0;

    } else if (c == KEY_HOME) {
        /* Scroll to top */
        s_scroll = s_count;
        win_draw(s_win);
        return;
    } else if (c == KEY_END) {
        s_scroll = 0;
        win_draw(s_win);
        return;
    } else if ((unsigned char)c >= 0x20u && (unsigned char)c <= 0x7Eu) {
        /* Printable ASCII — insert at cursor position */
        if (s_input_len < TERM_INPUT_MAX) {
            for (int i = s_input_len; i > s_cursor; i--)
                s_input[i] = s_input[i - 1];
            s_input[s_cursor] = c;
            s_input_len++;
            s_cursor++;
            s_input[s_input_len] = '\0';
        }
        s_hist_pos = -1;

    } else if (c == KEY_TAB) {
        if (s_input_len + 2 <= TERM_INPUT_MAX) {
            /* Insert two spaces at cursor */
            for (int i = s_input_len + 1; i > s_cursor + 1; i--)
                s_input[i] = s_input[i - 2];
            s_input[s_cursor]     = ' ';
            s_input[s_cursor + 1] = ' ';
            s_input_len += 2;
            s_cursor    += 2;
            s_input[s_input_len] = '\0';
        }
    }

    win_draw(s_win);
}
