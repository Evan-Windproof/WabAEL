#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif

#include "tui.h"
#include "navigation.h"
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
#define NUMBER_DIGITS 10
#define ALT_BACK (KEY_MAX + 1)
#define ALT_FORWARD (KEY_MAX + 2)

struct view {
    size_t top;
    size_t preview_start;
    size_t preview_next;
    int width;
    int height;
    bool detail;
    char number[NUMBER_DIGITS + 1];
    size_t digits;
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
    return small(view) ? 0 : (size_t)(view->height - FIXED_ROWS - view->detail);
}

static bool resize_view(struct view *view, struct navigation *nav)
{
    struct winsize size;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_row && size.ws_col &&
        is_term_resized(size.ws_row, size.ws_col) &&
        resizeterm(size.ws_row, size.ws_col) == ERR) {
        return false;
    }

    getmaxyx(stdscr, view->height, view->width);
    if (!small(view)) {
        navigation_resize(nav, (unsigned)view->width);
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

static unsigned draw_segment(int y, unsigned x, unsigned limit, const char *label,
                             struct theme_style style, size_t *bytes)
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
            text = start;
            break;
        }
        if (used > size) {
            text += used - size;
        }
        if (y >= 0) {
            draw_glyph(y, x, &glyph, style);
        }
        x += glyph.columns;
    }
    if (bytes) {
        *bytes = (size_t)(text - (const unsigned char *)label);
    }
    return x;
}

static unsigned draw_label(int y, unsigned x, unsigned limit, const char *label,
                           struct theme_style style)
{
    return draw_segment(y, x, limit, label, style, NULL);
}

