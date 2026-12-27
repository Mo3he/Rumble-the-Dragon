/* Plays the app's own clips on the device's speaker through PipeWire. */
#ifndef AUDIO_H
#define AUDIO_H

int    Audio_Init(void);
void   Audio_Cleanup(void);
/* Plays a WAV file (IMA ADPCM, mono), stopping any clip that is playing.
 * volume is 0 to 100. Returns the length in seconds, 0 on failure. */
double Audio_Play(const char* path, int volume);
void   Audio_Stop(void);
/* The speaker in use, or why there is none. Valid until the next call. */
const char* Audio_Status(int* ok);

#endif
