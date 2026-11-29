#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct GpioPin;

typedef struct FuriHalSpiBusHandle {
    int id;
    const struct GpioPin* miso;
} FuriHalSpiBusHandle;

extern const FuriHalSpiBusHandle furi_hal_spi_bus_handle_subghz;

bool furi_hal_gpio_read(const struct GpioPin* pin);
void furi_hal_spi_acquire(const FuriHalSpiBusHandle* handle);
void furi_hal_spi_release(const FuriHalSpiBusHandle* handle);
bool furi_hal_spi_bus_trx(
    const FuriHalSpiBusHandle* handle,
    const uint8_t* tx_buffer,
    uint8_t* rx_buffer,
    size_t size,
    uint32_t timeout_ms);