static void draw_line(int y, unsigned width, const struct rendered_page *page,
                      struct visual_line line, size_t selected, const struct theme *theme)
{
    size_t span = layout_span_index(page, line.start);
    unsigned column = 0;
    for (size_t offset = line.start; offset < line.end;) {
        unsigned kind = layout_style(page, offset, &span);
        enum theme_role role = kind & RENDER_LINK ? THEME_LINK :
                               kind & RENDER_HEADING ? THEME_HEADING : THEME_TEXT;
        struct theme_style style = theme->roles[role];
        if (selected && kind & RENDER_LINK && page->spans[span].link == selected) {
            style.attrs |= A_REVERSE | A_BOLD;
        }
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

static void draw_status(const struct view *view, const struct navigation *nav,
                        const struct theme *theme)
{
    char status[32];
    char progress[64];
    size_t total = nav->layout.count;
    size_t end = view->top + visible_rows(view);
    if (end > total) {
        end = total;
    }
    unsigned width = (unsigned)view->width;
    int row = view->height - 2;
    const struct history_entry *entry = navigation_entry(nav);
    if (!entry) {
        draw_label(row, 0, width, "No page", theme->roles[THEME_LABEL]);
        return;
    }
    const char *protocol = nav->page->https ? "HTTPS" : "HTTP";
    snprintf(status, sizeof(status), "HTTP %ld | %s", entry->status, protocol);
    snprintf(progress, sizeof(progress), "Lines %zu-%zu/%zu | %zu%%",
             total ? view->top + 1 : 0, end, total, total ? (end * 100) / total : 0);
    if (strlen(status) + strlen(progress) + 2 > width) {
        snprintf(progress, sizeof(progress), "Lines %zu-%zu/%zu", total ? view->top + 1 : 0,
                 end, total);
    }
    unsigned status_width = (unsigned)strlen(status);
    unsigned progress_width = (unsigned)strlen(progress);
    if (status_width + progress_width + 1 > width) {
        snprintf(status, sizeof(status), "%ld %s", entry->status, protocol);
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

static size_t selected_link(const struct navigation *nav)
{
    const struct history_entry *entry = navigation_entry(nav);
    return entry ? entry->position.link : 0;
}

static void sync_view(struct view *view, const struct navigation *nav)
{
    const struct history_entry *entry = navigation_entry(nav);
    view->detail = nav->pending.request || view->digits || nav->message[0] || selected_link(nav);
    view->top = entry ? scroll_move(layout_line_at(&nav->layout, entry->position.offset),
                                   nav->layout.count, visible_rows(view), 0, true) : 0;
}

static void draw_detail(struct view *view, const struct navigation *nav, const struct theme *theme)
{
    int row = view->height - 3;
    unsigned width = (unsigned)view->width;
    if (nav->pending.request) {
        unsigned x = draw_label(row, 0, width, "Loading ", theme->roles[THEME_WARNING]);
        draw_label(row, x, width, nav->pending.url, theme->roles[THEME_LABEL]);
    } else if (view->digits) {
        char prompt[32];
        snprintf(prompt, sizeof(prompt), "Open link: %s_", view->number);
        draw_label(row, 0, width, prompt, theme->roles[THEME_LABEL]);
    } else if (nav->message[0]) {
        draw_label(row, 0, width, nav->message, theme->roles[nav->error ? THEME_ERROR : THEME_LABEL]);
    } else {
        const char *target = nav->page->document.links[selected_link(nav) - 1].url;
        unsigned x = draw_label(row, 0, width, "Link: ", theme->roles[THEME_LABEL]);
        const char *remaining = target + view->preview_start;
        size_t bytes;
        unsigned limit = width - (view->preview_start ? 2 : 0);
        draw_segment(-1, x, limit, remaining, theme->roles[THEME_URL], &bytes);
        if (remaining[bytes]) {
            limit = width - 2;
        }
        draw_segment(row, x, limit, remaining, theme->roles[THEME_URL], &bytes);
        view->preview_next = view->preview_start + bytes;
        if (view->preview_start) {
            draw_label(row, width - 2, width, "<", theme->roles[THEME_LABEL]);
        }
        if (target[view->preview_next]) {
            draw_label(row, width - 1, width, ">", theme->roles[THEME_LABEL]);
        }
    }
}

static void draw_view(struct view *view, const struct navigation *nav, const struct theme *theme)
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
    bool ready = !nav->pending.request;
    unsigned controls = width >= 52 ? (width - 22) / 2 : 8;
    unsigned x = draw_label(0, controls, width, width >= 52 ? "[ Back " : "[ ",
                            theme->roles[ready && nav->current ? THEME_TEXT : THEME_LABEL]);
    x = draw_label(0, x, width, width >= 52 ? "] Forward " : "] ",
                   theme->roles[ready && nav->current + 1 < nav->count ? THEME_TEXT : THEME_LABEL]);
    draw_label(0, x, width, width >= 52 ? "R Reload" : "R",
               theme->roles[ready ? THEME_TEXT : THEME_LABEL]);

    x = draw_label(1, 0, width, "URL: ", theme->roles[THEME_LABEL]);
    const struct history_entry *entry = navigation_entry(nav);
    draw_label(1, x, width, entry ? entry->final_url : nav->initial_url, theme->roles[THEME_URL]);

    size_t available = visible_rows(view);
    for (size_t row = 0; row < available && view->top + row < nav->layout.count; ++row) {
        draw_line((int)row + 2, width, &nav->page->document, nav->layout.lines[view->top + row],
                  selected_link(nav), theme);
    }
    if (view->detail) {
        draw_detail(view, nav, theme);
    }
    draw_status(view, nav, theme);
    const char *shortcuts = nav->pending.request ? "Esc Cancel | Q Quit" :
        view->digits ? "Enter Open | Esc Cancel" :
        width >= 60 ? "Tab Select | Enter Open | [ Back | ] Forward | R Reload | Q Quit" :
        width >= 35 ? "Tab Select | Enter Open | Q Quit" : "Tab / Enter | Q Quit";
    draw_label(view->height - 1, 0, width - 1, shortcuts, theme->roles[THEME_LABEL]);
    refresh();
}

static bool scroll_key(struct view *view, struct navigation *nav, int key)
{
    size_t visible = visible_rows(view);
    size_t top = view->top;
    if (!visible) {
        return false;
    }
    switch (key) {
    case KEY_UP: case 'k':
        top = scroll_move(top, nav->layout.count, visible, 1, false);
        break;
    case KEY_DOWN: case 'j':
        top = scroll_move(top, nav->layout.count, visible, 1, true);
        break;
    case KEY_PPAGE: case 'b':
        top = scroll_move(top, nav->layout.count, visible, visible, false);
        break;
    case KEY_NPAGE: case ' ':
        top = scroll_move(top, nav->layout.count, visible, visible, true);
        break;
    case KEY_HOME: case 'g':
        top = 0;
        break;
    case KEY_END: case 'G':
        top = scroll_limit(nav->layout.count, visible);
        break;
    default:
        return false;
    }
    if (top == view->top) {
        return false;
    }
    view->top = top;
    navigation_position(nav)->offset = nav->layout.lines[top].start;
    return true;
}

static void select_link(struct view *view, struct navigation *nav, bool previous)
{
    if (!nav->page || !nav->page->document.link_count) {
        return;
    }

    struct reading_position *position = navigation_position(nav);
    size_t count = nav->page->document.link_count;
    if (previous) {
        position->link = position->link <= 1 ? count : position->link - 1;
    } else {
        position->link = position->link == count ? 1 : position->link + 1;
    }
    view->preview_start = 0;
    view->preview_next = 0;
    navigation_message(nav, "", false);

    sync_view(view, nav);
    size_t offset = nav->page->document.links[position->link - 1].offset;
    size_t row = layout_line_at(&nav->layout, offset);
    if (row < view->top || row - view->top >= visible_rows(view)) {
        position->offset = offset;
    }
}

static void page_preview(struct view *view, const struct navigation *nav, bool right)
{
    const char *url = nav->page->document.links[selected_link(nav) - 1].url;
    if (right) {
        if (view->preview_next > view->preview_start && url[view->preview_next]) {
            view->preview_start = view->preview_next;
        }
        return;
    }

    size_t previous = 0;
    for (size_t offset = 0; offset < view->preview_start;) {
        previous = offset;
        size_t length;
        draw_segment(-1, 6, (unsigned)view->width - 2, url + offset,
                     (struct theme_style){0}, &length);
        if (!length) {
            break;
        }
        offset += length;
    }
    view->preview_start = previous;
}

static size_t read_number(const struct view *view)
{
    size_t number = 0;
    for (size_t index = 0; index < view->digits; ++index) {
        unsigned digit = (unsigned)(view->number[index] - '0');
        if (number > (SIZE_MAX - digit) / 10) {
            return 0;
        }
        number = number * 10 + digit;
    }
    return number;
}

static bool handle_key(struct view *view, struct navigation *nav, int key)
{
    if (nav->pending.request) {
        if (key == 27) {
            navigation_cancel(nav);
            return true;
        }
        return scroll_key(view, nav, key);
    }

    if (key >= '0' && key <= '9') {
        if (view->digits < NUMBER_DIGITS) {
            view->number[view->digits++] = (char)key;
            view->number[view->digits] = '\0';
        }
        return true;
    }
    bool enter = key == '\n' || key == '\r' || key == KEY_ENTER;
    if (view->digits) {
        if (enter || key == 27) {
            size_t number = read_number(view);
            view->digits = 0;
            if (enter) {
                navigation_open_link(nav, number);
            } else {
                navigation_message(nav, "", false);
            }
        } else if (key == KEY_BACKSPACE || key == 127 || key == 8) {
            view->number[--view->digits] = '\0';
        }
        return true;
    }

    size_t selection = selected_link(nav);
    if (enter && selection) {
        navigation_open_link(nav, selection);
    } else if (key == '\t' || key == KEY_BTAB) {
        select_link(view, nav, key == KEY_BTAB);
    } else if (key == 27) {
        struct reading_position *position = navigation_position(nav);
        if (position) {
            position->link = 0;
        }
        view->preview_start = 0;
        navigation_message(nav, "", false);
    } else if (!small(view) && selection && !nav->message[0] &&
               (key == KEY_LEFT || key == KEY_RIGHT)) {
        page_preview(view, nav, key == KEY_RIGHT);
    } else if (key == '[' || key == ']' || key == ALT_BACK || key == ALT_FORWARD) {
        navigation_travel(nav, key == ']' || key == ALT_FORWARD);
    } else if (key == 'r' || key == 'R') {
        navigation_reload(nav);
    } else {
        return scroll_key(view, nav, key);
    }
    return true;
}

static bool wait_for_event(struct navigation *nav, const sigset_t *wait_mask)
{
    fd_set input, output, errors;
    FD_ZERO(&input);
    FD_ZERO(&output);
    FD_ZERO(&errors);
    int nfds = STDIN_FILENO + 1;
    struct timespec timeout;
    if (nav->pending.request &&
        !http_wait_spec(nav->pending.request, &input, &output, &errors, &nfds, &timeout)) {
        navigation_cancel(nav);
        navigation_message(nav, "unable to wait for HTTP request", true);
        return true;
    }
    FD_SET(STDIN_FILENO, &input);

    /* pselect atomically unblocks signals while waiting, including a pending resize. */
    return pselect(nfds, &input, &output, &errors, nav->pending.request ? &timeout : NULL,
                   wait_mask) >= 0 || errno == EINTR;
}

static bool event_loop(struct navigation *nav, const sigset_t *wait_mask)
{
    struct view view = {0};
    struct theme theme;
    theme_init(&theme);
    navigation_reload(nav);
    bool redraw = true;
    bool resized = true;

    while (!stop_signal) {
        if (resized || resize_signal) {
            resized = false;
            resize_signal = 0;
            if (!resize_view(&view, nav)) {
                return false;
            }
            redraw = true;
        }
        if (nav->changed) {
            view.preview_start = 0;
            view.preview_next = 0;
            nav->changed = false;
            redraw = true;
        }
        if (redraw) {
            sync_view(&view, nav);
            draw_view(&view, nav, &theme);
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
                redraw = handle_key(&view, nav, (int)key);
            }
            continue;
        }

        if (nav->pending.request) {
            navigation_update(nav);
            if (!nav->pending.request) {
                redraw = true;
                continue;
            }
        }
        bool loading = nav->pending.request != NULL;
        if (!wait_for_event(nav, wait_mask)) {
            return false;
        }
        redraw = loading && !nav->pending.request;
    }
    return true;
}

bool tui_run(const char *url)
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
    struct navigation nav = {.initial_url = url, .width = MIN_COLUMNS};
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
            set_escdelay(60);
            define_key("\033[1;3D", ALT_BACK);
            define_key("\033[1;3C", ALT_FORWARD);
            define_key("\033\033[D", ALT_BACK);
            define_key("\033\033[C", ALT_FORWARD);
            define_key("\033\033OD", ALT_BACK);
            define_key("\033\033OC", ALT_FORWARD);
            int cursor = curs_set(0);
            success = event_loop(&nav, &wait_mask);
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
    } else if (!nav.count && nav.error) {
        fputs("wabael: ", stderr);
        write_safe_text(stderr, nav.message, strlen(nav.message));
        fputc('\n', stderr);
        success = false;
    }
    navigation_free(&nav);
    return success;
}
