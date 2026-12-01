#pragma once
#include "uefi.h"

typedef enum { POWER_NONE, POWER_SHUTDOWN, POWER_REBOOT } PowerAction;
void power_discover(const System *st, const void *map, size_t bytes, size_t stride);
bool acpi_power_button(u64 now);
const char *acpi_button_status(void);
u16 power_read16(bool mmio, u64 address);
void power_write16(bool mmio, u64 address, u16 value);
void power_out8(u16 port, u8 value);
void firmware_reset_call(ResetService reset, unsigned type);
bool firmware_can_reset(void);
bool firmware_can_shutdown(void);
void bios_discover_power(const Descriptor *ranges, unsigned count, u32 ebda);
void firmware_reset(PowerAction action);

void power_request(PowerAction action);
void power_poll_button(void);
bool power_pending(void);
void power_dispatch(void);
