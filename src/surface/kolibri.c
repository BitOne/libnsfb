/*
 * This file is part of libnsfb, http://www.netsurf-browser.org/
 * Licenced under the MIT License,
 *                http://www.opensource.org/licenses/mit-license.php
 */

#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "libnsfb.h"
#include "libnsfb_plot.h"
#include "libnsfb_event.h"

#include "nsfb.h"
#include "surface.h"
#include "plot.h"
#include "kolibri_keys.h"

#define QUEUE 64
#define CHANGES 64
#define ROOM 24
#define SMALL 4096
#define COVERS 8
#define POINTER 34
#define REST 5
#define SCREEN_MEMORY 0x800000
#define ANY_WINDOW_STYLE 0x73f0f0f0
#define BARE_WINDOW_STYLE 0x71f0f0f0
#define UNMOVABLE 0x01000000
#define MAXIMIZED 1
#define HELD_LSHIFT 0x01
#define HELD_RSHIFT 0x02
#define HELD_LCTRL 0x04
#define HELD_RCTRL 0x08
#define HELD_RALT 0x20
#define HELD_ALL 0x2f
#define CAPS_LOCK 0x40

struct kolibri {
    nsfb_event_t queue[QUEUE];
    int head, count;
    int x, y, buttons;
    int extended;
    int held;
    struct kolibri_keys keys;
    int placed;
    uint32_t slot;
    struct {
        uint32_t position;
        uint8_t buttons, active;
    } changes[CHANGES];
    volatile uint32_t added, taken;
    uint32_t pointer, since;
    bool full, area_changed;
    int old_box[4];
    uint32_t old_columns, old_rows;
};

/** What a thread has on the screen, see function 9 of the kernel. */
struct window {
    int place, last;
    int x, y, w, h;
    int inner_x, inner_y, inner_w, inner_h;
    bool hidden;
};

void nsfb_screen_rows(uint32_t at, const void *from, int width, int height,
                      int screen_pitch, int from_pitch);

/** Call the KolibriOS kernel. */
static uint32_t kos(uint32_t a, uint32_t b, uint32_t c, uint32_t d,
                    uint32_t si, uint32_t di)
{
    __asm__ volatile("int $0x40" : "+a"(a), "+b"(b)
                     : "c"(c), "d"(d), "S"(si), "D"(di) : "memory", "cc");
    return a;
}

/** Add an event to the queue. The event is lost when the queue is full. */
static nsfb_event_t *push(struct kolibri *k, enum nsfb_event_type_e type)
{
    static nsfb_event_t lost;
    nsfb_event_t *event = &lost;

    if (k->count < QUEUE) {
        event = &k->queue[(k->head + k->count++) % QUEUE];
    }
    memset(event, 0, sizeof *event);
    event->type = type;
    return event;
}

static void push_key(struct kolibri *k, int code, bool down)
{
    push(k, down ? NSFB_EVENT_KEY_DOWN : NSFB_EVENT_KEY_UP)->value.keycode = code;
}

