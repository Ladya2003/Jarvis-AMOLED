/* Host preview of the firmware's own renderer: this is ui/reactor.c itself, compiled for the PC.
   It bakes, draws one frame with every zone at full brightness and writes it as a PPM.
   Build (from the project root):
     python -m ziglang cc -O2 -o tools/preview/host/host.exe tools/preview/host.c -lm
     tools/preview/host/host.exe tools/preview/host/firmware.ppm                                  */
#include "../../ui/reactor.c"
#include <stdio.h>

int main(int argc, char **argv)
{
    (void)argc;
    reactor_bake();
    size_t n = (size_t)SCR * SCR;
    uint16_t *buf = malloc(n * 2);
    reactor_t r;
    memset(&r, 0, sizeof r);
    for (int z = 0; z < RZ_ZONES; z++) r.level[z] = 1;
    reactor_draw(&r, buf, SCR, SCR);
    FILE *f = fopen(argv[1], "wb");
    if (!f) return 1;
    fprintf(f, "P6\n%d %d\n255\n", SCR, SCR);
    for (size_t i = 0; i < n; i++) {
        uint8_t px[3] = {(uint8_t)(((buf[i] >> 11) & 31) * 255 / 31), (uint8_t)(((buf[i] >> 5) & 63) * 255 / 63),
                         (uint8_t)((buf[i] & 31) * 255 / 31)};
        fwrite(px, 1, 3, f);
    }
    fclose(f);
    return 0;
}
