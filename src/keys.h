#pragma once
#include <glib.h>
#include <stdint.h>
#include <stdbool.h>
#include "key_codes.h"

enum { KEY_BUFFER_SIZE = 128, SEND_TEXT_TO_CHILD = -1 };
typedef enum { SHIFT=1, ALT=2, CTRL=4, SUPER=8, HYPER=16, META=32, CAPS_LOCK=64, NUM_LOCK=128 } ModifierMasks;
typedef enum { PRESS, REPEAT, RELEASE } KeyAction;
typedef struct {
    uint32_t key, shifted_key, alternate_key;
    const char *text;
    KeyAction action;
    unsigned mods;
} KeyInput;

int encode_key_event(const KeyInput *e, bool cursor_mode, unsigned flags, char *output);
