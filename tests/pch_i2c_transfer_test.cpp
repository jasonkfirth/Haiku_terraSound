/*
    Project: Haiku Terra Sound
    File: pch_i2c_transfer_test.cpp
    Purpose: Model interrupt timing around the PCH driver's real transfer code.
    Responsibilities: Check lost wakeups, missing STOP, aborts, and quiescence.
    This file intentionally does not model electrical timing, ACPI, or DMA.
*/

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include "pch_i2c_hardware.h"

using uint8 = uint8_t;
using uint16 = uint16_t;
using uint32 = uint32_t;
using int32 = int32_t;
using bigtime_t = int64_t;
using status_t = int32;
using i2c_addr = uint16;
using i2c_op = int;
using i2c_bus_cookie = void*;
using i2c_bus = void*;

enum {
	B_OK = 0, B_ERROR = -1, B_BAD_VALUE = -2, B_BUSY = -3,
	B_TIMED_OUT = -4, B_IO_ERROR = -5,
	B_UNHANDLED_INTERRUPT = 0, B_HANDLED_INTERRUPT = 1,
	B_RELATIVE_TIMEOUT = 1, B_ABSOLUTE_TIMEOUT = 2,
	I2C_OP_READ_STOP = 1, I2C_OP_WRITE_STOP = 3
};
#define IS_READ_OP(op) ((op) == I2C_OP_READ_STOP)
#define IS_WRITE_OP(op) ((op) == I2C_OP_WRITE_STOP)
#define IS_STOP_OP(op) (true)
#define IS_BLOCK_OP(op) (false)
#define B_PRIx32 "x"
#define B_PRIuSIZE "zu"
#define TRACE(...) do {} while (0)
#define ERROR(...) do {} while (0)
#define CALLED() do {} while (0)

struct pch_i2c_sim_info {
	i2c_bus sim;
	uintptr_t registers;
	int32 busy;
	int32 error;
	uint8 tx_fifo_depth;
	bool readwait;
	bool writewait;
};

static int32 pch_i2c_interrupt_handler(pch_i2c_sim_info* bus);
enum scenario { NO_STOP, EARLY_STOP, LATE_STOP, ABORT, SPURIOUS, READ_READY,
	READ_TIMEOUT, ENABLE_FAILURE, READ_NO_STOP, READ_LATE_ABORT };
static scenario sScenario;
static pch_i2c_sim_info sBus;
static uint32 sRegisters[256];
static unsigned sWaitCount;
static unsigned sClearReads;
static unsigned sClearWrites;
static unsigned sRxPosition;
static bigtime_t sNow;

static int32 atomic_get(int32* value) { return *value; }
static void atomic_set(int32* value, int32 next) { *value = next; }
static int32 atomic_test_and_set(int32* value, int32 next, int32 expected)
{
	int32 before = *value;
	if (before == expected)
		*value = next;
	return before;
}
static bigtime_t system_time() { return sNow; }
static status_t snooze(bigtime_t delay) { sNow += delay; return B_OK; }

static uint32
mock_read(uintptr_t offset)
{
	if (offset >= PCH_IC_CLR_INTR && offset <= PCH_IC_CLR_GEN_CALL) {
		sClearReads++;
		if (offset == PCH_IC_CLR_INTR)
			sRegisters[PCH_IC_INTR_STAT / 4] = 0;
		if (offset == PCH_IC_CLR_STOP_DET)
			sRegisters[PCH_IC_INTR_STAT / 4] &= ~PCH_IC_INTR_STAT_STOP_DET;
		if (offset == PCH_IC_CLR_TX_ABRT)
			sRegisters[PCH_IC_INTR_STAT / 4] &= ~PCH_IC_INTR_STAT_TX_ABRT;
	}
	if (offset == PCH_IC_DATA_CMD && sRegisters[PCH_IC_RXFLR / 4] > 0) {
		sRegisters[PCH_IC_RXFLR / 4]--;
		return sRxPosition++ == 0 ? 0x10 : 0xec;
	}
	return sRegisters[offset / 4];
}

static void
fire_interrupt(uint32 bits)
{
	sRegisters[PCH_IC_INTR_STAT / 4] = bits;
	pch_i2c_interrupt_handler(&sBus);
}

static void
mock_write(uintptr_t offset, uint32 value)
{
	if (offset >= PCH_IC_CLR_INTR && offset <= PCH_IC_CLR_GEN_CALL)
		sClearWrites++;
	sRegisters[offset / 4] = value;
	if (offset == PCH_IC_ENABLE && sScenario != ENABLE_FAILURE)
		sRegisters[PCH_IC_ENABLE_STATUS / 4] = value;
	if (offset == PCH_IC_DATA_CMD
		&& (sScenario == READ_READY || sScenario == READ_NO_STOP
			|| sScenario == READ_LATE_ABORT)
		&& (value & PCH_IC_DATA_CMD_READ) != 0)
		sRegisters[PCH_IC_RXFLR / 4]++;
	if (offset != PCH_IC_INTR_MASK || value == 0)
		return;
	if (sScenario == EARLY_STOP && (value & PCH_IC_INTR_STAT_STOP_DET) != 0)
		fire_interrupt(PCH_IC_INTR_STAT_STOP_DET);
	if (sScenario == READ_READY && (value & PCH_IC_INTR_STAT_STOP_DET) != 0)
		fire_interrupt(PCH_IC_INTR_STAT_STOP_DET);
	if (sScenario == READ_LATE_ABORT && sRxPosition == 2
		&& (value & PCH_IC_INTR_STAT_TX_ABRT) != 0)
		fire_interrupt(PCH_IC_INTR_STAT_TX_ABRT | PCH_IC_INTR_STAT_STOP_DET);
	if (sScenario == ABORT && (value & PCH_IC_INTR_STAT_TX_ABRT) != 0)
		fire_interrupt(PCH_IC_INTR_STAT_TX_ABRT | PCH_IC_INTR_STAT_STOP_DET);
}

