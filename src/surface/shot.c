/*
 * This file is part of libnsfb, http://www.netsurf-browser.org/
 * Licenced under the MIT License,
 *                http://www.opensource.org/licenses/mit-license.php
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "libnsfb.h"
#include "libnsfb_plot.h"
#include "libnsfb_event.h"

#include "nsfb.h"
#include "surface.h"
#include "plot.h"

static struct timespec started;

/** Milliseconds since the surface was made. */
static long elapsed(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - started.tv_sec) * 1000 +
        (now.tv_nsec - started.tv_nsec) / 1000000;
}

/** Write the picture to the PPM file named in NSFB_SHOT. */
static void save(nsfb_t *nsfb)
{
    const char *name = getenv("NSFB_SHOT");
    FILE *out = name != NULL ? fopen(name, "wb") : NULL;
    int x, y;

    if (out == NULL) return;
    fprintf(out, "P6 %d %d 255\n", nsfb->width, nsfb->height);
    for (y = 0; y < nsfb->height; y++) {
        const uint8_t *p = nsfb->ptr + y * nsfb->linelen;
        for (x = 0; x < nsfb->width; x++, p += 4) {
            fputc(p[2], out);
            fputc(p[1], out);
            fputc(p[0], out);
        }
    }
    fclose(out);
}

/** Compare pictures of a test page when NSFB_MARK is set. The page shows them
    800 by 600 below the toolbar and numbers them with the colour of a box at
    their right. Each odd picture is compared with the one before. */
static void compare(nsfb_t *nsfb)
{
    enum { WIDTH = 800, HEIGHT = 600, TOP = 30 };
    static uint8_t *before;
    static uint32_t last;
    const uint8_t *mark = nsfb->ptr + (TOP + 10) * nsfb->linelen + 810 * 4;
    uint32_t number = mark[2] << 16 | mark[1] << 8 | mark[0];
    long different = 0;
    int most = 0, x, y;

    if (getenv("NSFB_MARK") == NULL || nsfb->width < WIDTH + 20 ||
            nsfb->height < TOP + HEIGHT || number >> 20 != 1 ||
            number == last) return;
    last = number;
    if (before == NULL) before = calloc(WIDTH * HEIGHT, 4);
    if (before == NULL) return;
    for (y = 0; y < HEIGHT; y++) {
        const uint8_t *p = nsfb->ptr + (TOP + y) * nsfb->linelen;
        uint8_t *q = before + y * WIDTH * 4;
        for (x = 0; (number & 1) != 0 && x < WIDTH; x++) {
            int i, worst = 0;
            for (i = 0; i < 3; i++) {
                int d = abs(p[x * 4 + i] - q[x * 4 + i]);
                if (d > worst) worst = d;
            }
            if (worst > 0) different++;
            if (worst > most) most = worst;
        }
        memcpy(q, p, WIDTH * 4);
    }
    if (number & 1)
        fprintf(stderr, "CMP %u %ld %d\n", (unsigned)(number & 0xfffff) / 2,
                different, most);
}

static int shot_allocate(nsfb_t *nsfb)
{
    uint8_t *pixels = realloc(nsfb->ptr, nsfb->width * nsfb->height * 4);

    if (pixels == NULL) return -1;
    nsfb->ptr = pixels;
    nsfb->linelen = nsfb->width * 4;
    return 0;
}

static int shot_initialise(nsfb_t *nsfb)
{
    clock_gettime(CLOCK_MONOTONIC, &started);
    return shot_allocate(nsfb);
}

static int shot_set_geometry(nsfb_t *nsfb, int width, int height,
                             enum nsfb_format_e format)
{
    (void)format;
    if (width > 0) nsfb->width = width;
    if (height > 0) nsfb->height = height;
    nsfb->format = NSFB_FMT_XRGB8888;
    select_plotters(nsfb);
    return nsfb->ptr != NULL ? shot_allocate(nsfb) : 0;
}

static int shot_finalise(nsfb_t *nsfb)
{
    free(nsfb->ptr);
    return 0;
}

/** Send the events of the file NSFB_SCRIPT, one per line: "MS key CODE",
    "MS click X Y" or "MS wheel STEPS". */
static bool scripted(nsfb_event_t *event)
{
    static FILE *script;
    static long at = -1;
    static char kind[16];
    static int a, b, step;

    if (script == NULL) {
        if (getenv("NSFB_SCRIPT") == NULL) return false;
        script = fopen(getenv("NSFB_SCRIPT"), "r");
        if (script == NULL) return false;
    }
    if (at < 0) {
        char line[128];
        if (fgets(line, sizeof line, script) == NULL) return false;
        a = b = step = 0;
        sscanf(line, "%ld %15s %d %d", &at, kind, &a, &b);
    }
    if (elapsed() < at) return false;
    if (strcmp(kind, "click") == 0 && step == 0) {
        event->type = NSFB_EVENT_MOVE_ABSOLUTE;
        event->value.vector.x = a;
        event->value.vector.y = b;
        event->value.vector.z = 0;
        step = 1;
        return true;
    }
    if (step < 2) {
        event->type = NSFB_EVENT_KEY_DOWN;
        step = 2;
    } else {
        event->type = NSFB_EVENT_KEY_UP;
        at = -1;
    }
    event->value.keycode = strcmp(kind, "click") == 0 ? NSFB_KEY_MOUSE_1 :
        strcmp(kind, "wheel") == 0 ? (a > 0 ? NSFB_KEY_MOUSE_5 : NSFB_KEY_MOUSE_4) : a;
    return true;
}

static bool shot_input(nsfb_t *nsfb, nsfb_event_t *event, int timeout)
{
    const char *limit = getenv("NSFB_SHOT_AFTER");
    struct timespec wait;

    compare(nsfb);
    if (scripted(event)) return true;
    event->type = NSFB_EVENT_CONTROL;
    if (elapsed() >= (limit != NULL ? atol(limit) : 5000)) {
        save(nsfb);
        event->value.controlcode = NSFB_CONTROL_QUIT;
        return true;
    }
    if (timeout < 0 || timeout > 20) timeout = 20;
    wait.tv_sec = 0;
    wait.tv_nsec = timeout * 1000000L;
    nanosleep(&wait, NULL);
    event->value.controlcode = NSFB_CONTROL_TIMEOUT;
    return true;
}

const nsfb_surface_rtns_t shot_rtns = {
    .initialise = shot_initialise,
    .finalise = shot_finalise,
    .input = shot_input,
    .geometry = shot_set_geometry,
};

NSFB_SURFACE_DEF(shot, NSFB_SURFACE_LINUX, &shot_rtns)
