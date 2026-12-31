/*
 * This file is part of libnsfb, http://www.netsurf-browser.org/
 * Licenced under the MIT License,
 *                http://www.opensource.org/licenses/mit-license.php
 */

/**
 * \file
 * Test of the keys of the KolibriOS surface. It needs the file
 * programs/system/taskbar/KEYMAP.KEY of the KolibriOS sources:
 *
 *   cc -o keys test/kolibri_keys.c src/surface/kolibri_keys.c
 *   ./keys KEYMAP.KEY
 */

#include <stdio.h>
#include <string.h>

#include "../src/surface/kolibri_keys.h"

static int failed;

/** Load a layout from the file KEYMAP.KEY of KolibriOS. */
static void load(struct kolibri_keys *keys, const char *path, int language)
{
    FILE *file = fopen(path, "rb");

    memset(keys, 0, sizeof *keys);
    keys->language = language;
    if (file == NULL || fseek(file, (language - 1) * 384L, SEEK_SET) != 0 ||
        fread(keys->layout, 384, 1, file) != 1) {
        printf("can't read %s\n", path);
        failed = 1;
    }
    if (file != NULL) fclose(file);
}

/**
 * Press keys and compare the characters.
 *
 * \param keys      layout of the keyboard
 * \param presses   scan codes, plus 0x100 for shift and 0x200 for alt, 0 ends
 * \param expected  the characters, 0 ends
 */
static void check(struct kolibri_keys *keys, const int *presses, const uint32_t *expected)
{
    uint32_t got[64] = {0};
    int n = 0, i;

    for (i = 0; presses[i] != 0; i++) {
        n += kolibri_key_text(keys, presses[i] & 0xff, presses[i] & 0x100,
                              presses[i] & 0x200, got + n);
    }
    for (i = 0; i <= n; i++) {
        if (got[i] != expected[i]) {
            printf("language %d, key 0x%x: character %d is 0x%x, not 0x%x\n",
                   keys->language, presses[0], i, got[i], expected[i]);
            failed = 1;
            return;
        }
    }
}

#define CHECK(presses, ...) \
    check(&keys, (const int[]){PRESS presses, 0}, (const uint32_t[]){__VA_ARGS__, 0})
#define PRESS(...) __VA_ARGS__

int main(int argc, char **argv)
{
    struct kolibri_keys keys;

    if (argc != 2) return 2;
    load(&keys, argv[1], 1);
    CHECK((0x10, 0x110, 0x03, 0x103, 0x1a, 0x07, 0x107), 'q', 'Q', '2', '@', '[', '6', '^');
    CHECK((0x210, 0x39, 0x37, 0x56), 'q', ' ', '*', '<');

    load(&keys, argv[1], 5);
    CHECK((0x10, 0x11, 0x1e, 0x27, 0x32, 0x110), 'a', 'z', 'q', 'm', ',', 'A');
    CHECK((0x02, 0x03, 0x04, 0x05, 0x06, 0x07), '&', 0xe9, '"', '\'', '(', '-');
    CHECK((0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d), 0xe8, '_', 0xe7, 0xe0, ')', '=');
    CHECK((0x102, 0x10b, 0x10c, 0x10d), '1', '0', 0xb0, '+');
    CHECK((0x203, 0x204, 0x205, 0x206, 0x207, 0x208), '~', '#', '{', '[', '|', '`');
    CHECK((0x209, 0x20a, 0x20b, 0x20c, 0x20d, 0x212), '\\', '^', '@', ']', '}', 0x20ac);
    CHECK((0x1b, 0x11b, 0x28, 0x128, 0x2b, 0x12b), '$', 0xa3, 0xf9, '%', '*', 0xb5);
    CHECK((0x33, 0x133, 0x34, 0x134, 0x35, 0x135), ';', '.', ':', '/', '!', 0xa7);
    CHECK((0x56, 0x156, 0x132), '<', '>', '?');
    CHECK((0x1a, 0x12, 0x11a, 0x17), 0xea, 0xef);
    CHECK((0x1a, 0x39, 0x1a, 0x1a, 0x1a, 0x10, 0x1a, 0x110), '^', '^', 0xe2, 0xc2);
    CHECK((0x1a, 0x14, 0x11a, 0x03), '^', 't', 0xa8, 0xe9);
    if (kolibri_key_shortcut(&keys, 0x10) != 'a' || kolibri_key_shortcut(&keys, 0x0b) != '0' ||
        kolibri_key_shortcut(&keys, 0x07) != '-' || kolibri_key_shortcut(&keys, 0x0d) != '=' ||
        kolibri_key_shortcut(&keys, 0x2f) != 'v') {
        printf("wrong French shortcut\n");
        failed = 1;
    }

    load(&keys, argv[1], 3);
    CHECK((0x15, 0x1a, 0x27, 0x28, 0x11a, 0x127, 0x128), 'z', 0xfc, 0xf6, 0xe4, 0xdc, 0xd6, 0xc4);
    load(&keys, argv[1], 4);
    CHECK((0x10, 0x110, 0x31, 0x29), 0x439, 0x419, 0x442, 0x451);
    if (kolibri_key_shortcut(&keys, 0x2e) != 'c') {
        printf("wrong Russian shortcut\n");
        failed = 1;
    }
    load(&keys, argv[1], 9);
    CHECK((0x03, 0x08, 0x0a, 0x0b, 0x28), 0xe9, 0xe8, 0xe7, 0xe0, 0xf9);
    CHECK((0x1a, 0x12, 0x212, 0x256), 0xea, 0x20ac, '\\');
    if (!failed) printf("ok\n");
    return failed;
}
