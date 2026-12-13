#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif

#include "tui.h"
#include "layout.h"
#include "theme.h"
#include "utils.h"

#include <errno.h>
#include <signal.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <unistd.h>

#define FIXED_ROWS 4
#define MIN_ROWS 7
#define MIN_COLUMNS 24

struct view {
    struct text_layout layout;
    size_t top;
    size_t anchor;
    int width;
    int height;
    int reflow_width;
};

static volatile sig_atomic_t stop_signal;
static volatile sig_atomic_t resize_signal;
static const int watched_signals[] = {SIGINT, SIGTERM, SIGHUP, SIGWINCH};
#define WATCHED_COUNT (sizeof(watched_signals) / sizeof(watched_signals[0]))

static void on_signal(int signal)
{
    if (signal == SIGWINCH) {
        resize_signal = 1;
    } else {
        stop_signal = signal;
    }
}

static bool small(const struct view *view)
{
    return view->height < MIN_ROWS || view->width < MIN_COLUMNS;
}

static size_t visible_rows(const struct view *view)
{
    return small(view) ? 0 : (size_t)(view->height - FIXED_ROWS);
}

static bool resize_view(struct view *view, const struct rendered_page *page)
{
    struct winsize size;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_row && size.ws_col &&
        is_term_resized(size.ws_row, size.ws_col) &&
        resizeterm(size.ws_row, size.ws_col) == ERR) {
        return false;
    }

    getmaxyx(stdscr, view->height, view->width);
    if (!small(view)) {
        if (view->reflow_width != view->width) {
            if (!layout_reflow(&view->layout, page, (unsigned)view->width)) {
                return false;
            }
            view->reflow_width = view->width;
        }
        view->top = scroll_move(layout_line_at(&view->layout, view->anchor),
                                view->layout.count, visible_rows(view), 0, true);
    }
    return true;
}

static void draw_glyph(int y, unsigned x, const struct layout_glyph *glyph,
                       struct theme_style style)
{
    cchar_t character;
    if (glyph->tab) {
        if (setcchar(&character, L" ", style.attrs, style.pair, NULL) == OK) {
            for (unsigned index = 0; index < glyph->columns; ++index) {
                mvadd_wch(y, (int)(x + index), &character);
            }
        }
    } else if (setcchar(&character, glyph->text, style.attrs, style.pair, NULL) == OK) {
        mvadd_wch(y, (int)x, &character);
    }
}

static unsigned draw_label(int y, unsigned x, unsigned limit, const char *label,
                           struct theme_style style)
{
    const unsigned char *text = (const unsigned char *)label;
    const unsigned char *end = text + strlen(label);
    while (text < end && x < limit) {
        const unsigned char *start = text;
        const unsigned char *safe;
        size_t size = safe_character(&text, end, &safe);
        if (!size) {
            continue;
        }
        struct layout_glyph glyph;
        /* This string is only for fixed UI labels or a filtered URL. */
        size_t available = safe == start ? (size_t)(end - start) : size;
        size_t used = layout_next(safe, available, x, limit, &glyph);
        if (glyph.columns > limit - x) {
            break;
        }
        if (used > size) {
            text += used - size;
        }
        draw_glyph(y, x, &glyph, style);
        x += glyph.columns;
    }
    return x;
}

static void draw_line(int y, unsigned width, const struct rendered_page *page,
                      struct visual_line line, const struct theme *theme)
{
    size_t span = layout_span_index(page, line.start);
    unsigned column = 0;
    for (size_t offset = line.start; offset < line.end;) {
        unsigned kind = layout_style(page, offset, &span);
        enum theme_role role = kind & RENDER_LINK ? THEME_LINK :
                               kind & RENDER_HEADING ? THEME_HEADING : THEME_TEXT;
        struct theme_style style = theme->roles[role];
        if (kind & RENDER_HEADING) {
            style.attrs |= A_BOLD;
        }
        struct layout_glyph glyph;
        offset += layout_next(page->text + offset, line.end - offset, column, width, &glyph);
        if (glyph.columns > width - column) {
            break;
        }
        draw_glyph(y, column, &glyph, style);
        column += glyph.columns;
    }
}

