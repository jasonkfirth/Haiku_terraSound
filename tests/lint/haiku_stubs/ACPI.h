/*
    Project: Haiku Terra Sound offline analysis
    File: ACPI.h
    Purpose: Declare the minimum Haiku API surface for host lint.
    Responsibilities: Permit static checking without a target SDK.
    This file intentionally does NOT model the native ABI or hardware.
*/
#ifndef TERRA_STRICT_STUB_ACPICA_H
#define TERRA_STRICT_STUB_ACPICA_H

#include "terra_haiku_stubs_common.h"

#define ACPI_RESOURCE_TYPE_FIXED_MEMORY32 10
#define ACPI_RESOURCE_TYPE_EXTENDED_IRQ 15

struct terra_strict_acpi_fixed_memory32 {
	uint8 write_protect;
	uint32 address;
	uint32 address_length;
};

struct terra_strict_acpi_extended_irq {
	uint8 producer_consumer;
	uint8 triggering;
	uint8 polarity;
	uint8 shareable;
	uint8 wake_capable;
	uint8 interrupt_count;
	uint32 interrupts[8];
};

struct acpi_resource {
	uint32 type;
	uint32 length;
	union {
		terra_strict_acpi_fixed_memory32 fixed_memory32;
		terra_strict_acpi_extended_irq extended_irq;
	} data;
};

using ACPI_RESOURCE = acpi_resource;

#endif

/* end of ACPI.h */
