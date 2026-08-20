// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/AttributeNamedSet.h"
#include "UAF/Attributes/UAFAttributeSchema.h"

namespace UE::UAF
{
	FAttributeNamedSet::FAttributeNamedSet(TNonNullPtr<UUAFAttributeSchema> InOwner, FName InName, int32 InLOD, int32 InNumLODs, int32 InNamedSetIndex, FAttributeTypedSet& InTypedSets)
		: Owner(InOwner)
		, TypedSets(&InTypedSets)
		, Name(InName)
		, LOD(InLOD)
		, SetNumLODs(InNumLODs)
		, NamedSetIndex(InNamedSetIndex)
	{
	}

	TNonNullPtr<const UUAFAttributeSchema> FAttributeNamedSet::GetSchema() const
	{
		return Owner;
	}

	FName FAttributeNamedSet::GetName() const
	{
		return Name;
	}

	int32 FAttributeNamedSet::GetLOD() const
	{
		return LOD;
	}

	int32 FAttributeNamedSet::NumTypedSets() const
	{
		return Owner->AttributeTypeTable.Num();
	}

	int32 FAttributeNamedSet::NumLODs() const
	{
		return SetNumLODs;
	}

	bool FAttributeNamedSet::IsEmpty() const
	{
		return Owner->AttributeTypeTable.IsEmpty();
	}

	const FAttributeTypedSet* FAttributeNamedSet::FindTypedSet(UScriptStruct* Type) const
	{
		// Linear scan instead of binary search on a sorted attribute type table.
		// The attribute type table is typically tiny.
		const int32 TypeIndex = Owner->AttributeTypeTable.IndexOfByKey(Type);
		if (TypeIndex == INDEX_NONE) [[unlikely]]
		{
			// No attributes of this type in the schema
			return nullptr;
		}

		return &TypedSets[TypeIndex * SetNumLODs];
	}

	const FAttributeNamedSet* FAttributeNamedSet::AtLOD(int32 InLOD) const
	{
		if (InLOD < 0 || InLOD >= SetNumLODs)
		{
			// Invalid LOD requested
			return nullptr;
		}

		const FAttributeNamedSet* FirstLOD = this - LOD;
		return FirstLOD + InLOD;
	}

	const FPoseValueBundle& FAttributeNamedSet::GetDefaultAttributeValues() const
	{
		return *GetSchema()->DefaultAttributeValuesPerNamedSet[NamedSetIndex];
	}

	TConstArrayView<EUAFTranslationRetargetMode> FAttributeNamedSet::GetDefaultRetargetModes() const
	{
		return GetSchema()->DefaultRetargetModesPerNamedSet[NamedSetIndex];
	}

	bool FAttributeNamedSet::GetUseSourceRetargetModes() const
	{
		return GetSchema()->GetUseSourceRetargetModes();
	}
}