/** Convert a scan code to a libnsfb key code, 0 for a key that writes. */
static int key_code(int scan, int extended)
{
    static const short keypad[] = {
        NSFB_KEY_HOME, NSFB_KEY_UP, NSFB_KEY_PAGEUP, NSFB_KEY_KP_MINUS,
        NSFB_KEY_LEFT, NSFB_KEY_KP5, NSFB_KEY_RIGHT, NSFB_KEY_KP_PLUS,
        NSFB_KEY_END, NSFB_KEY_DOWN, NSFB_KEY_PAGEDOWN, NSFB_KEY_INSERT,
        NSFB_KEY_DELETE
    };

    if (scan >= 0x47 && scan <= 0x53) return keypad[scan - 0x47];
    switch (scan) {
    case 0x01: return NSFB_KEY_ESCAPE;
    case 0x0e: return NSFB_KEY_BACKSPACE;
    case 0x0f: return NSFB_KEY_TAB;
    case 0x1c: return extended ? NSFB_KEY_KP_ENTER : NSFB_KEY_RETURN;
    case 0x1d: return extended ? NSFB_KEY_RCTRL : NSFB_KEY_LCTRL;
    case 0x2a: return extended ? 0 : NSFB_KEY_LSHIFT;
    case 0x35: return extended ? NSFB_KEY_SLASH : 0;
    case 0x36: return NSFB_KEY_RSHIFT;
    case 0x38: return extended ? NSFB_KEY_RALT : NSFB_KEY_LALT;
    case 0x3a: return NSFB_KEY_CAPSLOCK;
    case 0x57: return NSFB_KEY_F11;
    case 0x58: return NSFB_KEY_F12;
    }
    if (scan >= 0x3b && scan <= 0x44) return NSFB_KEY_F1 + scan - 0x3b;
    return 0;
}

/** Ask the system for the present keyboard layout. */
static void read_layout(struct kolibri_keys *keys)
{
    int i;

    for (i = 0; i < 3; i++) kos(26, 2, i + 1, (uint32_t)keys->layout[i], 0, 0);
    keys->language = kos(26, 2, 9, 0, 0, 0);
}

/** Note which of the shift, control and right alt keys are down. */
static void note_held(struct kolibri *k, int scan, bool down)
{
    int bit;

    switch (scan) {
    case 0x2a: bit = k->extended ? 0 : HELD_LSHIFT; break;
    case 0x36: bit = k->extended ? 0 : HELD_RSHIFT; break;
    case 0x1d: bit = k->extended ? HELD_RCTRL : HELD_LCTRL; break;
    case 0x38: bit = k->extended ? HELD_RALT : 0; break;
    default: bit = 0;
    }
    if (down) k->held |= bit;
    else k->held &= ~bit;
}

/** Add the events of a key that writes. */
static void push_text(struct kolibri *k, int scan)
{
    uint32_t text[2];
    int i, count;
    bool shift = (k->held & (HELD_LSHIFT | HELD_RSHIFT)) != 0;
    bool alt = (k->held & HELD_RALT) != 0;

    if (!alt && (k->held & (HELD_LCTRL | HELD_RCTRL))) {
        push_key(k, kolibri_key_shortcut(&k->keys, scan), true);
        return;
    }
    if (kos(66, 3, 0, 0, 0, 0) & CAPS_LOCK) shift = !shift;
    count = kolibri_key_text(&k->keys, scan, shift, alt, text);
    for (i = 0; i < count; i++) push_key(k, NSFB_KEY_CHARACTER | text[i], true);
}

static void read_keys(struct kolibri *k)
{
    uint32_t value;

    read_layout(&k->keys);
    while (((value = kos(2, 0, 0, 0, 0, 0)) & 255) != 1) {
        int scan = value >> 8 & 255;
        int code;

        if (value & 255) continue;
        if (scan == 0xe0) {
            k->extended = 1;
            continue;
        }
        code = key_code(scan & 127, k->extended);
        note_held(k, scan & 127, !(scan & 128));
        if (code != 0) push_key(k, code, !(scan & 128));
        else if (!k->extended && scan < 128 && kolibri_key_writes(scan)) push_text(k, scan);
        k->extended = 0;
    }
    k->held = kos(66, 3, 0, 0, 0, 0) & HELD_ALL;
}

/**
 * Note each change of the mouse buttons. The kernel only knows the present
 * state, so a click made while the program is busy would be lost. This runs in
 * its own thread, which gets mouse events although it has no window.
 */
