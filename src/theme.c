#include "theme.h"

void theme_init(struct theme *theme)
{
    static const struct {
        unsigned red, green, blue;
        short indexed;
        short basic;
        attr_t attrs;
    } palette[THEME_ROLE_COUNT] = {
        [THEME_TEXT] = {238, 239, 241, 255, COLOR_WHITE, A_NORMAL},
        [THEME_LABEL] = {160, 160, 160, 247, COLOR_WHITE, A_DIM},
        [THEME_URL] = {0, 176, 40, 34, COLOR_GREEN, A_NORMAL},
        [THEME_LINK] = {130, 186, 255, 111, COLOR_CYAN, A_UNDERLINE},
        [THEME_HEADING] = {238, 239, 241, 255, COLOR_WHITE, A_BOLD},
        [THEME_OK] = {0, 176, 40, 34, COLOR_GREEN, A_BOLD},
        [THEME_WARNING] = {255, 214, 80, 221, COLOR_YELLOW, A_BOLD},
        [THEME_ERROR] = {255, 96, 96, 203, COLOR_RED, A_BOLD}
    };

    bool color = has_colors() && start_color() != ERR && use_default_colors() != ERR;
    for (short index = 0; index < THEME_ROLE_COUNT; ++index) {
        theme->roles[index] = (struct theme_style){.attrs = palette[index].attrs};
        if (!color || COLORS < 8 || index + 1 >= COLOR_PAIRS) {
            continue;
        }

        short foreground = COLORS >= 256 ? palette[index].indexed : palette[index].basic;
        short custom = (short)(16 + index);
        if (COLORS > custom && can_change_color() &&
            init_color(custom, (short)(palette[index].red * 1000 / 255),
                       (short)(palette[index].green * 1000 / 255),
                       (short)(palette[index].blue * 1000 / 255)) != ERR) {
            foreground = custom;
        }
        short pair = (short)(index + 1);
        if (init_pair(pair, foreground, -1) != ERR) {
            theme->roles[index].pair = pair;
            if (index == THEME_LINK) {
                theme->roles[index].attrs = A_NORMAL;
            } else if (index == THEME_LABEL && COLORS >= 256) {
                theme->roles[index].attrs = A_NORMAL;
            }
        }
    }
}
