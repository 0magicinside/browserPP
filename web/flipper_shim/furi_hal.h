#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <furi_hal_cortex.h>
#include <furi_hal_spi.h>

typedef struct {
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    uint8_t day;
    uint8_t month;
    uint16_t year;
    uint8_t weekday;
} DateTime;

typedef struct GpioPin {
    uint32_t id;
} GpioPin;

extern const GpioPin gpio_speaker;
extern const GpioPin gpio_cc1101_g0;

typedef enum {
    FuriHalSubGhzPathIsolate = 0,
    FuriHalSubGhzPath433 = 1,
    FuriHalSubGhzPath315 = 2,
    FuriHalSubGhzPath868 = 3,
} FuriHalSubGhzPath;

bool furi_hal_gpio_read(const GpioPin* pin);
void furi_hal_gpio_write(const GpioPin* pin, bool state);

void furi_hal_rtc_get_datetime(DateTime* datetime);

bool furi_hal_power_is_otg_enabled(void);
void furi_hal_power_enable_otg(void);
void furi_hal_power_disable_otg(void);
void furi_hal_power_suppress_charge_enter(void);
void furi_hal_power_suppress_charge_exit(void);

bool furi_hal_speaker_acquire(uint32_t timeout);
void furi_hal_speaker_release(void);
bool furi_hal_speaker_is_mine(void);
void furi_hal_speaker_start(float frequency, float volume);
void furi_hal_speaker_stop(void);

void furi_hal_subghz_reset(void);
void furi_hal_subghz_idle(void);
void furi_hal_subghz_sleep(void);
void furi_hal_subghz_set_path(FuriHalSubGhzPath path);
bool furi_hal_subghz_is_frequency_valid(uint32_t value);
float furi_hal_subghz_get_rssi(void);
void furi_hal_subghz_set_frequency_and_path(uint32_t value);
uint32_t furi_hal_subghz_set_frequency(uint32_t value);

void pp_vrf_set_hw_rssi(float rssi_dbm, bool active);
bool pp_vrf_get_hw_rssi(float* out_dbm);