static void *watch_buttons(void *data)
{
    struct kolibri *k = data;
    uint32_t old = 0, buttons, position, added;

    kos(40, 0x20, 0, 0, 0, 0);
    for (;;) {
        kos(10, 0, 0, 0, 0, 0);
        buttons = kos(37, 2, 0, 0, 0, 0) & 7;
        if (buttons == old) continue;
        old = buttons;
        position = kos(37, 0, 0, 0, 0, 0);
        added = k->added;
        if (added - k->taken == CHANGES) continue;
        if (kos(18, 7, 0, 0, 0, 0) != k->slot) kos(5, 1, 0, 0, 0, 0);
        k->changes[added % CHANGES].position = position;
        k->changes[added % CHANGES].buttons = buttons;
        k->changes[added % CHANGES].active = kos(18, 7, 0, 0, 0, 0) == k->slot;
        __asm__ volatile("" : : : "memory");
        k->added = added + 1;
    }
    return NULL;
}

/** Add an event if the mouse is at a new place of the window. */
static void move_to(struct kolibri *k, int x, int y)
{
    if (x != k->x || y != k->y) {
        nsfb_event_t *event = push(k, NSFB_EVENT_MOVE_ABSOLUTE);
        event->value.vector.x = k->x = x;
        event->value.vector.y = k->y = y;
    }
}

/** Add events for the buttons that changed. */
static void set_buttons(struct kolibri *k, int buttons)
{
    static const int codes[] = {NSFB_KEY_MOUSE_1, NSFB_KEY_MOUSE_3, NSFB_KEY_MOUSE_2};
    int i;

    for (i = 0; i < 3; i++) {
        if ((buttons ^ k->buttons) & 1 << i) push_key(k, codes[i], buttons >> i & 1);
    }
    k->buttons = buttons;
}

/** Add the button changes that watch_buttons noted. */
static void read_changes(struct kolibri *k)
{
    uint8_t info[1024];
    int left, top, width, height, inner_left, inner_top, x, y, buttons;
    uint32_t i;

    if (k->added == k->taken) return;
    kos(9, (uint32_t)info, -1, 0, 0, 0);
    memcpy(&left, info + 34, 4);
    memcpy(&top, info + 38, 4);
    memcpy(&width, info + 42, 4);
    memcpy(&height, info + 46, 4);
    memcpy(&inner_left, info + 54, 4);
    memcpy(&inner_top, info + 58, 4);
    while (k->taken != k->added) {
        i = k->taken % CHANGES;
        x = (int)(k->changes[i].position >> 16) - left;
        y = (int)(k->changes[i].position & 0xffff) - top;
        buttons = k->changes[i].buttons;
        if (!k->changes[i].active || x < 0 || y < 0 || x > width || y > height)
            buttons &= k->buttons;
        if (buttons != k->buttons) {
            move_to(k, x - inner_left, y - inner_top);
            set_buttons(k, buttons);
        }
        __asm__ volatile("" : : : "memory");
        k->taken++;
    }
}

static void read_mouse(struct kolibri *k)
{
    uint32_t position;
    int steps;

    kos(68, 1, 0, 0, 0, 0);
    read_changes(k);
    position = kos(37, 1, 0, 0, 0, 0);
    steps = (int16_t)kos(37, 7, 0, 0, 0, 0);
    move_to(k, (int16_t)(position >> 16), (int16_t)position);
    set_buttons(k, kos(37, 2, 0, 0, 0, 0) & 7);
    for (; steps != 0; steps += steps > 0 ? -1 : 1) {
        int code = steps > 0 ? NSFB_KEY_MOUSE_5 : NSFB_KEY_MOUSE_4;
        push_key(k, code, true);
        push_key(k, code, false);
    }
}

/** Let the kernel copy a part of the picture to the window. */
static void show_by_kernel(nsfb_t *nsfb, int x0, int y0, int x1, int y1)
{
    uint32_t image, skip;

    image = (uint32_t)nsfb->ptr + y0 * nsfb->linelen + x0 * 4;
    skip = nsfb->linelen - (x1 - x0) * 4;
    __asm__ volatile("pushl %%ebp; movl %%eax, %%ebp; movl $65, %%eax; int $0x40; popl %%ebp"
                     : "+a"(skip)
                     : "b"(image), "c"((x1 - x0) << 16 | (y1 - y0)),
                       "d"(x0 << 16 | y0), "S"(32), "D"(0)
                     : "memory", "cc");
}

