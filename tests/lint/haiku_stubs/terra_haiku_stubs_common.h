/*
    Project: Haiku Terra Sound offline analysis
    File: terra_haiku_stubs_common.h
    Purpose: Declare the minimum Haiku API surface for host lint.
    Responsibilities: Permit static checking without a target SDK.
    This file intentionally does NOT model the native ABI or hardware.
*/
#ifndef TERRA_STRICT_HAIKU_STUBS_COMMON_H
#define TERRA_STRICT_HAIKU_STUBS_COMMON_H

#include <stddef.h>
#include <stdint.h>

#define B_PRIu32 "u"
#define B_PRId32 "d"
#define B_PRIx32 "x"
#if defined(__LP64__)
#define B_PRIu64 "lu"
#define B_PRId64 "ld"
#define B_PRIx64 "lx"
#else
#define B_PRIu64 "llu"
#define B_PRId64 "lld"
#define B_PRIx64 "llx"
#endif
#define B_PRIx16 "x"
#define B_PRIu8 "u"
#define B_PRIx8 "x"
#define B_PRIxPHYSADDR B_PRIx64

#define B_OK 0
#define B_ERROR (-1)
#define B_BAD_VALUE (-2)
#define B_NO_MEMORY (-3)
#define B_READ_ONLY_DEVICE (-4)
#define B_DEV_INVALID_IOCTL (-5)
#define B_ENTRY_NOT_FOUND (-6)
#define B_DEVICE_NOT_FOUND (-7)
#define B_BUFFER_OVERFLOW (-8)
#define B_NO_INIT (-9)
#define B_BAD_ADDRESS (-10)
#define B_NOT_ALLOWED (-11)
#define B_BUSY (-12)
#define B_TIMED_OUT (-13)
#define B_BAD_DATA (-14)
#define B_DEV_NOT_READY (-15)
#define B_NOT_SUPPORTED (-16)
#define B_INTERRUPTED (-17)

#define B_CUR_DRIVER_API_VERSION 1
#define B_PAGE_SIZE 4096
#define B_DEV_NAME_LENGTH 256
#define B_ANY_KERNEL_BLOCK_ADDRESS 0x00000001U
#define B_ANY_KERNEL_ADDRESS 0x00000010U
#define B_32_BIT_CONTIGUOUS 0x00000020U
#define B_ANY_ADDRESS 0x00000040U
#define B_UNCACHED_MEMORY 0x00000002U
#define B_READ_AREA 0x00000001U
#define B_WRITE_AREA 0x00000002U
#define B_KERNEL_READ_AREA 0x00000004U
#define B_KERNEL_WRITE_AREA 0x00000008U
#define B_STRING_TYPE 1
#define B_UINT32_TYPE 2

#define B_DEVICE_BUS "bus"
#define B_DEVICE_FLAGS "flags"
#define B_DEVICE_PRETTY_NAME "pretty_name"
#define B_DEVICE_MANAGER_MODULE_NAME "device_manager"
#define B_KEEP_DRIVER_LOADED 0x04
#define B_CAN_INTERRUPT 0x01U
#define B_RELATIVE_TIMEOUT 0x02U
#define B_DO_NOT_RESCHEDULE 0x04U
#define B_UNHANDLED_INTERRUPT 0
#define B_HANDLED_INTERRUPT 1
#define B_INVOKE_SCHEDULER 2
#define ACPI_DEVICE_HID_ITEM "acpi/hid"
#define ACPI_DEVICE_TYPE_ITEM "acpi/type"
#define ACPI_TYPE_DEVICE 6
#define I2C_DEVICE_SLAVE_ADDR_ITEM "i2c/slave_addr"
#define I2C_OP_READ_STOP 1
#define I2C_OP_WRITE_STOP 3

/* MinGW's plain printf attribute selects old MSVCRT formats. Haiku uses %zu. */
#if defined(__GNUC__) && !defined(__clang__)
#define TERRA_LINT_PRINTF_FORMAT __gnu_printf__
#else
#define TERRA_LINT_PRINTF_FORMAT __printf__
#endif
#define _PRINTFLIKE(formatIndex, argsIndex) \
    __attribute__((format(TERRA_LINT_PRINTF_FORMAT, formatIndex, argsIndex)))

using uint8 = uint8_t;
using uint16 = uint16_t;
using uint32 = uint32_t;
using uint64 = uint64_t;
using int16 = int16_t;
using int32 = int32_t;
using uchar = unsigned char;
using phys_addr_t = uint64_t;
using phys_size_t = phys_addr_t;
using addr_t = uintptr_t;
using area_id = int32_t;
using sem_id = int32_t;
using team_id = int32_t;
using thread_id = int32_t;
using status_t = int32_t;
using bigtime_t = int64_t;
using off_t = int64_t;
using cpu_status = uintptr_t;

struct spinlock {
	int32 lock;
};

#define B_SPINLOCK_INITIALIZER { 0 }

struct thread_info {
	team_id team;
};

struct device_node;
using i2c_device = void*;

struct module_info {
	const char* name;
	uint32 flags;
	void* std_ops;
};

struct device_attr_value {
	const char* string;
	uint64 ui64;
	uint32 ui32;
};

struct device_attr {
	const char* name;
	int type;
	device_attr_value value;
};

struct driver_module_info;
struct acpi_resource;
struct acpi_device_cookie;
using acpi_device = acpi_device_cookie*;
using acpi_status = uint32;

using acpi_walk_resources_callback = acpi_status (*)(acpi_resource*, void*);
using i2c_op = int;

struct seqlock {
	int32 lock;
	uint32 count;
};

