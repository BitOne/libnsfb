/* Fill on a 16bpp RAM surface with an odd width (line length not a
 * multiple of four bytes).  Public libnsfb API only.
 *
 * A rectangle with even x0 and even width takes the 32-bit path of the
 * 16bpp fill, which steps to the next row in units of four bytes.
 */

#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "libnsfb.h"
#include "libnsfb_plot.h"

#define WIDTH 67
#define HEIGHT 8

int main(int argc, char **argv)
{
    const char *fename;
    enum nsfb_type_e fetype;
    nsfb_t *nsfb;
    nsfb_bbox_t box;
    uint8_t *ptr;
    int linelen, x, y;
    int wrong = 0;

    if (argc < 2) {
        fename="ram";
    } else {
        fename = argv[1];
    }

    fetype = nsfb_type_from_name(fename);
    if (fetype == NSFB_SURFACE_NONE) {
        fprintf(stderr, "Unable to convert \"%s\" to nsfb surface type\n", fename);
        return 1;
    }

    if (fetype != NSFB_SURFACE_RAM) {
        fprintf(stderr, "Test only valid for RAM surface\n");
	return 1;
    }

    nsfb = nsfb_new(fetype);
    if (nsfb == NULL) {
        fprintf(stderr, "Unable to allocate \"%s\" nsfb surface\n", fename);
        return 2;
    }

    nsfb_set_geometry(nsfb, WIDTH, HEIGHT, NSFB_FMT_RGB565);
    if (nsfb_init(nsfb) == -1) {
        fprintf(stderr, "Unable to initialise nsfb surface\n");
        nsfb_free(nsfb);
        return 4;
    }

    nsfb_get_buffer(nsfb, &ptr, &linelen);

    box.x0 = 0; box.y0 = 0; box.x1 = WIDTH; box.y1 = HEIGHT;
    nsfb_claim(nsfb, &box);

    memset(ptr, 0, linelen * HEIGHT);

    box.x0 = 2; box.y0 = 1; box.x1 = 10; box.y1 = 7;
    nsfb_plot_rectangle_fill(nsfb, &box, 0xffffffff);

    box.x0 = 0; box.y0 = 0; box.x1 = WIDTH; box.y1 = HEIGHT;
    nsfb_update(nsfb, &box);

    for (y = 0; y < HEIGHT; y++) {
        for (x = 0; x < 14; x++) {
            uint16_t p;
            bool inside = (x >= 2) && (x < 10) && (y >= 1) && (y < 7);
            memcpy(&p, ptr + y * linelen + x * 2, 2);
            if ((p != 0) != inside)
                wrong++;
        }
    }

    if (wrong != 0) {
        for (y = 0; y < HEIGHT; y++) {
            for (x = 0; x < 14; x++) {
                uint16_t p;
                memcpy(&p, ptr + y * linelen + x * 2, 2);
                putchar(p ? '#' : '.');
            }
            putchar('\n');
        }
        printf("%d pixels wrong\n", wrong);
    }

    nsfb_free(nsfb);
    return wrong != 0;
}