/**
 * Read about the window of a thread.
 *
 * \param slot  slot of the thread, or -1 for this one
 */
static void read_window(int slot, struct window *w)
{
    uint8_t info[1024];
    uint16_t place;

    w->last = kos(9, (uint32_t)info, slot, 0, 0, 0);
    if (info[50] == 9) {
        w->hidden = true;
        return;
    }
    memcpy(&place, info + 4, 2);
    w->place = place;
    memcpy(&w->x, info + 34, 16);
    memcpy(&w->inner_x, info + 54, 16);
    w->hidden = (info[70] & 6) != 0;
    w->w++;
    w->h++;
}

/** Whether the mouse pointer has been at one place for a moment. Its kernel
 * code runs at any time, so a moving pointer and a copy can disturb each
 * other. */
static bool pointer_rests(struct kolibri *k)
{
    uint32_t place = kos(37, 0, 0, 0, 0, 0);
    uint32_t now = kos(26, 9, 0, 0, 0, 0);

    if (place != k->pointer) {
        k->pointer = place;
        k->since = now;
    }
    return now - k->since >= REST;
}

/**
 * Copy a part of the picture to the screen without the kernel, apart from the
 * places in a list, which the kernel copies.
 *
 * \param own    the window of the browser
 * \param cover  list of places on the screen: left, top, right, bottom
 * \param count  number of places in the list
 * \param pitch  size of a row of the screen
 */
static void show_part(nsfb_t *nsfb, const struct window *own, nsfb_bbox_t part,
                      const nsfb_bbox_t *cover, int count, int pitch)
{
    int left = own->x + own->inner_x, top = own->y + own->inner_y;
    nsfb_bbox_t c, rest;

    if (part.x0 >= part.x1 || part.y0 >= part.y1) return;
    for (; count > 0; cover++, count--) {
        c.x0 = cover->x0 - left > part.x0 ? cover->x0 - left : part.x0;
        c.y0 = cover->y0 - top > part.y0 ? cover->y0 - top : part.y0;
        c.x1 = cover->x1 - left < part.x1 ? cover->x1 - left : part.x1;
        c.y1 = cover->y1 - top < part.y1 ? cover->y1 - top : part.y1;
        if (c.x0 >= c.x1 || c.y0 >= c.y1) continue;
        show_by_kernel(nsfb, c.x0, c.y0, c.x1, c.y1);
        rest = part;
        rest.y1 = c.y0;
        show_part(nsfb, own, rest, cover + 1, count - 1, pitch);
        rest.y1 = part.y1;
        rest.y0 = c.y1;
        show_part(nsfb, own, rest, cover + 1, count - 1, pitch);
        rest = c;
        rest.x0 = part.x0;
        rest.x1 = c.x0;
        show_part(nsfb, own, rest, cover + 1, count - 1, pitch);
        rest.x0 = c.x1;
        rest.x1 = part.x1;
        show_part(nsfb, own, rest, cover + 1, count - 1, pitch);
        return;
    }
    nsfb_screen_rows((top + part.y0) * pitch + (left + part.x0) * 4,
                     nsfb->ptr + part.y0 * nsfb->linelen + part.x0 * 4,
                     part.x1 - part.x0, part.y1 - part.y0, pitch, nsfb->linelen);
}

/**
 * Copy a part of the picture to the screen without the kernel.
 *
 * \return false if this is not possible now
 */
