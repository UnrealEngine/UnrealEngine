// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM/Defines.h"
#include "VVMCell.h"
#include "VVMContext.h"
#include "VVMGlobalTrivialEmergentTypePtr.h"
#include "VVMShape.h"

namespace Verse
{

struct AUTORTFM_DISABLE FCreateFieldCacheCase
{
	enum class EKind : uint8
	{
		ValueObjectConstant,
		ValueObjectField,
		NativeStruct,
		UObject,
		Invalid
	};

	EKind Kind = EKind::Invalid;
	uint32 FieldIndex = 0;
	uint32 NextEmergentTypeOffset = 0;

	explicit operator bool() { return Kind != EKind::Invalid; }
};

/// Immutable CreateField cache entry, read through one aligned pointer.
/// The full entry is too wide to read atomically.
/// The source emergent type owns one entry per field name and keeps it alive while its guard can match.
struct AUTORTFM_DISABLE VCreateFieldCacheEntry : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	static VCreateFieldCacheEntry& New(FAllocationContext Context, uint32 SourceEmergentTypeOffset, const FCreateFieldCacheCase& CacheCase)
	{
		return *new (Context.AllocateFastCell(sizeof(VCreateFieldCacheEntry))) VCreateFieldCacheEntry(Context, SourceEmergentTypeOffset, CacheCase);
	}

	/// Transition kind and field transition.
	/// CreateFieldCached switches on this kind; the opcode only selects the object representation to try.
	/// ValueObjectConstant creates no field and leaves the field index and next type zero.
	const FCreateFieldCacheCase Case;

	/// Required value of the object's EmergentTypeOffset.
	const uint32 SourceEmergentTypeOffset;

private:
	VCreateFieldCacheEntry(FAllocationContext Context, uint32 InSourceEmergentTypeOffset, const FCreateFieldCacheCase& CacheCase)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, Case(CacheCase)
		, SourceEmergentTypeOffset(InSourceEmergentTypeOffset)
	{
	}
};

} // namespace Verse
#endif // WITH_VERSE_VM
