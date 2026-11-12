// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTagTypeInfo.h"

#include "Tag.h"
#include "Misc/ComparisonUtility.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMPackageName.h"

#include "Simulation.Tags.tag_type_info.gen.h"

#include "Simulation.Tags.tag_type_info.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTagTypeInfo)

FVerseTagTypeInfo::FVerseTagTypeInfo(const TSubclassOf<UVerseTagBase>& InTag)
: InternalTag(InTag)
{}

bool FVerseTagTypeInfo::IsValid() const
{
	if (::IsValid(InternalTag))
	{
		return !InternalTag->HasAnyClassFlags(VerseTagUtils::InvalidClassFlags);
	}
	return false;
}

bool FVerseTagTypeInfo::IsInstantiable() const
{
	return IsValid() && !InternalTag->HasAnyClassFlags(CLASS_Abstract);
}

bool FVerseTagTypeInfo::IsUniversallyAccessible() const
{
	if (IsValid())
	{
		if (UVerseClass* VerseClass = Cast<UVerseClass>(InternalTag.Get()))
		{
			return VerseClass->IsUniversallyAccessible();
		}
	}
	return false;
}

bool FVerseTagTypeInfo::IsEpicInternal() const
{
	if (IsValid())
	{
		if (UVerseClass* VerseClass = Cast<UVerseClass>(InternalTag.Get()))
		{
			return VerseClass->IsEpicInternal();
		}
	}
	return false;
}

bool FVerseTagTypeInfo::MatchesTag(const FVerseTagTypeInfo& QueryTag) const
{
	if (IsValid() && QueryTag.IsValid())
	{
		const UClass* Class = InternalTag.Get();
		const UClass* QueryClass = QueryTag.InternalTag.Get();

		return Class == QueryClass || Class->IsChildOf(QueryClass);
	}
	return false;
}

const TSubclassOf<UVerseTagBase>& FVerseTagTypeInfo::GetInternalType() const
{
	return InternalTag;
}

namespace
{
	// A reinstanced or deprecated tag class can have no CDO, which TSubclassOf::GetDefaultObject asserts on.
	const UVerseTagBase* GetTagDefaultObjectSafe(const TSubclassOf<UVerseTagBase>& TagClass)
	{
		const UClass* Class = TagClass.Get();
		return Class ? Cast<UVerseTagBase>(Class->GetDefaultObject(/*bCreateIfNeeded*/ false)) : nullptr;
	}
}

FName FVerseTagTypeInfo::GetSanitizedFullName() const
{
	const UVerseTagBase* CDO = GetTagDefaultObjectSafe(InternalTag);
	return CDO ? CDO->GetSanitizedFullName() : NAME_None;
}

FName FVerseTagTypeInfo::GetSanitizedLeafNodeName() const
{
	const UVerseTagBase* CDO = GetTagDefaultObjectSafe(InternalTag);
	return CDO ? CDO->GetSanitizedLeafNodeName() : NAME_None;
}

#if WITH_EDITORONLY_DATA
FText FVerseTagTypeInfo::GetTagDisplayName() const
{
	if (IsValid())
	{
		if (UClass* TagClass = InternalTag.Get())
		{
			return TagClass->GetDisplayNameText();
		}
	}

	if (UClass* TagClass = InternalTag.Get())
	{
		const FString InvalidDisplayText = "INVALID - " + TagClass->GetDisplayNameText().ToString();
		return FText::FromString(InvalidDisplayText);
	}

	const FString InvalidDisplayText = "INVALID - null";
	return FText::FromString(InvalidDisplayText);
}
#endif

UE::Core::FVersePath FVerseTagTypeInfo::GetTagVersePath() const
{
	if (IsValid())
	{
		if (UClass* TagClass = InternalTag.Get())
		{
			return TagClass->GetVersePath();
		}
	}
	return {};
}

FString FVerseTagTypeInfo::ToString() const
{
	return GetSanitizedFullName().ToString();
}

bool FVerseTagTypeInfo::operator==(FVerseTagTypeInfo const& Other) const
{
	return InternalTag == Other.InternalTag;
}

bool FVerseTagTypeInfo::operator!=(FVerseTagTypeInfo const& Other) const
{
	return !(*this == Other);
}

uint32 GetTypeHash(const FVerseTagTypeInfo& Tag)
{
	return GetTypeHash(Tag.InternalTag);
}

void FVerseTagTypeInfo::GetParentTagTypes(TArray<FVerseTagTypeInfo>& OutArray) const
{
	OutArray.Empty();
	if (IsValid())
	{
		if (UClass* Class = InternalTag.Get())
		{
			Class = Class->GetSuperClass();
			while (Class && Class != verse::tag::StaticClass())
			{
				TSubclassOf<UVerseTagBase> Subclass = Class;
				OutArray.Add(FVerseTagTypeInfo(Subclass));
				Class = Class->GetSuperClass();
			}
		}
	}
}