static bool show_directly(nsfb_t *nsfb, nsfb_bbox_t part)
{
    struct kolibri *k = nsfb->surface_priv;
    nsfb_bbox_t cover[COVERS];
    struct window own, other;
    uint32_t screen, place;
    int i, pitch, count = 1;

    if (!pointer_rests(k) || kos(61, 2, 0, 0, 0, 0) != 32) return false;
    screen = kos(61, 1, 0, 0, 0, 0);
    pitch = kos(61, 3, 0, 0, 0, 0);
    if (pitch * (screen & 0xffff) > SCREEN_MEMORY) return false;
    read_window(-1, &own);
    if (own.hidden || own.x < 0 || own.y < 0) return false;
    if (part.x1 > own.inner_w + 1) part.x1 = own.inner_w + 1;
    if (part.y1 > own.inner_h + 1) part.y1 = own.inner_h + 1;
    if (own.x + own.inner_x + part.x1 > (int)(screen >> 16) ||
            own.y + own.inner_y + part.y1 > (int)(screen & 0xffff))
        return false;
    place = k->pointer;
    cover[0].x0 = (int)(place >> 16) - POINTER;
    cover[0].y0 = (int)(place & 0xffff) - POINTER;
    cover[0].x1 = (int)(place >> 16) + POINTER;
    cover[0].y1 = (int)(place & 0xffff) + POINTER;
    for (i = 2; i <= own.last; i++) {
        read_window(i, &other);
        if (other.hidden || other.w <= 1 || other.place <= own.place ||
                other.x >= own.x + own.w || other.y >= own.y + own.h ||
                other.x + other.w <= own.x || other.y + other.h <= own.y)
            continue;
        if (count == COVERS) return false;
        cover[count].x0 = other.x;
        cover[count].y0 = other.y;
        cover[count].x1 = other.x + other.w;
        cover[count++].y1 = other.y + other.h;
    }
    show_part(nsfb, &own, part, cover, count, pitch);
    return kos(37, 0, 0, 0, 0, 0) == place;
}

/** Copy a part of the picture to the window. */
static void show(nsfb_t *nsfb, int x0, int y0, int x1, int y1)
{
    nsfb_bbox_t part;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > nsfb->width) x1 = nsfb->width;
    if (y1 > nsfb->height) y1 = nsfb->height;
    if (x1 <= x0 || y1 <= y0 || nsfb->ptr == NULL) return;
    part.x0 = x0;
    part.y0 = y0;
    part.x1 = x1;
    part.y1 = y1;
    if ((x1 - x0) * (y1 - y0) < SMALL || !show_directly(nsfb, part))
        show_by_kernel(nsfb, x0, y0, x1, y1);
}

/** Read the part of the screen that maximized windows use. */
static void read_work_area(uint32_t *columns, uint32_t *rows)
{
    __asm__ volatile("int $0x40" : "=a"(*columns), "=b"(*rows)
                     : "a"(48), "b"(5) : "memory", "cc");
}

/** Make the picture small enough for its window to fit on the screen. */
static void fit_screen(nsfb_t *nsfb)
{
    uint32_t columns, rows;
    int w, h;

    read_work_area(&columns, &rows);
    w = (int)(columns & 0xffff) - (int)(columns >> 16) - 9;
    h = (int)(rows & 0xffff) - (int)(rows >> 16) - (int)kos(48, 4, 0, 0, 0, 0) - 4;
    if (w > 0 && nsfb->width > w) nsfb->width = w;
    if (h > 0 && nsfb->height > h) nsfb->height = h;
}

