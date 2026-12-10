// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RL5RigInstance.h"

#include "DNA3Module.h"
#include "Misc/AssertionMacros.h"
#include "RL5RigLogic.h"

TUniquePtr<FRL5RigInstance> FRL5RigInstance::Create(const FRL5RigLogic& Rig, uint32 NumLanes)
{
	// A space holds at most kInvalidSlot slots of one stride each, the stride at most one lane-kernel vector past the lanes.
	const uint64 MaxLaneStride = static_cast<uint64>(MAX_int32) / rl5::kInvalidSlot;
	const uint64 WidestLaneVector = 16;
	if (NumLanes == 0 || static_cast<uint64>(NumLanes) + WidestLaneVector > MaxLaneStride)
	{
		return nullptr;
	}
	TUniquePtr<FRL5RigInstance> Result(new FRL5RigInstance(Rig));
	Result->Instance.reset(rl5::RigInstance::create(Rig.GetLibraryRig(), NumLanes, 1u, Rig.MemoryResources->Get(EDNA3MemoryCategory::Instance)));
	// The stride is the library's: one past the bound is a library defect, refused here, never indexed.
	if (!ensureMsgf(Result->Instance && static_cast<uint64>(Result->Instance->laneStride()) <= MaxLaneStride,
		TEXT("a RigLogic 5 rig instance of %u lanes has no lane stride a view can index"), NumLanes))
	{
		return nullptr;
	}
	return Result;
}

FRL5RigInstance::FRL5RigInstance(const FRL5RigLogic& InRig)
	: Rig(InRig.AsShared())
{
}

FRL5RigInstance::~FRL5RigInstance() = default;

const FRL5RigLogic& FRL5RigInstance::GetRigLogic() const
{
	return *Rig;
}

TConstArrayView<float> FRL5RigInstance::GetValues(rl5::AddressSpace AddressSpace) const
{
	const rl5::ConstArrayView<float> Values = static_cast<const rl5::RigInstance&>(*Instance).values(AddressSpace);
	return TConstArrayView<float>(Values.data(), static_cast<int32>(Values.size()));
}

TArrayView<float> FRL5RigInstance::GetValues(rl5::AddressSpace AddressSpace)
{
	rl5::ArrayView<float> Values = Instance->values(AddressSpace);
	return TArrayView<float>(Values.data(), static_cast<int32>(Values.size()));
}

rl5::RigInstance& FRL5RigInstance::GetLibraryInstance()
{
	return *Instance;
}

const rl5::RigInstance& FRL5RigInstance::GetLibraryInstance() const
{
	return *Instance;
}
