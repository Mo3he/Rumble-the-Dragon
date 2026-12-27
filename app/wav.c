#include "wav.h"

#include <stdlib.h>
#include <string.h>

static const int index_table[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};
static const int step_table[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,
    25,    28,    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,
    88,    97,    107,   118,   130,   143,   157,   173,   190,   209,   230,   253,   279,
    307,   337,   371,   408,   449,   494,   544,   598,   658,   724,   796,   876,   963,
    1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,  2272,  2499,  2749,  3024,  3327,
    3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,  9493,  10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};

static unsigned u16(const uint8_t* p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t u32(const uint8_t* p) { return u16(p) | (uint32_t)u16(p + 2) << 16; }

static int16_t next(int code, int* value, int* index) {
    int step = step_table[*index];
    int diff = step >> 3;
    if (code & 1) diff += step >> 2;
    if (code & 2) diff += step >> 1;
    if (code & 4) diff += step;
    *value += code & 8 ? -diff : diff;
    if (*value > 32767) *value = 32767;
    if (*value < -32768) *value = -32768;
    *index += index_table[code];
    if (*index < 0) *index = 0;
    if (*index > 88) *index = 88;
    return (int16_t)*value;
}

int16_t* Wav_Decode(const uint8_t* d, size_t size, size_t* samples, int* rate) {
    if (size < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) return NULL;
    size_t block = 0, limit = 0;
    *rate = 0;
    for (size_t at = 12; at + 8 <= size;) {
        size_t len = u32(d + at + 4);
        const uint8_t* body = d + at + 8;
        if (len > size - at - 8) len = size - at - 8;
        if (!memcmp(d + at, "fmt ", 4) && len >= 16) {
            if (u16(body) != 0x11 || u16(body + 2) != 1 || u16(body + 14) != 4) return NULL;
            *rate = (int)u32(body + 4);
            block = u16(body + 12);
        } else if (!memcmp(d + at, "fact", 4) && len >= 4) {
            limit = u32(body);
        } else if (!memcmp(d + at, "data", 4)) {
            if (block <= 4 || *rate <= 0) return NULL;
            size_t room = (len / block + 1) * ((block - 4) * 2 + 1), n = 0;
            int16_t* out = malloc(room * sizeof(int16_t));
            if (!out) return NULL;
            for (size_t b = 0; b + 4 < len; b += block) {
                size_t end = b + block < len ? b + block : len;
                int value = (int16_t)u16(body + b), index = body[b + 2];
                if (index > 88) index = 88;
                out[n++] = (int16_t)value;
                for (size_t i = b + 4; i < end; i++) {
                    out[n++] = next(body[i] & 15, &value, &index);
                    out[n++] = next(body[i] >> 4, &value, &index);
                }
            }
            *samples = limit && limit < n ? limit : n;
            return out;
        }
        at += 8 + len + (len & 1);
    }
    return NULL;
}