static void draw_window(nsfb_t *nsfb)
{
    struct kolibri *k = nsfb->surface_priv;
    uint32_t screen = kos(14, 0, 0, 0, 0, 0);
    uint32_t skin = kos(48, 4, 0, 0, 0, 0);
    uint32_t columns, rows;
    int w = nsfb->width + 9, h = nsfb->height + skin + 4;
    int x = 0, y = 0;

    if (w > (int)(screen >> 16)) w = screen >> 16;
    if (h > (int)(screen & 0xffff)) h = screen & 0xffff;
    if (!k->placed) {
        read_work_area(&columns, &rows);
        x = ((int)(columns >> 16) + (int)(columns & 0xffff) - w) / 2;
        y = ((int)(rows >> 16) + (int)(rows & 0xffff) - h) / 2;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
    }
    kos(12, 1, 0, 0, 0, 0);
    kos(0, x << 16 | w, y << 16 | h, k->full ? BARE_WINDOW_STYLE : ANY_WINDOW_STYLE,
        k->full ? UNMOVABLE : 0, (uint32_t)"NetSurf");
    kos(12, 2, 0, 0, 0, 0);
    if (!k->placed) kos(67, x, y, w, h, 0);
    k->placed = 1;
}

/**
 * Tell the program when the size of the window changed.
 *
 * \return true if it did
 */
static bool check_size(nsfb_t *nsfb)
{
    struct kolibri *k = nsfb->surface_priv;
    uint8_t info[1024];
    int w, h;

    kos(9, (uint32_t)info, -1, 0, 0, 0);
    memcpy(&w, info + 62, 4);
    memcpy(&h, info + 66, 4);
    if (!k->full) {
        w++;
        h++;
    }
    if ((info[70] & 6) == 0 && (w != nsfb->width || h != nsfb->height)) {
        nsfb_event_t *event = push(k, NSFB_EVENT_RESIZE);
        event->value.resize.w = w;
        event->value.resize.h = h;
        return true;
    }
    return false;
}

/**
 * Let the window cover the screen without a frame, or put it back.
 *
 * The kernel does not move a maximized window. It gives it the work area, so
 * that becomes the whole screen for this time.
 *
 * \return 1 if an event with the new size follows, else 0
 */
static int set_full(nsfb_t *nsfb, bool full)
{
    struct kolibri *k = nsfb->surface_priv;
    uint32_t screen = kos(14, 0, 0, 0, 0, 0);
    uint8_t info[1024];

    if (full == k->full) return 0;
    kos(9, (uint32_t)info, -1, 0, 0, 0);
    if (full) {
        memcpy(k->old_box, info + 34, sizeof k->old_box);
        if (info[70] & MAXIMIZED) {
            read_work_area(&k->old_columns, &k->old_rows);
            kos(48, 6, screen >> 16, screen & 0xffff, 0, 0);
            k->area_changed = true;
        } else {
            kos(67, 0, 0, screen >> 16, screen & 0xffff, 0);
        }
    } else if (k->area_changed) {
        kos(48, 6, k->old_columns, k->old_rows, 0, 0);
        k->area_changed = false;
    } else {
        kos(67, k->old_box[0], k->old_box[1], k->old_box[2], k->old_box[3], 0);
    }
    k->full = full;
    draw_window(nsfb);
    return check_size(nsfb);
}

/** Accept the parameters "fullscreen" and "window". */
static int kolibri_parameters(nsfb_t *nsfb, const char *parameters)
{
    if (strcmp(parameters, "fullscreen") == 0) return set_full(nsfb, true);
    if (strcmp(parameters, "window") == 0) return set_full(nsfb, false);
    return -1;
}

static int kolibri_allocate(nsfb_t *nsfb)
{
    uint8_t *pixels = realloc(nsfb->ptr, nsfb->width * nsfb->height * 4);

    if (pixels == NULL) return -1;
    nsfb->ptr = pixels;
    nsfb->linelen = nsfb->width * 4;
    return 0;
}

/** Do nothing for a moment. */
static void *rest(void *data)
{
    kos(5, 10, 0, 0, 0, 0);
    return data;
}

/**
 * Make room for threads below the window. The kernel puts a thread in a new
 * slot above all windows, and the keys then go to it. A thread in a slot that
 * was used before stays below.
 */
