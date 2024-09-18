// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Misc/Optional.h"
#include "VVMCell.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/VVMNameValueMap.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMWeakCellMap.h"

class UPackage;

namespace Verse
{
struct VClass;
struct VTupleType;

enum class EDigestVariant : uint8
{
	PublicAndEpicInternal = 0,
	PublicOnly = 1,
};

struct FVersionedDigest
{
	TWriteBarrier<VArray> Code;
	uint32 EffectiveVerseVersion;
};

struct VPackage : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	TOptional<FVersionedDigest> DigestVariants[2]; // One for each variant

	VArray& GetName() const { return *PackageName; }

	uint32 NumDefinitions() const { return Definitions.Num(); }
	const VArray& GetDefinitionName(uint32 Index) const { return Definitions.GetName(Index); }
	VValue GetDefinition(uint32 Index) const { return Definitions.GetValue(Index).Follow(); }
	void AddDefinition(FAllocationContext Context, FUtf8StringView Name, VValue Definition) { Definitions.AddValue(Context, Name, Definition); }
	void AddDefinition(FAllocationContext Context, VArray& Name, VValue Definition) { Definitions.AddValue(Context, Name, Definition); }
	VValue LookupDefinition(FUtf8StringView Name) const { return Definitions.Lookup(Name); }
	template <typename CellType>
	CellType* LookupDefinition(FUtf8StringView Name) const { return Definitions.LookupCell<CellType>(Name); }

	// The following two variations are primarily for VFunction lookup where the path must get prepended to the name prior to the map lookup
	VValue LookupDefinition(FUtf8StringView Path, FUtf8StringView Name) const { return Definitions.Lookup(Names::GetDecoratedName(Path, Name).ToView()); }
	template <typename CellType>
	CellType* LookupDefinition(FUtf8StringView Path, FUtf8StringView Name) const { return Definitions.LookupCell<CellType>(Names::GetDecoratedName(Path, Name).ToView()); }

	COREUOBJECT_API UPackage* GetUPackage(const TCHAR* UEPackageName) const;
	COREUOBJECT_API UPackage* GetOrCreateUPackage(FAllocationContext Context, const TCHAR* UEPackageName);
	uint32 NumUPackages() const { return UPackages.Num(); }
	COREUOBJECT_API UPackage* GetUPackage(uint32 Index) const;

	COREUOBJECT_API void NotifyUsedTupleType(FAllocationContext Context, VTupleType* TupleType);
	template <typename FunctorType> // FunctorType is (VTupleType*) -> void
	void ForEachUsedTupleType(FunctorType&& Functor);

	static VPackage& New(FAllocationContext Context, VArray& Name, uint32 Capacity)
	{
		return *new (Context.Allocate(FHeap::DestructorAndCensusSpace, sizeof(VPackage))) VPackage(Context, Name, Capacity);
	}

private:
	VPackage(FAllocationContext Context, VArray& Name, uint32 Capacity)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, PackageName(Context, &Name)
		, Definitions(Context, Capacity)
		, UPackages(Context, 0)
	{
	}

	UPackage* GetUPackageInternal(FUtf8StringView UEPackageName) const;

	TWriteBarrier<VArray> PackageName;
	VNameValueMap Definitions;
	VNameValueMap UPackages;
	TWriteBarrier<VWeakCellMap> UsedTupleTypes;
};
} // namespace Verse
#endif // WITH_VERSE_VM
