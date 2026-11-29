#pragma once
#include <furi_hal.h>
#include <lib/subghz/types.h>
#include <lib/toolbox/level_duration.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SUBGHZ_DEVICE_CC1101_INT_NAME "cc1101_int"
#define SUBGHZ_DEVICE_CC1101_EXT_NAME "cc1101_ext"

typedef void (*SubGhzDeviceAsyncRxCallback)(bool level, uint32_t duration, void* context);
typedef LevelDuration (*SubGhzDeviceAsyncTxCallback)(void* context);

typedef struct {
    void (*set_async_mirror_pin)(const GpioPin* pin);
} SubGhzDeviceInterconnect;

typedef struct SubGhzDevice {
    const char* name;
    const SubGhzDeviceInterconnect* interconnect;
    bool is_ext;
} SubGhzDevice;

void subghz_devices_init(void);
void subghz_devices_deinit(void);
const SubGhzDevice* subghz_devices_get_by_name(const char* device_name);
const char* subghz_devices_get_name(const SubGhzDevice* device);

bool subghz_devices_begin(const SubGhzDevice* device);
void subghz_devices_end(const SubGhzDevice* device);
bool subghz_devices_is_connect(const SubGhzDevice* device);
void subghz_devices_reset(const SubGhzDevice* device);
void subghz_devices_sleep(const SubGhzDevice* device);
void subghz_devices_idle(const SubGhzDevice* device);

void subghz_devices_load_preset(
    const SubGhzDevice* device,
    FuriHalSubGhzPreset preset,
    uint8_t* preset_data);
uint32_t subghz_devices_set_frequency(const SubGhzDevice* device, uint32_t value);
bool subghz_devices_is_frequency_valid(const SubGhzDevice* device, uint32_t value);

void subghz_devices_set_rx(const SubGhzDevice* device);
bool subghz_devices_set_tx(const SubGhzDevice* device);
void subghz_devices_flush_rx(const SubGhzDevice* device);
float subghz_devices_get_rssi(const SubGhzDevice* device);
void subghz_devices_set_async_mirror_pin(const SubGhzDevice* device, const GpioPin* pin);

void subghz_devices_start_async_rx(
    const SubGhzDevice* device,
    SubGhzDeviceAsyncRxCallback callback,
    void* context);
void subghz_devices_stop_async_rx(const SubGhzDevice* device);

bool subghz_devices_start_async_tx(
    const SubGhzDevice* device,
    SubGhzDeviceAsyncTxCallback callback,
    void* context);
void subghz_devices_stop_async_tx(const SubGhzDevice* device);

/* Browser Virtual RF injection & TX waveform inspection API */
typedef struct {
    bool level;
    uint32_t duration_us;
} PpPulsePair;

void pp_vrf_set_ext_connected(bool connected);
void pp_vrf_clear_rx_queue(void);
void pp_vrf_enqueue_rx_pulses(const PpPulsePair* pulses, size_t count, uint32_t freq_hz);
void pp_vrf_append_rx_pulses(const PpPulsePair* pulses, size_t count, uint32_t freq_hz);
void pp_vrf_pump_rx(size_t max_pulses_per_tick);
size_t pp_vrf_rx_queue_remaining(void);
bool pp_vrf_is_rx_active(void);

size_t pp_vrf_get_tx_pulse_count(void);
const PpPulsePair* pp_vrf_get_tx_pulses(void);
uint32_t pp_vrf_get_tx_frequency(void);
uint32_t pp_vrf_get_tx_generation(void);
const char* pp_vrf_get_tx_preset_name(void);
bool pp_vrf_get_tx_custom_preset_hex(char* out_buf, size_t cap);
