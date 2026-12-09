// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityNameHelpers.h"
#include "Containers/VersePathFwd.h"
#include "Misc/StringBuilder.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/VVMNames.h"
#include "Entity.h"

#define LOCTEXT_NAMESPACE "EntityNameHelpers"

namespace UE::EntityNameHelpers
{

// this indicates the first instance of an entity with a certain base name
// the first instance of an entity does not have a duplicate suffix in the outliner, duplicate suffixes start at 2
static constexpr int32 FirstInstanceNoDuplicateSuffix = 1;

static uint8 TCharToByte(TCHAR c)
{
	if (c >= 'a')
	{
		return (uint8)(c - 'a' + 10);
	}
	return (uint8)(c - '0');
}

// Copied FActorLabelUtilities::SplitActorLabel here to avoid dependency on Actor functions
// Splits a trailing integer off the base name. Absent suffix => FirstInstanceNoDuplicateSuffix.
static void SplitDuplicateSuffixFromEntityBaseName(FString& InOutEntityBaseName, int32& OutDuplicateSuffix)
{
	OutDuplicateSuffix = FirstInstanceNoDuplicateSuffix;

	// Look at the base name and see if it ends in a number and separate them
	const TArray<TCHAR, FString::AllocatorType>& LabelCharArray = InOutEntityBaseName.GetCharArray();
	for (int32 CharIdx = LabelCharArray.Num() - 1; CharIdx >= 0; CharIdx--)
	{
		if (CharIdx == 0 || !FChar::IsDigit(LabelCharArray[CharIdx - 1]))
		{
			const FString Idx = InOutEntityBaseName.RightChop(CharIdx);
			if (Idx.Len() > 0)
			{
				InOutEntityBaseName.LeftInline(CharIdx);
				OutDuplicateSuffix = FCString::Atoi(*Idx);
			}
			break;
		}
	}
}

// finds the next unused duplicate suffix for BaseName under ParentEntity, searching from Suffix, and reserves it
static int32 FindNextUnusedDuplicateSuffix(const verse::entity* ParentEntity, const FString& BaseName, int32 Suffix,
	TMap<const verse::entity*, TMap<FString, TSet<int32>>>* DuplicateSuffixesMap)
{
	if (!ensure(ParentEntity))
	{
		return FirstInstanceNoDuplicateSuffix;
	}

	// Use the caller's cross-call cache when batch-duplicating; otherwise a throwaway local map.
	TMap<const verse::entity*, TMap<FString, TSet<int32>>> LocalMap;
	TMap<const verse::entity*, TMap<FString, TSet<int32>>>& SuffixesMap = DuplicateSuffixesMap ? *DuplicateSuffixesMap : LocalMap;

	if (!SuffixesMap.Contains(ParentEntity))
	{
		TMap<FString, TSet<int32>>& ParentEntityMap = SuffixesMap.FindOrAdd(ParentEntity);
		TArray<TNonNullPtr<verse::entity>> SiblingEntities;
		ParentEntity->GetEntities(SiblingEntities);
		for (verse::entity* SiblingEntity : SiblingEntities)
		{
			int32 SiblingDuplicateSuffix = FirstInstanceNoDuplicateSuffix;
			FString SiblingBaseName = GetEntityNameWithoutGuid(SiblingEntity->GetFName()).ToString();
			SplitDuplicateSuffixFromEntityBaseName(SiblingBaseName, SiblingDuplicateSuffix);
			ParentEntityMap.FindOrAdd(SiblingBaseName).Add(SiblingDuplicateSuffix);
		}
	}

	// advance past any suffix already taken for this base name, then reserve it
	TSet<int32>& TakenSuffixes = SuffixesMap.Find(ParentEntity)->FindOrAdd(BaseName);
	while (TakenSuffixes.Contains(Suffix))
	{
		++Suffix;
	}
	TakenSuffixes.Add(Suffix);
	return Suffix;
}

// What a generated entity name falls back to when nothing usable is left of it.
static const TCHAR* const EntityNameFallback = TEXT("Entity");

static FString MakeValidEntityNameString(FStringView Name)
{
	FString ValidName = UE::Core::MakeValidVerseIdentifier(Name, EntityNameFallback);

	// A legal identifier that an FName can't hold as a name counts as nothing usable left: "None", or e.g. "_123" (made
	// from "123"), whose trailing "_<digits>" FName reads as its number, leaving an empty name.
	if (FName(ValidName).IsNone())
	{
		ValidName = EntityNameFallback;
	}
	return ValidName;
}

bool IsValidEntityName(FStringView Name, FText* OutErrorMessage)
{
	// Generic, as this also checks prefab names. Matches the term UEFN's asset name rule uses.
	static const FText NameTerm = LOCTEXT("NameTerm", "Name");

	if (!UE::Core::ShouldEnforceVerseIdentifierNames())
	{
		if (OutErrorMessage)
		{
			*OutErrorMessage = FText::GetEmpty();
		}
		return true;
	}

	// A mangled name ("__verse_0x<CRC>_<Name>") is always legal, so check the Verse name inside it.
	return UE::Core::IsValidVerseIdentifier(::Verse::Names::UEPropToVerseName(Name), OutErrorMessage, &NameTerm);
}

FName MakeValidEntityName(FName Name)
{
	if (!UE::Core::ShouldEnforceVerseIdentifierNames())
	{
		return Name;
	}

	// "None" is a legal identifier but no name at all, so it gets the fallback, as in MakeIncrementedEntityName.
	if (Name.IsNone())
	{
		return FName(EntityNameFallback);
	}

	TStringBuilder<FName::StringBufferSize> NameString;
	Name.AppendString(NameString);

	// Checked as is, without unmangling, to stay allocation-free.
	if (UE::Core::IsValidVerseIdentifier(NameString.ToView()))
	{
		return Name;
	}
	return FName(MakeValidEntityNameString(NameString.ToView()));
}

FName MakeIncrementedEntityName(const verse::entity* ParentEntity, const FString& BaseName, TMap<const verse::entity*, TMap<FString, TSet<int32>>>* DuplicateSuffixesMap)
{
	const bool bEnforceVerseIdentifierNames = UE::Core::ShouldEnforceVerseIdentifierNames();
	FString IncrementedEntityName = bEnforceVerseIdentifierNames ? MakeValidEntityNameString(BaseName) : BaseName;
	int32 Suffix = FirstInstanceNoDuplicateSuffix;
	const FString RequestedName = IncrementedEntityName;
	SplitDuplicateSuffixFromEntityBaseName(IncrementedEntityName, Suffix);

	// Splitting off the duplicate number can leave nothing usable: "_01" (made from "01") splits into the reserved lone
	// "_" and 1. The number is kept and appended to the fallback instead.
	const bool bUsesFallback = bEnforceVerseIdentifierNames && !UE::Core::IsValidVerseIdentifier(IncrementedEntityName);
	if (bUsesFallback)
	{
		IncrementedEntityName = EntityNameFallback;
	}
	const int32 NextUnusedSuffix = FindNextUnusedDuplicateSuffix(ParentEntity, IncrementedEntityName, Suffix, DuplicateSuffixesMap);

	// A name whose number no sibling holds is kept as requested ("Cube01"). A fallback base has no requested name to keep.
	if (NextUnusedSuffix == Suffix && !bUsesFallback)
	{
		return FName(*RequestedName);
	}
	IncrementedEntityName.AppendInt(NextUnusedSuffix);
	return FName(*IncrementedEntityName);
}

FName GetEntityNameWithoutGuid(FName FullName)
{
	UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
	FName BaseName = FullName;
	if (UE::EntityNameHelpers::IsUniversallyUniqueObjectName(FullName, &Result))
	{
		// Entity name without GUID
		BaseName = FName(Result.PlainName.Left(Result.SuffixIndex));
	}
	return BaseName;
}

// Private specialization for string without FName data.
bool IsUniversallyUniqueObjectName(const FName& Name, FUniversallyUniqueObjectNameResult* OutResult)
{
	if (!Name.IsValid())
	{
		return false;
	}

	// Quick early out check for our marker bit.
	if (!HasUniversallyUniqueObjectNameIdentifier(Name))
	{
		return false;
	}

	// Search for the Universally Unique Object Name Id suffix. Format: "Name_Id"
	// We convert to a string without the FName number suffix for this.
	FString PlainName = Name.GetPlainNameString();
	const int32 StringLen = PlainName.Len();
	if (StringLen < 2)
	{
		return false;
	}

	// Search from the back until the underscore character is found. Non-alphanumerics result in an early return.
	int32 Index = StringLen - 1;
	while (PlainName[Index] != '_')
	{
		if (!FChar::IsDigit(PlainName[Index]) && !FChar::IsLower(PlainName[Index]))
		{
			return false; // The Universally Unique Object Name Id is always lowercase.
		}

		if (Index == 0)
		{
			break; // Just the id without an underscore is also a valid name, so we break here.
		}

		static constexpr int32 MaxIdLen = 13;
		if (StringLen - Index == MaxIdLen + 1)
		{
			return false; // The id is longer than possible Universally Unique Object Name Ids.
		}

		--Index;
	}

	const int32 TotalLen = StringLen - Index;
	if (TotalLen <= 0)
	{
		return false;
	}

	if (TotalLen == 1 && PlainName[Index] == '_')
	{
		return false; // The string just ends with an underscore.
	}

	if (OutResult)
	{
		*OutResult = FUniversallyUniqueObjectNameResult{ MoveTemp(PlainName), Index };
	}

	return true;
}

TOptional<TPair<uint64, int32>> ParseUniversallyUniqueObjectName(const FName& Name, FUniversallyUniqueObjectNameResult* OutResult)
{
	FUniversallyUniqueObjectNameResult Result;
	if (IsUniversallyUniqueObjectName(Name, &Result))
	{
		uint64 Value = 0;
		for (int32 i = Result.PlainName.Len() - 1; i > Result.SuffixIndex; --i)
		{
			Value *= 36;
			uint64 Nibble = TCharToByte(Result.PlainName[i]);
			Value += Nibble;
		}

		if (OutResult)
		{
			*OutResult = MoveTemp(Result);
		}

		const int32 Number = Name.GetNumber();
		return TOptional<TPair<uint64, int32>>({ Value, Number });
	}
	return {};
}

}

#undef LOCTEXT_NAMESPACE
