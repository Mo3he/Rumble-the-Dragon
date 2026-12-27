#include "../app/wav.h"
#include <stdio.h>
#include <stdlib.h>
/* Decodes argv[1] to raw samples on stdout; truncated input must not crash. */
int main(int c, char** v) {
    if (c < 2) return 2;
    FILE* f = fopen(v[1], "rb"); if (!f) return 2;
    static uint8_t d[4 << 20]; size_t n = fread(d, 1, sizeof(d), f), s; int r;
    for (size_t k = 0; k < 300; k += 7) free(Wav_Decode(d, k, &s, &r));
    int16_t* p = Wav_Decode(d, n, &s, &r);
    if (!p || r != 32000) return 1;
    fwrite(p, 2, s, stdout); free(p); return 0;
}
