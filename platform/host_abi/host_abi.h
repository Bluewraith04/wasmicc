#ifndef WASMICC_HOST_ABI_H
#define WASMICC_HOST_ABI_H

#include <stdint.h>

#define WASMICC_HOST_ABI_VERSION 1

#define WASMICC_EVT_NONE         0
#define WASMICC_EVT_KEY_DOWN     1
#define WASMICC_EVT_KEY_UP       2
#define WASMICC_EVT_POINTER_MOVE 3
#define WASMICC_EVT_POINTER_DOWN 4
#define WASMICC_EVT_POINTER_UP   5

typedef struct wasmicc_input_event {
    int32_t type;
    int32_t code;
    int32_t value;
    int32_t reserved;
} wasmicc_input_event;

#define WASMICC_AUDIO_DEFAULT_RATE 44100
#define WASMICC_AUDIO_FMT_F32      1

#endif /* WASMICC_HOST_ABI_H */
