// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialProfileType.h"

#include "Misc/AssertionMacros.h"

namespace UE::Materials
{

FMaterialProfileType::FMaterialProfileType(const IMaterialProfileOps* InOps, bool bInReservesDefaultSlot)
	: Ops(InOps)
	, bReservesDefaultSlot(bInReservesDefaultSlot)
{
	if (bReservesDefaultSlot)
	{
		Profiles.Add(nullptr);
	}
}

int32 FMaterialProfileType::AllocateSlot(const UObject* Profile)
{
	check(Profile);
	for (int32 Slot = bReservesDefaultSlot ? 1 : 0; Slot < Profiles.Num(); ++Slot)
	{
		if (!Profiles[Slot])
		{
			Profiles[Slot] = Profile;
			return Slot;
		}
	}
	return Profiles.Add(Profile);
}

void FMaterialProfileType::ReleaseSlot(const UObject* Profile)
{
	check(Profile);
	const int32 Slot = FindSlot(Profile);
	if (Slot != INDEX_NONE)
	{
		Profiles[Slot] = nullptr;
	}
}

int32 FMaterialProfileType::FindSlot(const UObject* Profile) const
{
	// Released slots hold nullptr.
	if (!Profile)
	{
		return INDEX_NONE;
	}
	for (int32 Slot = bReservesDefaultSlot ? 1 : 0; Slot < Profiles.Num(); ++Slot)
	{
		if (Profiles[Slot] == Profile)
		{
			return Slot;
		}
	}
	return INDEX_NONE;
}

const UObject* FMaterialProfileType::GetProfile(int32 Slot) const
{
	return Profiles[Slot];
}

float FMaterialProfileType::GetProfileId(const UObject* Profile) const
{
	check(Ops);
	// Without a reserved slot 0, a null profile would encode as whichever profile holds slot 0.
	check(Profile || bReservesDefaultSlot);
	return Ops->EncodeProfileId(Profile ? FindSlot(Profile) : 0);
}

float FMaterialProfileRef::GetProfileId() const
{
	if (!Type)
	{
		check(!Profile);
		return 0.f;
	}
	return Type->GetProfileId(Profile);
}

} // namespace UE::Materials
