// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include <pma/ScopedPtr.h>
#include <riglogic5/riglogic/RigInstance.h>

class FRL5RigLogic;

// The per-character state of one rig for a fixed number of lanes, every address space as one [slot][lane] array; keeps
// its rig alive. The library's instance does the rest: its setters and setLOD never overlap an evaluation of it.
class FRL5RigInstance
{
public:
	// Null for no lane, for so many that a space's view passes what a TArrayView indexes, and for a library instance
	// whose lane stride passes that bound.
	RL5MODULE_API static TUniquePtr<FRL5RigInstance> Create(const FRL5RigLogic& Rig, uint32 NumLanes);

	RL5MODULE_API ~FRL5RigInstance();

	RL5MODULE_API const FRL5RigLogic& GetRigLogic() const;

	// A scalar space's element (slot, lane) is at rl5::address(slot, lane, the library instance's laneStride()); Transform
	// values are deltas from the rig's.
	RL5MODULE_API TConstArrayView<float> GetValues(rl5::AddressSpace AddressSpace) const;
	RL5MODULE_API TArrayView<float> GetValues(rl5::AddressSpace AddressSpace);

	RL5MODULE_API rl5::RigInstance& GetLibraryInstance();
	RL5MODULE_API const rl5::RigInstance& GetLibraryInstance() const;

private:
	explicit FRL5RigInstance(const FRL5RigLogic& InRig);

	TSharedRef<const FRL5RigLogic> Rig;
	// Declared after Rig: destroyed first, by the rig's modules.
	pma::ScopedPtr<rl5::RigInstance> Instance;
};
