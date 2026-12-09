// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraMergeable.h"
#include "Misc/StringBuilder.h"
#include "NiagaraDeterministicIds.h"
#include "UObject/PropertyPortFlags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraMergeable)

#if WITH_EDITORONLY_DATA
namespace NiagaraMergeablePrivate
{
	static bool CanDeriveInitialMergeId(const UObject* Object)
	{
		if (Object->HasAnyFlags(RF_ClassDefaultObject))
		{
			return false;
		}
		// Objects added interactively keep random ids: a new renderer at the path of a deleted one must not inherit its
		// MergeId, or child emitters would apply the deleted renderer's overrides to it.
		return UE::Niagara::DeterministicIds::CanDeriveId(Object)
			&& (Object->HasAnyFlags(RF_NeedLoad) || UE::Niagara::DeterministicIds::IsLoadFixup());
	}

	/**
	 * Objects keep the id they get here when nothing overwrites it: objects created by load-time fix-ups, and loaded
	 * objects whose saved data has no MergeId. Deriving it from the object path keeps those ids, and the cooked bytes that
	 * hold them, the same on every load in the editor and the cook. Loaded and duplicated objects still overwrite it with
	 * the stored or source id.
	 */
	static FGuid MakeInitialMergeId(const UObject* Object)
	{
		if (CanDeriveInitialMergeId(Object))
		{
			// Bump to change every id produced by this scheme.
			constexpr uint64 SchemeVersion = 1;
			TStringBuilder<512> Key;
			Object->GetPathName(nullptr, Key);
			Key << TEXT("|MergeId");
			return FGuid::NewDeterministicGuid(Key.ToView(), SchemeVersion);
		}
		return FGuid::NewGuid();
	}
}
#endif

UNiagaraMergeable::UNiagaraMergeable()
#if WITH_EDITORONLY_DATA
	: MergeId(NiagaraMergeablePrivate::MakeInitialMergeId(this))
#endif
{
}

#if WITH_EDITOR

bool UNiagaraMergeable::Equals(const UNiagaraMergeable* Other)
{
	if (Other == nullptr || this->GetClass() != Other->GetClass())
	{
		return false;
	}

	for (TFieldIterator<FProperty> PropertyIterator(this->GetClass()); PropertyIterator; ++PropertyIterator)
	{
		if (PropertyIterator->HasAnyPropertyFlags(CPF_Transient))
		{
			// Transient properties should not be used to determine merge equality.
			continue;
		}
		if (PropertyIterator->Identical(
			PropertyIterator->ContainerPtrToValuePtr<void>(this),
			PropertyIterator->ContainerPtrToValuePtr<void>(Other), PPF_DeepComparison) == false)
		{
			return false;
		}
	}

	return true;
}

FGuid UNiagaraMergeable::GetMergeId() const
{
	return MergeId;
}

UNiagaraMergeable* UNiagaraMergeable::StaticDuplicateWithNewMergeIdInternal(UObject* InOuter) const
{
	UNiagaraMergeable* Duplicate = CastChecked<UNiagaraMergeable>(StaticDuplicateObject(this, InOuter));
	Duplicate->MergeId = FGuid::NewGuid();
	return Duplicate;
}

void UNiagaraMergeable::SetMergeId(const FGuid& InMergeId)
{
	MergeId = InMergeId;
}
#endif
