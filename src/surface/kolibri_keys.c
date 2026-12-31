/*
 * This file is part of libnsfb, http://www.netsurf-browser.org/
 * Licenced under the MIT License,
 *                http://www.opensource.org/licenses/mit-license.php
 */

#include <stddef.h>
#include <string.h>

#include "kolibri_keys.h"

#define FINNISH 2
#define GERMAN 3
#define RUSSIAN 4
#define FRENCH 5
#define UKRAINIAN 7
#define ACCENT_KEY 0x1a
#define E_KEY 0x12
#define STAR_KEY 0x37
#define CIRCUMFLEX '^'
#define DIAERESIS 0xa8

static const char us_keys[] =
    "\0\0001234567890-=\0\0qwertyuiop[]\0\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";

bool kolibri_key_writes(int scan)
{
    return scan == 0x56 ||
        (scan > 0 && scan < (int)sizeof us_keys && us_keys[scan] != 0);
}

/** Convert a character of a Finnish, German or French layout. */
static uint32_t from_old_western(uint8_t c)
{
    static const struct { uint8_t from; uint16_t to; } table[] = {
        {0x15, 0xa7}, {0x1d, 0xb0}, {0x8f, 0xa4}, {0x92, 0xf9}, {0x94, 0xa3},
        {0x95, 0xa8}, {0x96, 0xb5}, {0x98, '`'}, {0xc0, 0xe5}, {0xc1, 0xe4},
        {0xc2, 0xf6}, {0xc3, 0xdc}, {0xc5, '`'}, {0xc8, 0xc5}, {0xc9, 0xc4},
        {0xca, 0xd6}, {0xcb, 0xfc}, {0xcd, 0xe9}, {0xce, 0xe8}, {0xd0, 0xe0},
        {0xd3, 0xe7}
    };
    size_t i;

    for (i = 0; i < sizeof table / sizeof *table; i++) {
        if (table[i].from == c) return table[i].to;
    }
    return 0;
}

/** Convert a character of a Russian or Ukrainian layout, which is in cp866. */
static uint32_t from_cyrillic(uint8_t c)
{
    static const uint16_t last[] = {
        0x401, 0x451, 0x404, 0x454, 0x407, 0x457, 0x40e, 0x45e
    };

    if (c >= 0x80 && c < 0xb0) return 0x410 + c - 0x80;
    if (c >= 0xe0 && c < 0xf0) return 0x440 + c - 0xe0;
    if (c >= 0xf0 && c < 0xf8) return last[c - 0xf0];
    return 0;
}

/** Convert a character of a layout to Unicode, 0 if there is none. */
static uint32_t to_unicode(int language, uint8_t c)
{
    if (c >= ' ' && c < 0x7f) return c;
    switch (language) {
    case FINNISH:
    case GERMAN:
    case FRENCH:
        return from_old_western(c);
    case RUSSIAN:
    case UKRAINIAN:
        return from_cyrillic(c);
    }
    if (c == 0x80) return 0x20ac;
    if (c == 0x88) return CIRCUMFLEX;
    return c >= 0xa0 ? c : 0;
}

/** Put an accent on a letter, 0 if that can't be done. */
static uint32_t with_accent(uint32_t accent, uint32_t letter)
{
    static const char letters[] = "aeiouyAEIOUY";
    static const uint16_t circumflex[] = {
        0xe2, 0xea, 0xee, 0xf4, 0xfb, 0x177, 0xc2, 0xca, 0xce, 0xd4, 0xdb, 0x176
    };
    static const uint16_t diaeresis[] = {
        0xe4, 0xeb, 0xef, 0xf6, 0xfc, 0xff, 0xc4, 0xcb, 0xcf, 0xd6, 0xdc, 0x178
    };
    const char *found;

    if (letter == ' ' || letter == accent) return accent;
    if (letter >= 0x80) return 0;
    found = strchr(letters, (int)letter);
    if (found == NULL) return 0;
    return (accent == CIRCUMFLEX ? circumflex : diaeresis)[found - letters];
}

int kolibri_key_text(struct kolibri_keys *keys, int scan, bool shift, bool alt,
                     uint32_t out[2])
{
    uint8_t byte = alt ? keys->layout[2][scan] : 0;
    uint32_t c, accent = keys->accent;

    if (byte == 0) {
        alt = false;
        byte = keys->layout[shift ? 1 : 0][scan];
    }
    c = scan == STAR_KEY ? '*' : to_unicode(keys->language, byte);
    if (alt && scan == E_KEY && keys->language == FRENCH) c = 0x20ac;
    if (c == 0) return 0;
    if (accent == 0) {
        if (scan == ACCENT_KEY && !alt && (c == CIRCUMFLEX || c == DIAERESIS)) {
            keys->accent = c;
            return 0;
        }
        out[0] = c;
        return 1;
    }
    keys->accent = 0;
    out[0] = with_accent(accent, c);
    if (out[0] != 0) return 1;
    out[0] = accent;
    out[1] = c;
    return 2;
}

int kolibri_key_shortcut(const struct kolibri_keys *keys, int scan)
{
    uint8_t c = keys->layout[0][scan];

    if ((c >= 'a' && c <= 'z') || c == '-' || c == '=') return c;
    return scan < (int)sizeof us_keys ? us_keys[scan] : 0;
}
