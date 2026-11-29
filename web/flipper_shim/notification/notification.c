#include <furi.h>
#include <notification/notification_messages.h>
#include <stddef.h>

struct NotificationApp {
    PpNotificationState state;
};

const NotificationMessage message_note_c5 = {
    .type = NotificationMessageTypeSoundOn,
    .freq = 523.25f,
};
const NotificationMessage message_note_e5 = {
    .type = NotificationMessageTypeSoundOn,
    .freq = 659.25f,
};
const NotificationMessage message_note_g5 = {
    .type = NotificationMessageTypeSoundOn,
    .freq = 783.99f,
};
const NotificationMessage message_note_c6 = {
    .type = NotificationMessageTypeSoundOn,
    .freq = 1046.50f,
};
const NotificationMessage message_note_e4 = {
    .type = NotificationMessageTypeSoundOn,
    .freq = 329.63f,
};
const NotificationMessage message_sound_off = {
    .type = NotificationMessageTypeSoundOff,
};
const NotificationMessage message_vibro_on = {
    .type = NotificationMessageTypeVibroOn,
};
const NotificationMessage message_vibro_off = {
    .type = NotificationMessageTypeVibroOff,
};
const NotificationMessage message_red_255 = {
    .type = NotificationMessageTypeLedRed,
    .value = 255,
};
const NotificationMessage message_red_0 = {
    .type = NotificationMessageTypeLedRed,
    .value = 0,
};
const NotificationMessage message_green_255 = {
    .type = NotificationMessageTypeLedGreen,
    .value = 255,
};
const NotificationMessage message_green_0 = {
    .type = NotificationMessageTypeLedGreen,
    .value = 0,
};
const NotificationMessage message_blue_255 = {
    .type = NotificationMessageTypeLedBlue,
    .value = 255,
};
const NotificationMessage message_blue_0 = {
    .type = NotificationMessageTypeLedBlue,
    .value = 0,
};
const NotificationMessage message_blink_start_10 = {
    .type = NotificationMessageTypeLedBlinkStart,
    .value = 1,
};
const NotificationMessage message_blink_stop = {
    .type = NotificationMessageTypeLedBlinkStop,
};
const NotificationMessage message_display_backlight_on = {
    .type = NotificationMessageTypeDisplayBacklightOn,
};
const NotificationMessage message_delay_25 = {
    .type = NotificationMessageTypeDelay,
    .value = 25,
};

const NotificationSequence sequence_success = {
    &message_green_255,
    &message_red_0,
    &message_blue_0,
    &message_note_c6,
    &message_vibro_on,
    &message_delay_25,
    &message_vibro_off,
    &message_sound_off,
    NULL,
};

const NotificationSequence sequence_semi_success = {
    &message_green_255,
    &message_blue_255,
    &message_red_0,
    &message_note_g5,
    &message_vibro_on,
    &message_delay_25,
    &message_vibro_off,
    &message_sound_off,
    NULL,
};

const NotificationSequence sequence_error = {
    &message_red_255,
    &message_green_0,
    &message_blue_0,
    &message_note_e4,
    &message_vibro_on,
    &message_delay_25,
    &message_vibro_off,
    &message_sound_off,
    NULL,
};

const NotificationSequence sequence_blink_cyan_10 = {
    &message_red_0,
    &message_green_255,
    &message_blue_255,
    &message_blink_start_10,
    NULL,
};

const NotificationSequence sequence_blink_magenta_10 = {
    &message_red_255,
    &message_green_0,
    &message_blue_255,
    &message_blink_start_10,
    NULL,
};

const NotificationSequence sequence_blink_stop = {
    &message_red_0,
    &message_green_0,
    &message_blue_0,
    &message_blink_stop,
    NULL,
};

const NotificationSequence sequence_display_backlight_on = {
    &message_display_backlight_on,
    NULL,
};

const NotificationSequence sequence_single_vibro = {
    &message_vibro_on,
    &message_delay_25,
    &message_vibro_off,
    NULL,
};

const NotificationSequence sequence_double_vibro = {
    &message_vibro_on,
    &message_delay_25,
    &message_delay_25,
    &message_vibro_off,
    NULL,
};

const NotificationSequence sequence_reset_rgb = {
    &message_red_0,
    &message_green_0,
    &message_blue_0,
    &message_blink_stop,
    NULL,
};

const NotificationSequence sequence_set_green_255 = {
    &message_red_0,
    &message_green_255,
    &message_blue_0,
    NULL,
};

static NotificationApp g_notif_singleton = {
    .state = {.r = 0, .g = 0, .b = 0, .blink_mode = 0, .backlight = 1, .vibro_until_ms = 0},
};

__attribute__((weak)) void pp_host_notify_tone(float freq_hz, uint32_t dur_ms) {
    (void)freq_hz;
    (void)dur_ms;
}

void* pp_notification_get_record(void) {
    return &g_notif_singleton;
}

void notification_message(NotificationApp* app, const NotificationSequence* sequence) {
    if(!sequence) return;
    if(!app) app = &g_notif_singleton;
    const NotificationMessage* const* msgs = (const NotificationMessage* const*)sequence;
    float tone_freq = 0.0f;
    uint32_t vibro_ms = 0;

    for(size_t i = 0; msgs[i] != NULL && i < 32; i++) {
        const NotificationMessage* m = msgs[i];
        switch(m->type) {
        case NotificationMessageTypeLedRed:
            app->state.r = (uint8_t)m->value;
            break;
        case NotificationMessageTypeLedGreen:
            app->state.g = (uint8_t)m->value;
            break;
        case NotificationMessageTypeLedBlue:
            app->state.b = (uint8_t)m->value;
            break;
        case NotificationMessageTypeLedBlinkStart:
            if(app->state.r > 0 && app->state.b > 0 && app->state.g == 0)
                app->state.blink_mode = 2; /* magenta */
            else
                app->state.blink_mode = 1; /* cyan / active */
            break;
        case NotificationMessageTypeLedBlinkStop:
            app->state.blink_mode = 0;
            break;
        case NotificationMessageTypeDisplayBacklightOn:
            app->state.backlight = 1;
            break;
        case NotificationMessageTypeVibroOn:
            vibro_ms += 60;
            break;
        case NotificationMessageTypeDelay:
            if(vibro_ms > 0) vibro_ms += m->value;
            break;
        case NotificationMessageTypeVibroOff:
            break;
        case NotificationMessageTypeSoundOn:
            tone_freq = m->freq;
            break;
        case NotificationMessageTypeSoundOff:
            break;
        }
    }
    if(vibro_ms > 0) {
        app->state.vibro_until_ms = furi_get_tick() + vibro_ms;
    }
    if(tone_freq > 0.0f) {
        pp_host_notify_tone(tone_freq, 90);
    }
}

void notification_message_block(NotificationApp* app, const NotificationSequence* sequence) {
    notification_message(app, sequence);
}

const PpNotificationState* pp_notification_get_state(void) {
    return &g_notif_singleton.state;
}