#define read32(address) mock_read(address)
#define write32(address, value) mock_write(address, value)

struct ConditionVariableEntry {
	status_t Wait(uint32 flags, bigtime_t timeout)
	{
		if (++sWaitCount > 16)
			throw std::runtime_error("controller repeated a timed-out wait");
		if (sScenario == LATE_STOP) {
			fire_interrupt(PCH_IC_INTR_STAT_STOP_DET);
			return B_OK;
		}
		const bigtime_t deadline = flags == B_ABSOLUTE_TIMEOUT ? timeout : sNow + timeout;
		if (sScenario == SPURIOUS && sNow + 100000 < deadline) {
			sNow += 100000;
			return B_OK;
		}
		sNow = deadline;
		return B_TIMED_OUT;
	}
	status_t Wait(const void*, uint32 flags, bigtime_t timeout)
	{
		return Wait(flags, timeout);
	}
};

struct ConditionVariable {
	void Publish(const void*, const char*) {}
	void Unpublish() {}
	void Add(ConditionVariableEntry*) {}
	static void NotifyAll(const void*, status_t) {}
};

/* Generated from the production source by run_pch_i2c_tests.py. */
#include "pch_transfer_core.h"

static void
reset_mock(scenario next)
{
	sScenario = next;
	sBus = {};
	sBus.tx_fifo_depth = 16;
	std::memset(sRegisters, 0, sizeof(sRegisters));
	sWaitCount = sClearReads = sClearWrites = sRxPosition = 0;
	sNow = 0;
}

static void
require(bool condition, const char* message)
{
	if (!condition)
		throw std::runtime_error(message);
}

int
main()
{
	try {
		const scenario cases[] = { NO_STOP, EARLY_STOP, LATE_STOP, ABORT,
			SPURIOUS, READ_READY, READ_TIMEOUT, ENABLE_FAILURE,
			READ_NO_STOP, READ_LATE_ABORT };
		for (scenario test : cases) {
			reset_mock(test);
			uint8 reg = 0xfe;
			uint8 data[2] = {};
			const bool reading = test == READ_READY || test == READ_TIMEOUT
				|| test == READ_NO_STOP || test == READ_LATE_ABORT;
			const status_t status = exec_command(&sBus,
				reading ? I2C_OP_READ_STOP : I2C_OP_WRITE_STOP,
				0x1a, &reg, 1, data, sizeof(data));
			status_t expected = B_TIMED_OUT;
			if (test == EARLY_STOP || test == LATE_STOP || test == READ_READY)
				expected = B_OK;
			if (test == ABORT || test == READ_LATE_ABORT)
				expected = B_IO_ERROR;
			require(status == expected, "incorrect transfer result");
			require(sBus.busy == 0 && sRegisters[PCH_IC_INTR_MASK / 4] == 0,
				"transfer retained ownership or interrupts");
			require(sNow <= 510000, "transfer exceeded its deadline");
			require(sClearWrites == 0, "interrupt was acknowledged by write");
			if (test == EARLY_STOP || test == READ_READY)
				require(sWaitCount == 0, "waited despite completed transfer");
			if (test == READ_READY)
				require(data[0] == 0x10 && data[1] == 0xec, "read data mismatch");
			if (test == EARLY_STOP || test == LATE_STOP || test == ABORT)
				require(sRegisters[PCH_IC_INTR_STAT / 4] == 0,
					"latched interrupt was not cleared");
		}
		reset_mock(NO_STOP);
		uint8 command[17] = {};
		require(exec_command(&sBus, I2C_OP_WRITE_STOP, 0x1a,
			command, sizeof(command), NULL, 0) == B_BAD_VALUE,
			"oversized command was accepted");
		require(sBus.busy == 0 && sRegisters[PCH_IC_INTR_MASK / 4] == 0,
			"rejected command retained interrupts");
		require(exec_command(NULL, I2C_OP_WRITE_STOP, 0x1a, command, 1,
			NULL, 0) == B_BAD_VALUE, "null controller was accepted");
		std::puts("all PCH I2C transfer checks passed");
	} catch (const std::exception& error) {
		std::printf("FAIL: %s (scenario %d, waits %u)\n", error.what(),
			static_cast<int>(sScenario), sWaitCount);
		return 1;
	}
	return 0;
}

/* end of pch_i2c_transfer_test.cpp */
