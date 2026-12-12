#ifndef WASMICC_WASM_AUDIO_H
#define WASMICC_WASM_AUDIO_H

#include <stdint.h>
#include <wasmicc.h>

#define WASM_AUDIO_SAMPLE_RATE     44100
#define WASM_AUDIO_FORMAT_F32      1
#define WASM_AUDIO_CHANNELS_MONO   1
#define WASM_AUDIO_CHANNELS_STEREO 2

WASMICC_IMPORT("wasmicc_audio", "audio_init")
int audio_init(int sample_rate, int channels, int buffer_frames);

WASMICC_IMPORT("wasmicc_audio", "audio_submit_pcm")
int audio_submit_pcm(const float *pcm, int frames);

WASMICC_IMPORT("wasmicc_audio", "audio_sample_rate")
int audio_sample_rate(void);

WASMICC_IMPORT("wasmicc_audio", "audio_queued_frames")
int audio_queued_frames(void);

#endif /* WASMICC_WASM_AUDIO_H */
