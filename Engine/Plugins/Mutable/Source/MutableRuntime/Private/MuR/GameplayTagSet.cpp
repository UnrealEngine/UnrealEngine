// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuR/GameplayTagSet.h"

#include "Algo/Sort.h"
#include "Algo/Unique.h"
#include "MuR/Serialisation.h"
#include "Templates/TypeHash.h"


namespace UE::Mutable::Private
{
	namespace
	{
		void NormalizeTagNames(TArray<FName>& TagNames)
		{
			TagNames.RemoveAllSwap([](const FName& Name)
			{
				return Name.IsNone();
			});

			Algo::Sort(TagNames, FNameLexicalLess());
			TagNames.SetNum(Algo::Unique(TagNames));
		}
	}


	FGameplayTagSet::FGameplayTagSet(TArray<FName> InTagNames) :
		TagNames(MoveTemp(InTagNames))
	{
		NormalizeTagNames(TagNames);
	}


	void FGameplayTagSet::Append(const FGameplayTagSet& Other)
	{
		if (Other.TagNames.IsEmpty())
		{
			return;
		}

		if (TagNames.IsEmpty())
		{
			TagNames = Other.TagNames;
			return;
		}

		TagNames.Append(Other.TagNames);
		NormalizeTagNames(TagNames);
	}


	void FGameplayTagSet::Serialise(FOutputArchive& Arch) const
	{
		Arch << TagNames;
	}


	void FGameplayTagSet::Unserialise(FInputArchive& Arch)
	{
		Arch >> TagNames;
	}


	uint32 GetTypeHash(const FGameplayTagSet& Set)
	{
		const TArray<FName>& TagNames = Set.GetTagNames();

		uint32 Hash = ::GetTypeHash(TagNames.Num());
		for (const FName& Name : TagNames)
		{
			Hash = HashCombineFast(Hash, GetTypeHash(Name));
		}

		return Hash;
	}
}