#define B_SEQLOCK_INITIALIZER { 0, 0 }

struct i2c_device_interface {
	int info;
	status_t (*exec_command)(i2c_device cookie, i2c_op op,
		const void* command,
		size_t commandLength, void* data, size_t dataLength);
	status_t (*acquire_bus)(i2c_device cookie);
	void (*release_bus)(i2c_device cookie);
};

struct device_manager_info {
	status_t (*get_attr_string)(device_node* node, const char* name,
		const char** value, bool recursive);
	status_t (*get_attr_uint16)(device_node* node, const char* name,
		uint16* value, bool recursive);
	status_t (*get_attr_uint32)(device_node* node, const char* name,
		uint32* value, bool recursive);
	device_node* (*get_parent_node)(device_node* node);
	void (*put_node)(device_node* node);
	status_t (*get_driver)(device_node* node, driver_module_info** driver,
		void** cookie);
	status_t (*register_node)(device_node* node, const char* module,
		device_attr* attrs, void* unused1, void* unused2);
	int32 (*create_id)(const char* name);
	status_t (*publish_device)(device_node* node, const char* path,
		const char* module);
};

struct device_module_info {
	module_info info;
	status_t (*init_device)(void* cookie, void** device);
	void (*uninit_device)(void* cookie);
	void* removed;
	status_t (*open)(void* cookie, const char* path, int flags, void** data);
	status_t (*close)(void* cookie);
	status_t (*free)(void* cookie);
	status_t (*read)(void* cookie, int64_t position, void* buffer,
		size_t* bytes);
	status_t (*write)(void* cookie, int64_t position, const void* buffer,
		size_t* bytes);
	void* io;
	status_t (*control)(void* cookie, uint32 op, void* arg, size_t length);
	void* select;
	void* deselect;
};

struct driver_module_info {
	module_info info;
	float (*support)(device_node* parent);
	status_t (*register_device)(device_node* node);
	status_t (*init_driver)(device_node* node, void** cookie);
	void (*uninit_driver)(void* cookie);
	status_t (*register_child_devices)(void* cookie);
	void* rescan;
	void* device_removed;
	void* suspend;
	void* resume;
};

struct acpi_device_module_info {
	driver_module_info info;
	status_t (*evaluate_method)(acpi_device device, const char* method,
		void* args, void* result);
	status_t (*walk_resources)(acpi_device device, char* method,
		acpi_walk_resources_callback callback, void* context);
};

struct device_hooks {
	status_t (*open)(const char* name, uint32 flags, void** cookie);
	status_t (*close)(void* cookie);
	status_t (*free)(void* cookie);
	status_t (*control)(void* cookie, uint32 op, void* arg, size_t length);
	status_t (*read)(void* cookie, int64_t position, void* buffer,
		size_t* bytes);
	status_t (*write)(void* cookie, int64_t position, const void* buffer,
		size_t* bytes);
	void* select;
	void* deselect;
	void* readv;
	void* writev;
};

struct module_dependency {
	const char* name;
	module_info** module;
};

struct physical_entry {
	phys_addr_t address;
	size_t size;
};

using interrupt_handler = int32 (*)(void*);

extern "C" area_id create_area(const char* name, void** address,
	uint32 addressSpec, size_t size, uint32 lock, uint32 protection);
extern "C" area_id clone_area(const char* name, void** address,
	uint32 addressSpec, uint32 protection, area_id source);
extern "C" area_id map_physical_memory(const char* name,
	phys_addr_t physicalAddress, size_t size, uint32 addressSpec,
	uint32 protection, void** address);
extern "C" status_t delete_area(area_id area);
extern "C" area_id area_for(void* address);
extern "C" sem_id create_sem(int32 count, const char* name);
extern "C" status_t acquire_sem(sem_id semaphore);
extern "C" status_t acquire_sem_etc(sem_id semaphore, int32 count,
	uint32 flags, bigtime_t timeout);
extern "C" status_t release_sem(sem_id semaphore);
extern "C" status_t release_sem_etc(sem_id semaphore, int32 count,
	uint32 flags);
extern "C" status_t delete_sem(sem_id semaphore);
extern "C" status_t get_sem_count(sem_id semaphore, int32* count);
extern "C" status_t snooze(bigtime_t microseconds);
extern "C" bigtime_t system_time(void);
extern "C" int dprintf(const char* format, ...);
extern "C" status_t user_memcpy(void* to, const void* from, size_t size);
extern "C" status_t get_memory_map(const void* address, size_t size,
	physical_entry* table, int32 tableCount);
extern "C" cpu_status disable_interrupts(void);
extern "C" void restore_interrupts(cpu_status status);
extern "C" void acquire_spinlock(spinlock* lock);
extern "C" void release_spinlock(spinlock* lock);
extern "C" void acquire_write_seqlock(seqlock* lock);
extern "C" void release_write_seqlock(seqlock* lock);
extern "C" uint32 acquire_read_seqlock(seqlock* lock);
extern "C" bool release_read_seqlock(seqlock* lock, uint32 count);
extern "C" status_t install_io_interrupt_handler(int32 interruptNumber,
	interrupt_handler handler, void* data, uint32 flags);
extern "C" status_t remove_io_interrupt_handler(int32 interruptNumber,
	interrupt_handler handler, void* data);
extern "C" thread_id find_thread(const char* name);
extern "C" status_t get_thread_info(thread_id thread, thread_info* info);
extern "C" size_t strlcpy(char* destination, const char* source,
	size_t destinationSize);
extern "C" status_t get_module(const char* path, module_info** info);
extern "C" status_t put_module(const char* path);

#endif


/* end of terra_haiku_stubs_common.h */