static void draw_status(const struct view *view, const struct http_response *response,
                        const struct theme *theme)
{
    char status[32];
    char progress[64];
    size_t total = view->layout.count;
    size_t end = view->top + visible_rows(view);
    if (end > total) {
        end = total;
    }
    unsigned width = (unsigned)view->width;
    int row = view->height - 2;
    snprintf(status, sizeof(status), "HTTP %ld | %s", response->status,
             response->https ? "HTTPS" : "HTTP");
    snprintf(progress, sizeof(progress), "Lines %zu-%zu/%zu | %zu%%",
             total ? view->top + 1 : 0, end, total, total ? (end * 100) / total : 0);
    if (strlen(status) + strlen(progress) + 2 > width) {
        snprintf(progress, sizeof(progress), "Lines %zu-%zu/%zu", total ? view->top + 1 : 0,
                 end, total);
    }
    unsigned status_width = (unsigned)strlen(status);
    unsigned progress_width = (unsigned)strlen(progress);
    if (status_width + progress_width + 1 > width) {
        snprintf(status, sizeof(status), "%ld %s", response->status,
                 response->https ? "HTTPS" : "HTTP");
        status_width = (unsigned)strlen(status);
        if (status_width + progress_width + 1 > width) {
            snprintf(progress, sizeof(progress), "%zu-%zu/%zu", total ? view->top + 1 : 0,
                     end, total);
            progress_width = (unsigned)strlen(progress);
        }
    }

    draw_label(row, 0, width, status, theme->roles[THEME_OK]);
    if (progress_width < width) {
        unsigned x = width - progress_width;
        if (x <= status_width) {
            x = status_width + 1;
        }
        draw_label(row, x, width, progress, theme->roles[THEME_LABEL]);
    }
}

static void draw_view(const struct view *view, const struct rendered_page *page,
                      const struct http_response *response, const struct theme *theme)
{
    erase();
    unsigned width = (unsigned)view->width;
    if (small(view)) {
        static const char *const lines[] = {
            "Terminal too small.", "Please resize your terminal.", "Press Q to quit."
        };
        for (int row = 0; row < view->height && row < 3; ++row) {
            unsigned limit = width - (row == view->height - 1 && width > 0 ? 1 : 0);
            draw_label(row, 0, limit, lines[row], theme->roles[THEME_WARNING]);
        }
        refresh();
        return;
    }

    draw_label(0, 0, width, "WabAEL", theme->roles[THEME_HEADING]);
    unsigned version_width = sizeof(WABAEL_VERSION) - 1;
    draw_label(0, width - version_width, width, WABAEL_VERSION, theme->roles[THEME_LABEL]);
    unsigned x = draw_label(1, 0, width, "URL: ", theme->roles[THEME_LABEL]);
    draw_label(1, x, width, response->url, theme->roles[THEME_URL]);

    size_t available = visible_rows(view);
    for (size_t row = 0; row < available && view->top + row < view->layout.count; ++row) {
        draw_line((int)row + 2, width, page, view->layout.lines[view->top + row], theme);
    }
    draw_status(view, response, theme);
    const char *shortcuts = width >= 54 ? "↑↓ / j k Scroll | PgUp/PgDn | Home/End | Q Quit" :
        width >= 35 ? "j/k Scroll | PgUp/PgDn | Q Quit" : "j/k Scroll | Q Quit";
    draw_label(view->height - 1, 0, width - 1, shortcuts, theme->roles[THEME_LABEL]);
    refresh();
}

static bool scroll_key(struct view *view, int key)
{
    size_t visible = visible_rows(view);
    size_t top = view->top;
    if (!visible) {
        return false;
    }
    switch (key) {
    case KEY_UP: case 'k':
        top = scroll_move(top, view->layout.count, visible, 1, false);
        break;
    case KEY_DOWN: case 'j':
        top = scroll_move(top, view->layout.count, visible, 1, true);
        break;
    case KEY_PPAGE: case 'b':
        top = scroll_move(top, view->layout.count, visible, visible, false);
        break;
    case KEY_NPAGE: case ' ':
        top = scroll_move(top, view->layout.count, visible, visible, true);
        break;
    case KEY_HOME: case 'g':
        top = 0;
        break;
    case KEY_END: case 'G':
        top = scroll_limit(view->layout.count, visible);
        break;
    default:
        return false;
    }
    if (top == view->top) {
        return false;
    }
    view->top = top;
    view->anchor = view->layout.lines[top].start;
    return true;
}

