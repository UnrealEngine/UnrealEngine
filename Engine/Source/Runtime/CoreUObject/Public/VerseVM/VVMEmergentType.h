// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM/Defines.h"
#include "VerseVM/VVMBitMap.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMEmergentTypeCreator.h"
#include "VerseVM/VVMGlobalHeapPtr.h"
#include "VerseVM/VVMSanitizers.h"

namespace Verse
{
struct FCreateFieldCacheCase;
struct FLoadFieldCacheCase;
struct VCreateFieldCacheEntry;
struct VLoadFieldCacheEntry;
struct VShape;
struct VType;
struct VMap;
struct VUniqueString;

struct AUTORTFM_DISABLE VEmergentType final : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);

	TWriteBarrier<VShape> Shape; // This is immutable. If you need to change an object's shape, transition to a new emergent type that points to your new shape instead.
	TWriteBarrier<VType> Type;
	TWriteBarrier<VEmergentType> MeltTransition;
	VCppClassInfo* CppClassInfo = nullptr;

	// We use this to track what fields have been created for objects
	VBitMap CreatedFields;

	// A cache of types made when calling `MarkFieldAsCreated`
	TWriteBarrier<VMap> CachedFieldTransitions;

	// Own entries by field index and opcode family.
	// Instructions hold weak pointers, and census checks this type's liveness.
	TWriteBarrier<VMap> CachedLoadFieldEntries;

	// CreateField entries by field name.
	// Some kinds have no index and native kinds use the wrapped object's shape, so a field index cannot serve as the key.
	TWriteBarrier<VMap> CachedCreateFieldEntries;

	static VEmergentType* New(FAllocationContext Context, VType* Type, VCppClassInfo* CppClassInfo)
	{
		return new (Context.AllocateEmergentType(sizeof(VEmergentType))) VEmergentType(Context, VEmergentTypeCreator::EmergentTypeForEmergentType.Get(), Type, CppClassInfo);
	}

	static VEmergentType* New(FAllocationContext Context, VShape* InShape, VType* Type, VCppClassInfo* CppClassInfo)
	{
		return new (Context.AllocateEmergentType(sizeof(VEmergentType))) VEmergentType(Context, InShape, VEmergentTypeCreator::EmergentTypeForEmergentType.Get(), Type, CppClassInfo);
	}

	static VEmergentType* New(FAllocationContext Context, const VEmergentType* Other, const VBitMap* InCreatedFields)
	{
		return new (Context.AllocateEmergentType(sizeof(VEmergentType))) VEmergentType(Context, Other, InCreatedFields);
	}

	TSAN_SAFE VEmergentType& GetOrCreateMeltTransition(FAllocationContext Context)
	{
		if (VEmergentType* Transition = V_TSAN_RACE_WRITE_BARRIER_GET(MeltTransition))
		{
			TSAN_AFTER(&MeltTransition);
			return *Transition;
		}
		return GetOrCreateMeltTransitionSlow(Context);
	}

	static bool Equals(const VEmergentType& EmergentType, VType* Type, VCppClassInfo* CppClassInfo)
	{
		return EmergentType.Shape.Get() == nullptr && EmergentType.Type.Get() == Type && EmergentType.CppClassInfo == CppClassInfo;
	}

	static bool Equals(const VEmergentType& EmergentType, const VShape* InShape, VType* Type, VCppClassInfo* CppClassInfo)
	{
		return EmergentType.Shape.Get() == InShape && EmergentType.Type.Get() == Type && EmergentType.CppClassInfo == CppClassInfo;
	}

	static bool Equals(FAllocationContext Context, const VEmergentType& EmergentType, const VEmergentType* Other, const VBitMap* InCreatedFields);

	friend uint32 GetTypeHash(const VEmergentType& EmergentType)
	{
		uint32 Hash = HashCombineFast(::GetTypeHash(EmergentType.Shape.Get()), ::GetTypeHash(EmergentType.Type.Get()));
		Hash = HashCombineFast(Hash, ::GetTypeHash(EmergentType.CppClassInfo));
		Hash = HashCombineFast(Hash, GetTypeHash(EmergentType.CreatedFields));
		return Hash;
	}

	COREUOBJECT_API bool IsFieldCreated(uint32 FieldIndex);
	COREUOBJECT_API VEmergentType* MarkFieldAsCreated(FAllocationContext Context, uint32 FieldIndex);

	// Get or create the shared, immutable entry for FieldIndex.
	// CacheCase must describe this emergent type.
	COREUOBJECT_API VLoadFieldCacheEntry& GetOrCreateLoadFieldCacheEntry(FAllocationContext Context, uint32 FieldIndex,
		const FLoadFieldCacheCase& CacheCase);

	// Get or create the shared, immutable entry for FieldName.
	COREUOBJECT_API VCreateFieldCacheEntry& GetOrCreateCreateFieldCacheEntry(FAllocationContext Context, VUniqueString& FieldName,
		const FCreateFieldCacheCase& CacheCase);

	// Emergent types are not serialized; this also prevents them from being recorded.
	static constexpr bool SerializeIdentity = false;

private:
	friend class VEmergentTypeCreator;

	// Need this for the EmergentType of EmergentType.
	static VEmergentType* NewIncomplete(FAllocationContext Context, VCppClassInfo* CppClassInfo)
	{
		return new (Context.AllocateEmergentType(sizeof(VEmergentType))) VEmergentType(Context, CppClassInfo);
	}

	VEmergentType& GetOrCreateMeltTransitionSlow(FAllocationContext);

	// Find the cell cached under Key, or make one with MakeCell and cache it.
	// Takes Mutex, so concurrent misses share one cell per key.
	template <typename CellType, typename MakeCellType>
	CellType& FindOrAddCachedCell(FAllocationContext Context, TWriteBarrier<VMap>& Cache, VValue Key, MakeCellType&& MakeCell);

	void SetEmergentType(FAccessContext Context, VEmergentType* EmergentType)
	{
		VCell::SetEmergentType(Context, EmergentType);
	}

	VEmergentType(FAllocationContext Context, VCppClassInfo* CppClassInfo)
		: VCell()
		, CppClassInfo(CppClassInfo)
	{
	}

	VEmergentType(FAllocationContext Context, VEmergentType* EmergentType, VType* T, VCppClassInfo* CppClassInfo)
		: VCell(Context, EmergentType)
		, Type(Context, T)
		, CppClassInfo(CppClassInfo)
	{
	}

	VEmergentType(FAllocationContext Context, VShape* InShape, VEmergentType* EmergentType, VType* InType, VCppClassInfo* InCppClassInfo);

	VEmergentType(FAllocationContext Context, const VEmergentType* Other, const VBitMap* InCreatedFields);
};

}; // namespace Verse

#endif // WITH_VERSE_VM
