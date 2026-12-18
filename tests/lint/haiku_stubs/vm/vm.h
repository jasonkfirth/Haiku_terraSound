/*
    Project: Haiku Terra Sound offline analysis
    File: vm.h
    Purpose: Declare the minimum Haiku API surface for host lint.
    Responsibilities: Permit static checking without a target SDK.
    This file intentionally does NOT model the native ABI or hardware.
*/
/*
    Project: Haiku Terra Sound strict host harness
    ------------------------------------------------

    File: vm/vm.h

    Purpose:

        Provide the team-aware area declarations used by the multi_audio
        syntax check on the Windows host.

    This file intentionally does NOT contain:

        - virtual-memory implementations
        - target ABI validation
*/

#ifndef TERRA_STRICT_STUB_VM_VM_H
#define TERRA_STRICT_STUB_VM_VM_H

#include "../terra_haiku_stubs_common.h"

struct virtual_address_restrictions {
	void* address;
	uint32 address_specification;
	uint32 alignment;
};

struct physical_address_restrictions {
	phys_addr_t low_address;
	phys_addr_t high_address;
	size_t alignment;
	size_t boundary;
};

extern "C" area_id create_area_etc(team_id team, const char* name,
	size_t size, uint32 lock, uint32 protection, uint32 flags,
	uint32 guardSize,
	const virtual_address_restrictions* virtualRestrictions,
	const physical_address_restrictions* physicalRestrictions,
	void** address);

extern "C" status_t vm_delete_area(team_id team, area_id area, bool kernel);

#endif

/* end of vm/vm.h */

/* end of vm.h */
