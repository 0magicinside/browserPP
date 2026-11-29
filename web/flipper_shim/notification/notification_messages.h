#pragma once
#include <stdbool.h>
#include <stdint.h>

#define RECORD_NOTIFICATION "notification"

typedef enum {
    NotificationMessageTypeLedRed = 1,
    NotificationMessageTypeLedGreen,
    NotificationMessageTypeLedBlue,
    NotificationMessageTypeLedBlinkStart,
    NotificationMessageTypeLedBlinkStop,
    NotificationMessageTypeDisplayBacklightOn,
    NotificationMessageTypeVibroOn,
    NotificationMessageTypeVibroOff,
    NotificationMessageTypeSoundOn,
    NotificationMessageTypeSoundOff,
    NotificationMessageTypeDelay,
} NotificationMessageType;

typedef struct {
    NotificationMessageType type;
    uint32_t value;
    float freq;
} NotificationMessage;

typedef const NotificationMessage* NotificationSequence[];

typedef struct NotificationApp NotificationApp;

extern const NotificationMessage message_note_c5;
extern const NotificationMessage message_vibro_on;
extern const NotificationMessage message_vibro_off;
extern const NotificationMessage message_red_255;
extern const NotificationMessage message_green_255;
extern const NotificationMessage message_blue_255;
extern const NotificationMessage message_blink_start_10;
extern const NotificationMessage message_blink_stop;
extern const NotificationMessage message_delay_25;
extern const NotificationMessage message_sound_off;

extern const NotificationSequence sequence_success;
extern const NotificationSequence sequence_semi_success;
extern const NotificationSequence sequence_error;
extern const NotificationSequence sequence_blink_cyan_10;
extern const NotificationSequence sequence_blink_magenta_10;
extern const NotificationSequence sequence_blink_stop;
extern const NotificationSequence sequence_display_backlight_on;
extern const NotificationSequence sequence_single_vibro;
extern const NotificationSequence sequence_double_vibro;
extern const NotificationSequence sequence_reset_rgb;
extern const NotificationSequence sequence_set_green_255;

void notification_message(NotificationApp* app, const NotificationSequence* sequence);
void notification_message_block(NotificationApp* app, const NotificationSequence* sequence);

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t blink_mode; /* 0=solid/off, 1=cyan, 2=magenta */
    uint8_t backlight;
    uint32_t vibro_until_ms;
} PpNotificationState;

const PpNotificationState* pp_notification_get_state(void);
