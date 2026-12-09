// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "UObject/NameTypes.h"

#define UE_API MUTABLERUNTIME_API


namespace UE::Mutable::Private
{
	class FInputArchive;
	class FOutputArchive;

	/** Set of Gameplay Tags, carried by name.
	  *
	  * The Mutable Runtime does not depend on the GameplayTags module. Conversion from and to FGameplayTagContainer
	  * happens in the Customizable Object module. Tag names are kept sorted lexically and without duplicates, so that
	  * two sets with the same tags are always equal and hash the same, no matter the order the tags were added in. */
	struct FGameplayTagSet
	{
	public:
		FGameplayTagSet() = default;

		/** Builds the set from a list of names in any order. Duplicates and None names are dropped. */
		UE_API explicit FGameplayTagSet(TArray<FName> InTagNames);

		/** Sorted lexically, unique and without None names. */
		const TArray<FName>& GetTagNames() const
		{
			return TagNames;
		}

		bool IsEmpty() const
		{
			return TagNames.IsEmpty();
		}

		/** Adds the tags of Other that are not in this set yet. */
		UE_API void Append(const FGameplayTagSet& Other);

		bool operator==(const FGameplayTagSet& Other) const
		{
			return TagNames == Other.TagNames;
		}

		UE_API void Serialise(FOutputArchive& Arch) const;
		UE_API void Unserialise(FInputArchive& Arch);

	private:
		TArray<FName> TagNames;
	};

	UE_API uint32 GetTypeHash(const FGameplayTagSet& Set);
}

#undef UE_API
