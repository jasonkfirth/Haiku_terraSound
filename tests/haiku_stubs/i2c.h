/*
    Project: Haiku Terra Sound
    File: i2c.h

    Purpose: Supply the I2C callbacks needed by the offline codec model.
    Responsibilities: Match the callback signatures in Haiku's private/i2c.h.
    This file intentionally does NOT model device-manager module layout or ABI.
*/

#ifndef TERRA_TEST_I2C_H
#define TERRA_TEST_I2C_H

#include <KernelExport.h>

using i2c_device = void*;
enum i2c_op { I2C_OP_READ_STOP = 1, I2C_OP_WRITE_STOP = 3 };

struct i2c_device_interface {
	struct {} info;
	status_t (*exec_command)(i2c_device, i2c_op, const void*, size_t, void*, size_t);
	status_t (*acquire_bus)(i2c_device);
	void (*release_bus)(i2c_device);
};

#endif

/* end of i2c.h */
