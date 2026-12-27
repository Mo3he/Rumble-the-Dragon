/* Reads mono IMA ADPCM WAV files, a quarter of the size of plain samples. */
#ifndef WAV_H
#define WAV_H

#include <stddef.h>
#include <stdint.h>

/* Returns malloc()ed samples, or NULL when the file is not such a WAV. */
int16_t* Wav_Decode(const uint8_t* data, size_t size, size_t* samples, int* rate);

#endif