static bool event_loop(const struct rendered_page *page, const struct http_response *response,
                       const sigset_t *wait_mask)
{
    struct view view = {0};
    struct theme theme;
    theme_init(&theme);
    bool redraw = true;
    bool resized = true;
    bool success = true;

    while (!stop_signal) {
        if (resized || resize_signal) {
            resized = false;
            resize_signal = 0;
            if (!resize_view(&view, page)) {
                success = false;
                break;
            }
            redraw = true;
        }
        if (redraw) {
            draw_view(&view, page, response, &theme);
            redraw = false;
        }

        wint_t key;
        int kind = get_wch(&key);
        if (kind != ERR) {
            if (kind == OK && (key == L'q' || key == L'Q' || key == 3)) {
                break;
            }
            if (kind == KEY_CODE_YES && key == KEY_RESIZE) {
                resized = true;
            } else if (kind == KEY_CODE_YES || key <= 127) {
                redraw = scroll_key(&view, (int)key);
            }
            continue;
        }

        /* pselect atomically unblocks signals while waiting, including a pending resize. */
        fd_set input;
        FD_ZERO(&input);
        FD_SET(STDIN_FILENO, &input);
        if (pselect(STDIN_FILENO + 1, &input, NULL, NULL, NULL, wait_mask) < 0 && errno != EINTR) {
            success = false;
            break;
        }
    }

    layout_free(&view.layout);
    return success;
}

bool tui_run(const struct rendered_page *page, const struct http_response *response)
{
    layout_locale();
    sigset_t watched;
    sigset_t original_mask;
    sigemptyset(&watched);
    for (size_t index = 0; index < WATCHED_COUNT; ++index) {
        sigaddset(&watched, watched_signals[index]);
    }
    if (sigprocmask(SIG_BLOCK, &watched, &original_mask) < 0) {
        fputs("wabael: unable to configure terminal signals\n", stderr);
        return false;
    }

    stop_signal = 0;
    resize_signal = 0;
    struct sigaction previous[WATCHED_COUNT];
    for (size_t index = 0; index < WATCHED_COUNT; ++index) {
        if (sigaction(watched_signals[index], NULL, &previous[index]) < 0) {
            sigprocmask(SIG_SETMASK, &original_mask, NULL);
            fputs("wabael: unable to read terminal signal handlers\n", stderr);
            return false;
        }
    }
    SCREEN *screen = newterm(NULL, stdout, stdin);
    bool success = false;
    if (screen) {
        struct sigaction action = {.sa_handler = on_signal};
        sigemptyset(&action.sa_mask);
        sigset_t wait_mask = original_mask;
        bool configured = true;
        for (size_t index = 0; index < WATCHED_COUNT; ++index) {
            int signal = watched_signals[index];
            sigdelset(&wait_mask, signal);
            if (sigaction(signal, &action, NULL) < 0) {
                configured = false;
                break;
            }
        }

        if (configured && raw() != ERR && noecho() != ERR && keypad(stdscr, true) != ERR) {
            wtimeout(stdscr, 0);
            int cursor = curs_set(0);
            success = event_loop(page, response, &wait_mask);
            if (cursor != ERR) {
                curs_set(cursor);
            }
        }
        endwin();
        delscreen(screen);
    }

    for (size_t index = 0; index < WATCHED_COUNT; ++index) {
        sigaction(watched_signals[index], &previous[index], NULL);
    }
    sigprocmask(SIG_SETMASK, &original_mask, NULL);

    if (!success) {
        fputs("wabael: unable to run terminal interface (use --dump for plain text)\n", stderr);
    }
    return success;
}
