/*
 * This file is part of libnsfb, http://www.netsurf-browser.org/
 * Licenced under the MIT License,
 *                http://www.opensource.org/licenses/mit-license.php
 */

#ifndef KOLIBRI_KEYS_H
#define KOLIBRI_KEYS_H

#include <stdbool.h>
#include <stdint.h>

/** The keyboard layout of the system, and the accent that waits for a letter. */
struct kolibri_keys {
    uint8_t layout[3][128];
    int language;
    uint32_t accent;
};

/** Whether a scan code is the one of a key that writes a character. */
bool kolibri_key_writes(int scan);

/**
 * Find the characters a key press writes.
 *
 * \param keys   layout of the keyboard
 * \param scan   scan code of the key
 * \param shift  whether the characters of the shift key are wanted
 * \param alt    whether the right alt key is down
 * \param out    the characters, in Unicode
 * \return number of characters, 0 to 2
 */
int kolibri_key_text(struct kolibri_keys *keys, int scan, bool shift, bool alt,
                     uint32_t out[2]);

/**
 * Find the key of a shortcut made with the control key: a letter, a digit,
 * or a sign, in ASCII.
 */
int kolibri_key_shortcut(const struct kolibri_keys *keys, int scan);

#endif