static void make_room(void)
{
    pthread_t threads[ROOM];
    int i, count = 0;

    for (i = 0; i < ROOM; i++) {
        if (pthread_create(&threads[count], NULL, rest, NULL) == 0) count++;
    }
    for (i = 0; i < count; i++) pthread_join(threads[i], NULL);
}

static int kolibri_initialise(nsfb_t *nsfb)
{
    struct kolibri *k;
    pthread_t thread;

    nsfb->surface_priv = calloc(1, sizeof(struct kolibri));
    if (nsfb->surface_priv == NULL) return -1;
    fit_screen(nsfb);
    if (kolibri_allocate(nsfb) != 0) return -1;
    memset(nsfb->ptr, 0xf0, nsfb->linelen * nsfb->height);
    kos(40, 0xc0000027, 0, 0, 0, 0);
    kos(66, 1, 1, 0, 0, 0);
    make_room();
    draw_window(nsfb);
    k = nsfb->surface_priv;
    k->slot = kos(51, 2, 0, 0, 0, 0);
    kos(18, 3, k->slot, 0, 0, 0);
    if (pthread_create(&thread, NULL, watch_buttons, k) == 0) pthread_detach(thread);
    return 0;
}

static int kolibri_set_geometry(nsfb_t *nsfb, int width, int height,
                                enum nsfb_format_e format)
{
    if (width > 0) nsfb->width = width;
    if (height > 0) nsfb->height = height;
    if (format != NSFB_FMT_ANY) nsfb->format = NSFB_FMT_XRGB8888;
    select_plotters(nsfb);
    return nsfb->ptr != NULL ? kolibri_allocate(nsfb) : 0;
}

static int kolibri_finalise(nsfb_t *nsfb)
{
    struct kolibri *k = nsfb->surface_priv;

    if (k != NULL && k->area_changed) kos(48, 6, k->old_columns, k->old_rows, 0, 0);
    if (k != NULL) kos(18, 22, 0, k->slot, 0, 0);
    free(nsfb->ptr);
    return 0;
}

static bool kolibri_input(nsfb_t *nsfb, nsfb_event_t *event, int timeout)
{
    struct kolibri *k = nsfb->surface_priv;

    if (k->count == 0) {
        uint32_t kind;

        if (timeout == 0) kind = kos(11, 0, 0, 0, 0, 0);
        else if (timeout < 0) kind = kos(10, 0, 0, 0, 0, 0);
        else kind = kos(23, (timeout + 9) / 10, 0, 0, 0, 0);
        switch (kind) {
        case 1:
            draw_window(nsfb);
            if (!check_size(nsfb))
                show(nsfb, 0, 0, nsfb->width, nsfb->height);
            break;
        case 2:
            read_keys(k);
            break;
        case 3:
            if (kos(17, 0, 0, 0, 0, 0) >> 8 == 1) {
                push(k, NSFB_EVENT_CONTROL)->value.controlcode = NSFB_CONTROL_QUIT;
            }
            break;
        case 6:
            read_mouse(k);
            break;
        }
    }
    if (k->count == 0) {
        event->type = NSFB_EVENT_CONTROL;
        event->value.controlcode = NSFB_CONTROL_TIMEOUT;
        return timeout > 0;
    }
    *event = k->queue[k->head];
    k->head = (k->head + 1) % QUEUE;
    k->count--;
    return true;
}

static int kolibri_update(nsfb_t *nsfb, nsfb_bbox_t *box)
{
    show(nsfb, box->x0, box->y0, box->x1, box->y1);
    return 0;
}

const nsfb_surface_rtns_t kolibri_rtns = {
    .initialise = kolibri_initialise,
    .finalise = kolibri_finalise,
    .input = kolibri_input,
    .update = kolibri_update,
    .geometry = kolibri_set_geometry,
    .parameters = kolibri_parameters,
};

NSFB_SURFACE_DEF(kolibri, NSFB_SURFACE_ABLE, &kolibri_rtns)
