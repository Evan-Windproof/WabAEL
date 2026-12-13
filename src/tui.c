#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif

#include "tui.h"
#include "tabs.h"
#include "input.h"
#include "home.h"
#include "local_ui.h"
#include "theme.h"
#include "utils.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <unistd.h>

#define FIXED_ROWS 4
#define MIN_ROWS 7
#define MIN_COLUMNS 24
#define NUMBER_DIGITS 10
enum input_mode { BROWSING, ADDRESS_EDIT, FIND_EDIT, NUMBER_EDIT };

struct view {
    size_t top;
    size_t preview_start;
    size_t preview_next;
    int width;
    int height;
    bool detail;
    bool exit_confirm;
    struct key_bindings bindings;
    struct local_interaction local;
    bool tab_bar;
    bool find_active;
    bool pasting;
    struct paste_input paste;
    enum input_mode mode;
    struct text_input editor;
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
    return small(view) ? 0 : (size_t)(view->height - FIXED_ROWS - view->detail - view->tab_bar);
}

static bool resize_view(struct view *view, struct browser_tabs *tabs)
{
    struct winsize size;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0 && size.ws_row && size.ws_col &&
        is_term_resized(size.ws_row, size.ws_col) &&
        resizeterm(size.ws_row, size.ws_col) == ERR) {
        return false;
    }

    getmaxyx(stdscr, view->height, view->width);
    if (!small(view)) {
        tabs->width = (unsigned)view->width;
        navigation_resize(&tabs_current(tabs)->nav, tabs->width);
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
                      struct visual_line line, size_t selected, const struct page_find *find,
                      const struct theme *theme)
{
    size_t span = layout_span_index(page, line.start);
    size_t match = find_index_at(find, line.start);
    unsigned column = 0;
    for (size_t offset = line.start; offset < line.end;) {
        unsigned kind = layout_style(page, offset, &span);
        enum theme_role role = kind & RENDER_LINK ? THEME_LINK :
                               kind & RENDER_HEADING ? THEME_HEADING : THEME_TEXT;
        struct theme_style style = theme->roles[role];
        if (selected && kind & RENDER_LINK && page->spans[span].link == selected) {
            style = theme->roles[THEME_SELECTED];
        }
        if (kind & RENDER_HEADING) {
            style.attrs |= A_BOLD;
        }
        struct layout_glyph glyph;
        size_t next = offset + layout_next(page->text + offset, line.end - offset,
                                          column, width, &glyph);
        while (match < find->count && find->matches[match].end <= offset) {
            ++match;
        }
        if (match < find->count && find->matches[match].start < next) {
            if (match == find->current) {
                style = theme->roles[THEME_MATCH];
            } else {
                style.attrs |= A_UNDERLINE | A_BOLD;
            }
        }
        offset = next;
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
    const char *protocol = strlen(entry->final_url) >= 8 && ascii_equal(entry->final_url, "https://", 8)
        ? "HTTPS" : "HTTP";
    if (internal_route(entry->final_url)) {
        snprintf(status, sizeof(status), "Local page");
    } else {
        snprintf(status, sizeof(status), "HTTP %ld | %s", entry->status, protocol);
    }
    snprintf(progress, sizeof(progress), "Lines %zu-%zu/%zu | %zu%%",
             total ? view->top + 1 : 0, end, total, total ? (end * 100) / total : 0);
    if (strlen(status) + strlen(progress) + 2 > width) {
        snprintf(progress, sizeof(progress), "Lines %zu-%zu/%zu", total ? view->top + 1 : 0,
                 end, total);
    }
    unsigned status_width = (unsigned)strlen(status);
    unsigned progress_width = (unsigned)strlen(progress);
    if (status_width + progress_width + 1 > width) {
        if (!internal_route(entry->final_url)) {
            snprintf(status, sizeof(status), "%ld %s", entry->status, protocol);
        }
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
    return entry && nav->page ? entry->position.link : 0;
}

static void sync_view(struct view *view, const struct navigation *nav)
{
    const struct history_entry *entry = navigation_entry(nav);
    view->detail = view->local.mode != LOCAL_IDLE || view->exit_confirm || nav->pending.request || view->mode == NUMBER_EDIT || view->mode == FIND_EDIT ||
                   nav->message[0] || selected_link(nav) || view->find_active;
    view->top = entry ? scroll_move(layout_line_at(&nav->layout, entry->position.offset),
                                   nav->layout.count, visible_rows(view), 0, true) : 0;
}

static void draw_editor(int row, unsigned start, unsigned width, const struct text_input *input,
                        struct theme_style style)
{
    size_t offset = input->cursor;
    unsigned columns = 0;
    while (offset) {
        size_t previous = offset - 1;
        while (previous && ((unsigned char)input->text[previous] & 0xc0) == 0x80) {
            --previous;
        }
        uint32_t point;
        if (!utf8_decode((const unsigned char *)input->text + previous, offset - previous, &point)) {
            break;
        }
        int cells = wcwidth((wchar_t)point);
        if (cells < 0 || (unsigned)cells >= width - start - columns) {
            break;
        }
        columns += (unsigned)cells;
        offset = previous;
    }
    draw_label(row, start, width, input->text + offset, style);
    move(row, (int)(start + columns));
}

static void draw_detail(struct view *view, const struct browser_tab *tab, const struct theme *theme)
{
    const struct navigation *nav = &tab->nav;
    int row = view->height - 3;
    unsigned width = (unsigned)view->width;
    if (view->exit_confirm) {
        draw_label(row, 0, width, "Quit WabAEL? [y/N]", theme->roles[THEME_WARNING]);
    } else if (view->local.mode == LOCAL_CONFIRMING) {
        draw_label(row, 0, width, view->local.prompt, theme->roles[THEME_WARNING]);
    } else if (view->local.mode == LOCAL_EDITING) {
        unsigned x = draw_label(row, 0, width - 2, view->local.prompt, theme->roles[THEME_LABEL]);
        x = draw_label(row, x, width - 1, ": ", theme->roles[THEME_LABEL]);
        draw_editor(row, x, width, &view->editor, theme->roles[THEME_TEXT]);
    } else if (nav->pending.request) {
        unsigned x = draw_label(row, 0, width, "Loading ", theme->roles[THEME_WARNING]);
        draw_label(row, x, width, nav->pending.url, theme->roles[THEME_LABEL]);
    } else if (view->mode == FIND_EDIT) {
        unsigned x = draw_label(row, 0, width, "Find: ", theme->roles[THEME_LABEL]);
        draw_editor(row, x, width, &view->editor, theme->roles[THEME_TEXT]);
    } else if (view->mode == NUMBER_EDIT) {
        char prompt[32];
        snprintf(prompt, sizeof(prompt), "Open link: %s_", view->number);
        draw_label(row, 0, width, prompt, theme->roles[THEME_LABEL]);
    } else if (nav->message[0]) {
        draw_label(row, 0, width, nav->message, theme->roles[nav->error ? THEME_ERROR : THEME_LABEL]);
    } else if (selected_link(nav)) {
        const struct render_link *link = &nav->page->document.links[selected_link(nav) - 1];
        if (link->action && nav->page->source) {
            draw_label(row, 0, width, "Local action | Enter to activate", theme->roles[THEME_LABEL]);
            return;
        }
        const char *target = link->url;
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
    } else if (tab->find.query[0]) {
        char results[48];
        if (tab->find.count) {
            snprintf(results, sizeof(results), "Find: %zu / %zu%s", tab->find.current + 1,
                     tab->find.count, tab->find.truncated ? "+" : "");
        } else {
            snprintf(results, sizeof(results), "Find: No matches");
        }
        unsigned x = draw_label(row, 0, width, results, theme->roles[THEME_WARNING]);
        if (x + 2 < width) {
            draw_label(row, x + 2, width, tab->find.query, theme->roles[THEME_LABEL]);
        }
    }
}

static void draw_tabs(const struct browser_tabs *tabs, unsigned width, const struct theme *theme)
{
    size_t slots = width / 12;
    if (slots > tabs->count) {
        slots = tabs->count;
    }
    size_t first = tabs->current >= slots ? tabs->current - slots + 1 : 0;
    unsigned slot = width / (unsigned)slots;
    for (size_t index = 0; index < slots; ++index) {
        size_t number = first + index;
        const struct navigation *nav = &tabs->items[number]->nav;
        const struct history_entry *entry = navigation_entry(nav);
        const char *title = nav->pending.request ? "Loading" :
                            entry ? (*entry->title ? entry->title : entry->final_url) :
                            nav->initial_url ? nav->initial_url : "Home";
        unsigned start = (unsigned)index * slot;
        unsigned end = start + slot - 1;
        char prefix[16];
        snprintf(prefix, sizeof(prefix), "[%u ", (unsigned)number + 1);
        struct theme_style style = theme->roles[number == tabs->current ? THEME_TAB : THEME_LABEL];
        unsigned x = draw_label(2, start, end, prefix, style);
        x = draw_label(2, x, end, title, style);
        draw_label(2, x, end + 1, "]", style);
    }
}

static void draw_view(struct view *view, const struct browser_tabs *tabs, const struct theme *theme)
{
    const struct browser_tab *tab = tabs_current(tabs);
    const struct navigation *nav = &tab->nav;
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
        curs_set(0);
        refresh();
        return;
    }

    draw_label(0, 0, width, "WabAEL", theme->roles[THEME_HEADING]);
    unsigned version_width = sizeof(WABAEL_VERSION) - 1;
    draw_label(0, width - version_width, width, WABAEL_VERSION, theme->roles[THEME_LABEL]);
    bool ready = !nav->pending.request;
    unsigned controls = width >= 52 ? (width - 22) / 2 : 8;
    if (nav->store->profile->private_mode) {
        draw_label(0, 0, width - version_width, "WabAEL · Private", theme->roles[THEME_HEADING]);
    }
    unsigned x = nav->store->profile->private_mode ? controls : draw_label(0, controls, width, width >= 52 ? "[ Back " : "[ ",
                            theme->roles[ready && nav->current ? THEME_TEXT : THEME_LABEL]);
    if (!nav->store->profile->private_mode) {
        x = draw_label(0, x, width, width >= 52 ? "] Forward " : "] ",
                       theme->roles[ready && nav->current + 1 < nav->count ? THEME_TEXT : THEME_LABEL]);
        draw_label(0, x, width, width >= 52 ? "R Reload" : "R",
                   theme->roles[ready ? THEME_TEXT : THEME_LABEL]);
    }

    x = draw_label(1, 0, width, "URL: ", theme->roles[THEME_LABEL]);
    const struct history_entry *entry = navigation_entry(nav);
    if (view->mode != ADDRESS_EDIT) {
        draw_label(1, x, width, entry ? entry->final_url :
                   nav->initial_url ? nav->initial_url : HOME_URL, theme->roles[THEME_URL]);
    }
    if (view->tab_bar) {
        draw_tabs(tabs, width, theme);
    }

    size_t available = visible_rows(view);
    for (size_t row = 0; row < available && view->top + row < nav->layout.count; ++row) {
        draw_line((int)row + 2 + view->tab_bar, width, &nav->page->document,
                  nav->layout.lines[view->top + row], selected_link(nav), &tab->find, theme);
    }
    if (view->detail && view->mode != FIND_EDIT && view->local.mode != LOCAL_EDITING) {
        draw_detail(view, tab, theme);
    }
    draw_status(view, nav, theme);
    const char *shortcuts = nav->pending.request ? "Esc Cancel | Q Quit" :
        view->local.mode == LOCAL_EDITING ? "Enter Confirm | Esc Cancel" :
        view->mode == NUMBER_EDIT ? "Enter Open | Esc Cancel" :
        view->mode != BROWSING ? "Enter Confirm | Esc Cancel" :
        width >= 50 ? "Ctrl+L URL | t Tab | / Find | Tab Links | Q Quit" :
        width >= 34 ? "Ctrl+L URL | / Find | t Tab | Q" : "Ctrl+L URL | / Find | Q";
    char custom[128];
    if (!nav->pending.request && view->mode == BROWSING && view->local.mode == LOCAL_IDLE) {
        char address[24], find[24], tabkey[24], quit[24];
        bindings_hint(&view->bindings, "address", "Ctrl+L", address);
        bindings_hint(&view->bindings, "find", "/", find);
        bindings_hint(&view->bindings, "new_tab", "t", tabkey);
        bindings_hint(&view->bindings, "quit", "Q", quit);
        if (width >= 40) {
            snprintf(custom, sizeof(custom), "%s URL | %s Tab | %s Find | %s Quit",
                     address, tabkey, find, quit);
        } else {
            snprintf(custom, sizeof(custom), "%s URL | %s Find", address, find);
        }
        shortcuts = custom;
    }
    draw_label(view->height - 1, 0, width - 1, shortcuts, theme->roles[THEME_LABEL]);
    bool editing = view->mode == ADDRESS_EDIT || view->mode == FIND_EDIT ||
                   view->local.mode == LOCAL_EDITING;
    if (view->mode == ADDRESS_EDIT) {
        draw_editor(1, x, width, &view->editor, theme->roles[THEME_URL]);
    } else if (view->mode == FIND_EDIT || view->local.mode == LOCAL_EDITING) {
        draw_detail(view, tab, theme);
    }
    curs_set(editing ? 1 : 0);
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

static void show_match(struct browser_tab *tab)
{
    if (tab->find.count && tab->nav.page) {
        navigation_position(&tab->nav)->offset = tab->find.matches[tab->find.current].start;
    }
}

static void sync_find(struct browser_tab *tab)
{
    const struct history_entry *entry = navigation_entry(&tab->nav);
    if (entry && tab->nav.page && tab->find.query[0] && tab->find.document_id != entry->document_id) {
        size_t previous = tab->find.current;
        if (find_text(&tab->find, &tab->nav.page->document, tab->find.query)) {
            tab->find.document_id = entry->document_id;
            if (previous < tab->find.count) {
                tab->find.current = previous;
            }
        } else {
            find_free(&tab->find);
        }
    }
}

static void start_editor(struct view *view, struct browser_tab *tab, enum input_mode mode)
{
    const struct history_entry *entry = navigation_entry(&tab->nav);
    const char *text = mode == FIND_EDIT ? tab->find.query :
                       entry && !navigation_is_home(&tab->nav) ? entry->final_url :
                       !entry && tab->initial_url ? tab->initial_url : "";
    input_set(&view->editor, text);
    view->mode = mode;
}

static void accept_editor(struct view *view, struct browser_tab *tab)
{
    struct navigation *nav = &tab->nav;
    if (view->mode == ADDRESS_EDIT) {
        char *target = NULL;
        const char *error;
        const char *typed = ini_trim(view->editor.text);
        if (internal_route(typed)) {
            navigation_local(nav, typed);
        } else if (address_url(nav->store->provider, typed, &target, &error)) {
            navigation_open_url(nav, target);
            free(target);
        } else {
            navigation_message(nav, error, true);
        }
    } else if (nav->page) {
        if (find_text(&tab->find, &nav->page->document, view->editor.text)) {
            tab->find.document_id = navigation_entry(nav)->document_id;
            navigation_position(nav)->link = 0;
            navigation_message(nav, "", false);
            show_match(tab);
        } else {
            navigation_message(nav, "Unable to search this page", true);
        }
    }
    view->mode = BROWSING;
}

static bool edit_key(struct view *view, struct browser_tab *tab, int key, bool special)
{
    struct text_input *input = &view->editor;
    size_t limit = view->mode == FIND_EDIT ? FIND_QUERY_LIMIT : INPUT_LIMIT;
    if (!special && key == 27) {
        view->mode = BROWSING;
        view->local.mode = LOCAL_IDLE;
    } else if ((!special && (key == '\n' || key == '\r')) || (special && key == KEY_ENTER)) {
        if (view->local.mode == LOCAL_EDITING) {
            local_submit(&view->local, &tab->nav, input->text, &view->bindings);
        } else {
            accept_editor(view, tab);
        }
    } else if ((special && key == KEY_HOME) || (!special && key == 1)) {
        input->cursor = 0;
    } else if ((special && key == KEY_END) || (!special && key == 5)) {
        input->cursor = input->length;
    } else if (!special && key == 21) {
        input_set(input, "");
    } else if (!special && key == 23) {
        input_delete_word(input);
    } else if (special && (key == KEY_LEFT || key == KEY_RIGHT)) {
        input_move(input, key == KEY_RIGHT);
    } else if ((special && key == KEY_BACKSPACE) || (!special && (key == 127 || key == 8))) {
        input_delete(input, true);
    } else if (special && key == KEY_DC) {
        input_delete(input, false);
    } else if (!special) {
        input_insert(input, (wchar_t)key, limit);
    }
    return true;
}

static bool text_editing(const struct view *view)
{
    return view->mode == ADDRESS_EDIT || view->mode == FIND_EDIT || view->local.mode == LOCAL_EDITING;
}

static void open_selection(struct view *view, struct navigation *nav, size_t number)
{
    if (!local_select(&view->local, nav, number, &view->editor)) {
        navigation_open_link(nav, number);
    }
}

static bool handle_key(struct view *view, struct browser_tabs *tabs, int key, bool special)
{
    struct browser_tab *tab = tabs_current(tabs);
    struct navigation *nav = &tab->nav;
    if (key == PASTE_START || key == PASTE_END) {
        view->pasting = key == PASTE_START;
        view->paste = (struct paste_input){0};
        return key == PASTE_END && text_editing(view);
    }
    if (view->pasting) {
        if (!special && text_editing(view)) {
            size_t limit = view->mode == FIND_EDIT ? FIND_QUERY_LIMIT : INPUT_LIMIT;
            input_paste_byte(&view->editor, &view->paste, (unsigned char)key, limit);
        }
        return false;
    }
    if (text_editing(view)) {
        return edit_key(view, tab, key, special);
    }
    if (view->local.mode == LOCAL_CONFIRMING) {
        if (key == 'y' || key == 'Y') {
            local_submit(&view->local, nav, "", &view->bindings);
        } else if (key == 'n' || key == 'N' || key == 27) {
            view->local.mode = LOCAL_IDLE;
        }
        return true;
    }

    bool enter = key == '\n' || key == '\r' || key == KEY_ENTER;
    if (view->mode == NUMBER_EDIT) {
        if (key >= '0' && key <= '9' && view->digits < NUMBER_DIGITS) {
            view->number[view->digits++] = (char)key;
            view->number[view->digits] = '\0';
        } else if (enter || key == 27) {
            size_t number = read_number(view);
            view->mode = BROWSING;
            if (enter) {
                open_selection(view, nav, number);
            }
        } else if (key == KEY_BACKSPACE || key == 127 || key == 8) {
            view->number[--view->digits] = '\0';
            if (!view->digits) {
                view->mode = BROWSING;
            }
        }
        return true;
    }

    key = bindings_dispatch(&view->bindings, key);
    enter = key == '\n' || key == '\r' || key == KEY_ENTER;
    if (key == 't' || key == 20) {
        tabs_new(tabs, NULL);
    } else if (key == 'x' || key == 23) {
        tabs_close(tabs);
    } else if (key == '}' || key == TAB_NEXT) {
        tabs_switch(tabs, (tabs->current + 1) % tabs->count);
    } else if (key == '{' || key == TAB_PREVIOUS) {
        tabs_switch(tabs, tabs->current ? tabs->current - 1 : tabs->count - 1);
    } else if (key >= ALT_TAB_FIRST && key < ALT_TAB_FIRST + 9) {
        tabs_switch(tabs, (size_t)(key - ALT_TAB_FIRST));
    } else if (nav->pending.request) {
        if (key == 27) {
            navigation_cancel(nav);
        } else {
            return scroll_key(view, nav, key);
        }
    } else if (key == 'H' || key == ALT_HOME) {
        navigation_home(nav);
    } else if (key == 'I') {
        navigation_local(nav, HOME_URL);
    } else if (key == 'S' || key == 'B' || key == 'Y' || key == 8 || key == 'D' || key == 'A') {
        enum internal_page target = key == 'S' ? INTERNAL_SETTINGS : key == 'B' ? INTERNAL_BOOKMARKS :
                                    key == 'D' ? INTERNAL_DATA : key == 'A' ? INTERNAL_ABOUT : INTERNAL_HISTORY;
        navigation_local(nav, internal_address(target));
    } else if (key == 4) {
        local_bookmark(&view->local, nav, &view->editor);
    } else if (key == 12 || (enter && navigation_is_home(nav) && !selected_link(nav))) {
        start_editor(view, tab, ADDRESS_EDIT);
    } else if (key == '/' || key == 6) {
        if (nav->page) {
            start_editor(view, tab, FIND_EDIT);
        }
    } else if ((key == 'n' || key == 'N') && tab->find.count && nav->page) {
        size_t count = tab->find.count;
        if (key == 'n') {
            tab->find.current = (tab->find.current + 1) % count;
        } else {
            tab->find.current = tab->find.current ? tab->find.current - 1 : count - 1;
        }
        show_match(tab);
    } else if (key >= '0' && key <= '9') {
        view->mode = NUMBER_EDIT;
        view->number[0] = (char)key;
        view->number[1] = '\0';
        view->digits = 1;
    } else if ((key == 'T' || key == LINK_NEW_TAB) && selected_link(nav)) {
        const struct render_link *link = &nav->page->document.links[selected_link(nav) - 1];
        if (!link->action) {
            tabs_new(tabs, link->url);
        }
    } else if (enter && selected_link(nav)) {
        open_selection(view, nav, selected_link(nav));
    } else if (key == '\t' || key == KEY_BTAB || (nav->page &&
               nav->page->source == INTERNAL_SETTINGS && (key == KEY_UP || key == KEY_DOWN))) {
        select_link(view, nav, key == KEY_BTAB || key == KEY_UP);
    } else if (key == 27) {
        if (tab->find.query[0]) {
            find_free(&tab->find);
        } else if (navigation_position(nav)) {
            navigation_position(nav)->link = 0;
        }
        view->preview_start = 0;
        navigation_message(nav, "", false);
    } else if (!small(view) && selected_link(nav) && !nav->message[0] &&
               !nav->page->document.links[selected_link(nav) - 1].action &&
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
    if (nav &&
        !http_wait_spec(nav->pending.request, &input, &output, &errors, &nfds, &timeout)) {
        navigation_cancel(nav);
        navigation_message(nav, "unable to wait for HTTP request", true);
        return true;
    }
    FD_SET(STDIN_FILENO, &input);

    /* pselect atomically unblocks signals while waiting, including a pending resize. */
    return pselect(nfds, &input, &output, &errors, nav ? &timeout : NULL,
                   wait_mask) >= 0 || errno == EINTR;
}

static bool event_loop(struct browser_tabs *tabs, const sigset_t *wait_mask, bool *save_session)
{
    struct view view = {0};
    struct theme theme;
    char previous_preset[24] = "";
    char previous_colors[10][16] = {{0}};
    struct browser_profile *profile = tabs->store.profile;
    bool keys_bad = !profile->no_config && *profile->keys_file &&
                    !bindings_load(&view.bindings, profile->keys_file);
    if (keys_bad) {
        navigation_message(&tabs_current(tabs)->nav, "Some keybindings were invalid or conflicting", true);
    }
    bool redraw = true;
    bool resized = true;
    uint64_t last_tab = 0;

    while (!stop_signal && tabs->count) {
        tabs_load_current(tabs);
        struct browser_tab *tab = tabs_current(tabs);
        struct navigation *nav = &tab->nav;
        navigation_restore(nav);
        if (nav->tab_id != last_tab) {
            last_tab = nav->tab_id;
            view.mode = BROWSING;
            view.local.mode = LOCAL_IDLE;
            view.preview_start = 0;
            view.preview_next = 0;
            redraw = true;
        }
        if (resized || resize_signal) {
            resized = false;
            resize_signal = 0;
            if (!resize_view(&view, tabs)) {
                return false;
            }
            redraw = true;
        }
        if (nav->changed) {
            view.preview_start = 0;
            view.preview_next = 0;
            nav->changed = false;
            sync_find(tab);
            redraw = true;
        }
        if (redraw) {
            view.tab_bar = tabs->count > 1;
            view.find_active = tab->find.query[0] != '\0';
            sync_view(&view, nav);
            bool preview = nav->page && nav->page->source == INTERNAL_SETTINGS &&
                           nav->local.preview_theme && nav->local.draft;
            const struct browser_config *colors = preview ? nav->local.draft : &profile->config;
            if (strcmp(previous_preset, colors->theme) ||
                memcmp(previous_colors, colors->colors, sizeof(previous_colors))) {
                theme_init(&theme, colors);
                strcpy(previous_preset, colors->theme);
                memcpy(previous_colors, colors->colors, sizeof(previous_colors));
            }
            draw_view(&view, tabs, &theme);
            redraw = false;
        }

        wint_t key;
        int kind;
        if (view.pasting) {
            /* Keep incomplete UTF-8 across nonblocking reads; keypad still recognizes paste end. */
            int byte = getch();
            kind = byte == ERR ? ERR : byte >= KEY_MIN ? KEY_CODE_YES : OK;
            key = byte == ERR ? 0 : (wint_t)byte;
        } else {
            kind = get_wch(&key);
        }
        if (kind != ERR) {
            if (kind == OK && !view.pasting && key == 3) {
                break;
            }
            if (view.exit_confirm && kind == OK) {
                view.exit_confirm = false;
                if (key == 'y' || key == 'Y') {
                    *save_session = true;
                    break;
                }
                redraw = true;
                continue;
            }
            if (!view.pasting && !text_editing(&view) && view.local.mode == LOCAL_IDLE &&
                (key <= 127 || kind == KEY_CODE_YES)) {
                int mapped = bindings_dispatch(&view.bindings, (int)key);
                if (mapped == 'q' || mapped == 'Q') {
                    if (!profile->config.confirm_exit) {
                        *save_session = true;
                        break;
                    }
                    view.exit_confirm = true;
                    redraw = true;
                    continue;
                }
            }
            if (kind == KEY_CODE_YES && key == KEY_RESIZE) {
                resized = true;
            } else if (kind == KEY_CODE_YES || key <= 0x10ffff) {
                /* A Unicode code point can have the same value as an ncurses key code. */
                if (kind == OK && key > 127 && !view.pasting) {
                    if (text_editing(&view)) {
                        redraw = edit_key(&view, tab, (int)key, false);
                    }
                } else {
                    redraw = handle_key(&view, tabs, (int)key, kind == KEY_CODE_YES);
                }
            }
            continue;
        }

        struct navigation *loading = tabs_loading(tabs);
        if (loading) {
            navigation_update(loading);
            if (!loading->pending.request) {
                redraw = true;
                continue;
            }
        }
        if (!wait_for_event(loading, wait_mask)) {
            return false;
        }
        redraw = loading && !loading->pending.request;
    }
    return tabs->count != 0;
}

static void define_shortcuts(void)
{
    static const struct { const char *sequence; int key; } shortcuts[] = {
        {"\033[1;3D", ALT_BACK}, {"\033[1;3C", ALT_FORWARD},
        {"\033\033[D", ALT_BACK}, {"\033\033[C", ALT_FORWARD},
        {"\033\033OD", ALT_BACK}, {"\033\033OC", ALT_FORWARD},
        {"\033[1;3H", ALT_HOME},
        {"\033[9;5u", TAB_NEXT}, {"\033[27;5;9~", TAB_NEXT}, {"\033[1;5I", TAB_NEXT},
        {"\033[9;6u", TAB_PREVIOUS}, {"\033[27;6;9~", TAB_PREVIOUS},
        {"\033[1;6I", TAB_PREVIOUS}, {"\033[1;5Z", TAB_PREVIOUS},
        {"\033[13;2u", LINK_NEW_TAB}, {"\033[27;2;13~", LINK_NEW_TAB},
        {"\033[200~", PASTE_START}, {"\033[201~", PASTE_END}
    };
    for (size_t index = 0; index < sizeof(shortcuts) / sizeof(*shortcuts); ++index) {
        define_key(shortcuts[index].sequence, shortcuts[index].key);
    }
    for (int index = 0; index < 9; ++index) {
        char sequence[] = {'\033', (char)('1' + index), '\0'};
        define_key(sequence, ALT_TAB_FIRST + index);
    }
}

bool tui_run(const char *url, struct browser_profile *profile)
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
    bool save_session = false;
    struct browser_tabs tabs = {.width = MIN_COLUMNS,
        .store = {.provider = &profile->provider, .profile = profile}};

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
            define_shortcuts();
            int cursor = curs_set(0);
            fputs("\033[?2004h", stdout);
            fflush(stdout);
            if (tabs_start(&tabs, url)) {
                success = event_loop(&tabs, &wait_mask, &save_session);
            }
            fputs("\033[?2004l", stdout);
            fflush(stdout);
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
    } else {
        const struct navigation *nav = &tabs_current(&tabs)->nav;
        if (!nav->count && nav->error) {
            fputs("wabael: ", stderr);
            write_safe_text(stderr, nav->message, strlen(nav->message));
            fputc('\n', stderr);
            success = false;
        }
    }
    if (success && save_session && !stop_signal && !tabs_save(&tabs)) {
        fputs("wabael: unable to save session\n", stderr);
        success = false;
    }
    tabs_free(&tabs);
    return success;
}
