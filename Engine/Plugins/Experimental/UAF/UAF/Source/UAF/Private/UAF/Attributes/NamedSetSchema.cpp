// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/NamedSetSchema.h"
#include "UAF/Attributes/UAFAttributeSchema.h"

namespace UE::UAF
{
	FNamedSetSchema::FNamedSetSchema(TNonNullPtr<UUAFAttributeSchema> InOwner, FName InName, int32 InLOD, int32 InNumLODs, int32 InNamedSetIndex, FTypedSetSchema& InTypedSets)
		: Owner(InOwner)
		, TypedSets(&InTypedSets)
		, Name(InName)
		, LOD(InLOD)
		, SetNumLODs(InNumLODs)
		, NamedSetIndex(InNamedSetIndex)
	{
	}

	TNonNullPtr<const UUAFAttributeSchema> FNamedSetSchema::GetAttributeSchema() const
	{
		return Owner;
	}

	FName FNamedSetSchema::GetName() const
	{
		return Name;
	}

	int32 FNamedSetSchema::GetLOD() const
	{
		return LOD;
	}

	int32 FNamedSetSchema::NumTypedSets() const
	{
		return Owner->AttributeTypeTable.Num();
	}

	int32 FNamedSetSchema::NumLODs() const
	{
		return SetNumLODs;
	}

	bool FNamedSetSchema::IsEmpty() const
	{
		return Owner->AttributeTypeTable.IsEmpty();
	}

	const FTypedSetSchema* FNamedSetSchema::FindTypedSet(UScriptStruct* Type) const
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

	const FNamedSetSchema* FNamedSetSchema::AtLOD(int32 InLOD) const
	{
		if (InLOD < 0 || InLOD >= SetNumLODs)
		{
			// Invalid LOD requested
			return nullptr;
		}

		const FNamedSetSchema* FirstLOD = this - LOD;
		return FirstLOD + InLOD;
	}

	const FPoseValueBundle& FNamedSetSchema::GetDefaultAttributeValues() const
	{
		return *GetAttributeSchema()->DefaultAttributeValuesPerNamedSet[NamedSetIndex];
	}

	TConstArrayView<EUAFTranslationRetargetMode> FNamedSetSchema::GetDefaultRetargetModes() const
	{
		return GetAttributeSchema()->DefaultRetargetModesPerNamedSet[NamedSetIndex];
	}

	bool FNamedSetSchema::GetUseSourceRetargetModes() const
	{
		return GetAttributeSchema()->GetUseSourceRetargetModes();
	}
}
