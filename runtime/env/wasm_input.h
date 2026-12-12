#ifndef WASMICC_WASM_INPUT_H
#define WASMICC_WASM_INPUT_H

#include <stdint.h>
#include <wasmicc.h>

#define WASM_EVT_NONE         0
#define WASM_EVT_KEY_DOWN     1
#define WASM_EVT_KEY_UP       2
#define WASM_EVT_POINTER_MOVE 3
#define WASM_EVT_POINTER_DOWN 4
#define WASM_EVT_POINTER_UP   5

#define WASM_KEY_ENTER 13
#define WASM_KEY_ESC   27
#define WASM_KEY_SPACE 32
#define WASM_KEY_LEFT  37
#define WASM_KEY_UP    38
#define WASM_KEY_RIGHT 39
#define WASM_KEY_DOWN  40
#define WASM_KEY_0     48
#define WASM_KEY_1     49
#define WASM_KEY_2     50
#define WASM_KEY_3     51
#define WASM_KEY_4     52
#define WASM_KEY_5     53
#define WASM_KEY_6     54
#define WASM_KEY_7     55
#define WASM_KEY_8     56
#define WASM_KEY_9     57
#define WASM_KEY_A     65
#define WASM_KEY_B     66
#define WASM_KEY_C     67
#define WASM_KEY_D     68
#define WASM_KEY_E     69
#define WASM_KEY_F     70
#define WASM_KEY_G     71
#define WASM_KEY_H     72
#define WASM_KEY_I     73
#define WASM_KEY_J     74
#define WASM_KEY_K     75
#define WASM_KEY_L     76
#define WASM_KEY_M     77
#define WASM_KEY_N     78
#define WASM_KEY_O     79
#define WASM_KEY_P     80
#define WASM_KEY_Q     81
#define WASM_KEY_R     82
#define WASM_KEY_S     83
#define WASM_KEY_T     84
#define WASM_KEY_U     85
#define WASM_KEY_V     86
#define WASM_KEY_W     87
#define WASM_KEY_X     88
#define WASM_KEY_Y     89
#define WASM_KEY_Z     90

#define WASM_MOUSE_LEFT   1
#define WASM_MOUSE_RIGHT  2
#define WASM_MOUSE_MIDDLE 4

#define WASM_GP_A 1
#define WASM_GP_B 2
#define WASM_GP_X 4
#define WASM_GP_Y 8

#define WASM_GP_AXIS_LX 0
#define WASM_GP_AXIS_LY 1
#define WASM_GP_AXIS_RX 2
#define WASM_GP_AXIS_RY 3

typedef struct wasm_input_event {
    int32_t type;
    int32_t code;
    int32_t value;
    int32_t reserved;
} wasm_input_event;

WASMICC_IMPORT("wasmicc_input", "input_key_down")
int input_key_down(int code);

WASMICC_IMPORT("wasmicc_input", "input_key_pressed")
int input_key_pressed(int code);

WASMICC_IMPORT("wasmicc_input", "input_pointer_x")
int input_pointer_x(void);

WASMICC_IMPORT("wasmicc_input", "input_pointer_y")
int input_pointer_y(void);

WASMICC_IMPORT("wasmicc_input", "input_pointer_buttons")
int input_pointer_buttons(void);

WASMICC_IMPORT("wasmicc_input", "input_gamepad_buttons")
int input_gamepad_buttons(int pad);

WASMICC_IMPORT("wasmicc_input", "input_gamepad_axis")
float input_gamepad_axis(int pad, int axis);

WASMICC_IMPORT("wasmicc_input", "input_poll_events")
int input_poll_events(wasm_input_event *out_events, int max_events);

#endif /* WASMICC_WASM_INPUT_H */
