/* Runs the ROM's code in the interpreter from every captured entry of functest.py: which instructions those captures contain
 * (tools/coverage.py), and whether the interpreter itself does what the console did.
 * usage: prog <rom> <out.map> <address of a routine>.cap ...     prints routines whose memory at exit differs from the capture */
#include "objects/emu.h"
#include <stdio.h>
#include <stdlib.h>
u8 rom[0x100000], wram[0x20000];
static u8 in[12 + 0x20000], out[12 + 0x20000];

int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb");
    if (!f || fread(rom, 1, sizeof rom, f) != sizeof rom) return 2;
    fclose(f);
    int routines = 0, samples = 0, same = 0;
    for (int i = 3; i < argc; i++) {
        const char *name = strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i];
        u32 address = strtoul(name, NULL, 16);
        if (!(f = fopen(argv[i], "rb"))) return 2;
        int n = 0, bad = 0, failed = 0;
        for (; fread(in, 1, sizeof in, f) == sizeof in && fread(out, 1, sizeof out, f) == sizeof out; n++) {
            u16 r[5]; memcpy(r, in, 10);
            E = (ECpu){ r[0], r[1], r[2], r[3], r[4], 0, address >> 16, in[10], in[11] };
            memcpy(emem, in + 12, 0x20000);
            if (emu_until_return(address, 3000000)) { failed++; continue; }
            int d = 0;
            for (int a = 0; a < 0x20000; a++) d += emem[a] != out[12 + a] && !(a >= 0x1D00 && a < 0x2000);
            bad += d != 0;
        }
        fclose(f);
        routines += n != 0; samples += n; same += n - bad - failed;
        if (bad || failed) printf("%06X: %d samples, %d end differently, %d do not return\n", address, n, bad, failed);
    }
    f = fopen(argv[2], "wb"); fwrite(emu_seen, 1, sizeof emu_seen, f); fclose(f);
    printf("%d routines, %d captured calls, %d end the same in the interpreter\n", routines, samples, same);
    return 0;
}
