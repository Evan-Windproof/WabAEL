#include "theme.h"

#include <stdlib.h>
#include <string.h>

static short palette_color(const char *value, short fallback)
{
    static const char *const names[] = {"black", "red", "green", "yellow",
                                        "blue", "magenta", "cyan", "white"};
    static const unsigned rgb[] = {0, 0xcd0000, 0x00cd00, 0xcdcd00, 0x0000ee, 0xcd00cd,
                                   0x00cdcd, 0xe5e5e5};
    if (!strcmp(value, "default")) {
        return fallback;
    }
    for (short i = 0; i < 8; ++i) {
        if (!strcmp(value, names[i])) {
            return i;
        }
    }

    unsigned target = (unsigned)strtoul(value + 1, NULL, 16);
    if (COLORS >= 256) {
        int r = (int)(target >> 16);
        int g = (int)((target >> 8) & 255);
        int b = (int)(target & 255);
        if (abs(r - g) < 12 && abs(b - g) < 12 && g >= 8 && g <= 238) {
            return (short)(232 + (g - 8) / 10);
        }
        return (short)(16 + 36 * ((r + 25) / 51) + 6 * ((g + 25) / 51) + (b + 25) / 51);
    }
    short nearest = 0;
    unsigned best = 200000;
    for (short i = 0; i < 8; ++i) {
        int r = (int)(target >> 16) - (int)(rgb[i] >> 16);
        int g = (int)((target >> 8) & 255) - (int)((rgb[i] >> 8) & 255);
        int b = (int)(target & 255) - (int)(rgb[i] & 255);
        unsigned diff = (unsigned)(r * r + g * g + b * b);
        if (diff < best) {
            best = diff;
            nearest = i;
        }
    }
    return nearest;
}

void theme_init(struct theme *theme, const struct browser_config *config)
{
    static const short fallback[] = {
        COLOR_WHITE, COLOR_WHITE, COLOR_GREEN, COLOR_CYAN, COLOR_WHITE, COLOR_GREEN,
        COLOR_YELLOW, COLOR_RED, COLOR_CYAN, COLOR_WHITE, COLOR_YELLOW
    };
    static const attr_t attrs[] = {
        A_NORMAL, A_DIM, A_NORMAL, A_UNDERLINE, A_BOLD, A_BOLD, A_BOLD, A_BOLD,
        A_REVERSE | A_BOLD, A_REVERSE | A_BOLD, A_REVERSE | A_BOLD
    };
    static const char *const original[] = {
        "default", "#EEEFF1", "#A0A0A0", "#82BAFF", "#00B028", "#28563D",
        "default", "#FF5555", "#E5C07B", "default"
    };
    static const int fields[] = {1, 2, 4, 3, 1, 4, 8, 7, 3, 6, 9};
    bool mono = !strcmp(config->theme, "monochrome");
    bool dark = !strcmp(config->theme, "dark");
    bool high = !strcmp(config->theme, "high-contrast");
    bool color = !mono && has_colors() && start_color() != ERR && use_default_colors() != ERR;
    for (short index = 0; index < THEME_ROLE_COUNT; ++index) {
        theme->roles[index] = (struct theme_style){.attrs = attrs[index]};
        if (!color || COLORS < 8 || index + 1 >= COLOR_PAIRS) {
            continue;
        }
        const char *hex = config->colors[fields[index]];
        short foreground = COLORS < 16 && !strcmp(hex, original[fields[index]]) ?
                           fallback[index] : palette_color(hex, fallback[index]);
        short background = palette_color(config->colors[0], dark || high ? COLOR_BLACK : -1);
        if (high && (index == THEME_TEXT || index == THEME_LABEL || index == THEME_HEADING)) {
            foreground = COLOR_WHITE;
        }
        if (index == THEME_SELECTED && strcmp(config->colors[5], "default") &&
            (COLORS >= 16 || config->colors[5][0] != '#')) {
            background = palette_color(config->colors[5], COLOR_BLACK);
            theme->roles[index].attrs = A_BOLD;
        }
        if (index == THEME_MATCH && strcmp(hex, "default")) {
            theme->roles[index].attrs = A_BOLD;
        }
        if (index == THEME_LINK || (index == THEME_LABEL && COLORS >= 256)) {
            theme->roles[index].attrs = A_NORMAL;
        }
        if (init_pair(index + 1, foreground, background) != ERR) {
            theme->roles[index].pair = index + 1;
        }
    }
}
