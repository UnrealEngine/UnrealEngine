// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/AttributeNamedSet.h"
#include "UAF/Attributes/UAFAttributeSchema.h"

namespace UE::UAF
{
	FAttributeNamedSet::FAttributeNamedSet(TNonNullPtr<UUAFAttributeSchema> InOwner, FName InName, int32 InLOD, int32 InNumLODs)
		: Name(InName)
		, LOD(InLOD)
		, SetNumLODs(InNumLODs)
		, Owner(InOwner)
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
		return TypedSetMap.Num();
	}

	int32 FAttributeNamedSet::NumLODs() const
	{
		return SetNumLODs;
	}

	bool FAttributeNamedSet::IsEmpty() const
	{
		return TypedSetMap.IsEmpty();
	}

	const FAttributeTypedSet* FAttributeNamedSet::FindTypedSet(UScriptStruct* Type) const
	{
		if (FAttributeTypedSet* const* TypedSet = TypedSetMap.Find(Type))
		{
			return *TypedSet;
		}

		return nullptr;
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

	FPoseValueBundlePtr FAttributeNamedSet::GetDefaultAttributeValues() const
	{
		return GetSchema()->GetDefaultAttributeValues(Name);
	}

	TConstArrayView<EUAFTranslationRetargetMode> FAttributeNamedSet::GetDefaultRetargetModes() const
	{
		return GetSchema()->GetDefaultRetargetModes(Name);
	}

	bool FAttributeNamedSet::GetUseSourceRetargetModes() const
	{
		return GetSchema()->GetUseSourceRetargetModes();
	}
}
