// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"

#define UE_API RENDERASSETS_API

class UObject;

namespace UE::Materials
{

class IMaterialProfileOps
{
public:
	/** Turns a profile slot (INDEX_NONE when not found) into the material parameter value. Runs on the render thread and may read the owner's render thread settings. */
	virtual float EncodeProfileId(int32 Slot) const = 0;

protected:
	~IMaterialProfileOps() = default;
};

/**
 * A profile asset type and its table of profile IDs, owned by the module that defines the type.
 * The table is render thread data; profile pointers are only compared.
 */
class FMaterialProfileType
{
public:
	/** With bReservesDefaultSlot, slot 0 is the default profile, allocation starts at 1 and a null profile encodes as slot 0. */
	UE_API explicit FMaterialProfileType(const IMaterialProfileOps* InOps = nullptr, bool bInReservesDefaultSlot = false);
	UE_NONCOPYABLE(FMaterialProfileType);

	/** Returns the first free slot, or the slot count when the table grows. */
	UE_API int32 AllocateSlot(const UObject* Profile);
	UE_API void ReleaseSlot(const UObject* Profile);
	/** @return INDEX_NONE if not found */
	UE_API int32 FindSlot(const UObject* Profile) const;
	/** Null for a free slot. */
	UE_API const UObject* GetProfile(int32 Slot) const;
	/** The encoded ID for the material parameter. */
	UE_API float GetProfileId(const UObject* Profile) const;

private:
	const IMaterialProfileOps* Ops;
	bool bReservesDefaultSlot;
	TArray<const UObject*> Profiles;
};

/** A profile as the render proxy sees it: compare-only, never dereferenced. */
struct FMaterialProfileRef
{
	const FMaterialProfileType* Type = nullptr;
	const UObject* Profile = nullptr;

	/** 0 for an unset ref. */
	UE_API float GetProfileId() const;
};

} // namespace UE::Materials

#undef UE_API
