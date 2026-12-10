// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTagTypeInfoContainer.h"

#include "Simulation.Tags.tag_type_info_container.gen.h"

#include "Simulation.Tags.tag_type_info_container.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTagTypeInfoContainer)

bool FVerseTagTypeInfoContainer::Equals(const FVerseTagTypeInfoContainer& Left, const FVerseTagTypeInfoContainer& Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}

	for (const FVerseTagTypeInfo& LeftTag : Left.InternalTags)
	{
		bool bFoundLeftInRight = false;
		for (const FVerseTagTypeInfo& RightTag : Right.InternalTags)
		{
			if (LeftTag == RightTag)
			{
				bFoundLeftInRight = true;
				break;
			}
		}

		if (!bFoundLeftInRight)
		{
			return false;
		}
	}

	return true;
}

bool FVerseTagTypeInfoContainer::Has(const FVerseTagTypeInfo& TagToCheck) const
{
	if (TagToCheck.IsValid())
	{
		for (const FVerseTagTypeInfo& Tag : InternalTags)
		{
			if (Tag.MatchesTag(TagToCheck))
			{
				return true;
			}
		}
	}

	return false;
}

bool FVerseTagTypeInfoContainer::HasExact(const FVerseTagTypeInfo& TagToCheck) const
{
	return TagToCheck.IsValid() && InternalTags.Contains(TagToCheck);
}

bool FVerseTagTypeInfoContainer::HasAny(const FVerseTagTypeInfoContainer& ContainerToCheck) const
{
	if (ContainerToCheck.Num() > 0)
	{
		for (const FVerseTagTypeInfo& OtherTag : ContainerToCheck.InternalTags)
		{
			if (Has(OtherTag))
			{
				return true;
			}
		}
	}
	return false;
}

bool FVerseTagTypeInfoContainer::HasAll(const FVerseTagTypeInfoContainer& ContainerToCheck) const
{
	if (ContainerToCheck.Num() > 0)
	{
		for (const FVerseTagTypeInfo& OtherTag : ContainerToCheck.InternalTags)
		{
			if (!Has(OtherTag))
			{
				return false;
			}
		}
	}
	return true;
}

void FVerseTagTypeInfoContainer::AddTag(const FVerseTagTypeInfo& Tag)
{
	InternalTags.Add(Tag);
}

bool FVerseTagTypeInfoContainer::RemoveTag(const FVerseTagTypeInfo& Tag)
{
	return InternalTags.Remove(Tag) > 0;
}

void FVerseTagTypeInfoContainer::AppendTags(const FVerseTagTypeInfoContainer& Tags)
{
	InternalTags.Append(Tags.InternalTags);
}

void FVerseTagTypeInfoContainer::RemoveTags(const FVerseTagTypeInfoContainer& Tags)
{
	for (const FVerseTagTypeInfo& OtherTag : Tags.InternalTags)
	{
		InternalTags.Remove(OtherTag);
	}
}

void FVerseTagTypeInfoContainer::Reset()
{
	InternalTags.Reset();
}

void FVerseTagTypeInfoContainer::ResetWithSlack(int64 Slack)
{
	InternalTags.Reset(Slack);
}

FString FVerseTagTypeInfoContainer::ToString() const
{
	FString RetString;
	for (int i = 0; i < InternalTags.Num(); ++i)
	{
		RetString += TEXT("\"");
		RetString += InternalTags[i].ToString();
		RetString += TEXT("\"");
		
		if (i < InternalTags.Num() - 1)
		{
			RetString += TEXT(", ");
		}
	}
	return RetString;
}

FVerseTagTypeInfoContainer FVerseTagTypeInfoContainer::GetParentTagTypes() const
{
	FVerseTagTypeInfoContainer ResultContainer;
	ResultContainer.InternalTags = InternalTags;

	for (const FVerseTagTypeInfo& Tag : InternalTags)
	{
		TArray<FVerseTagTypeInfo> ParentTags;
		Tag.GetParentTagTypes(ParentTags);
		for (const FVerseTagTypeInfo& ParentTag : ParentTags)
		{
			ResultContainer.InternalTags.AddUnique(ParentTag);
		}
	}

	return ResultContainer;
}

int32 FVerseTagTypeInfoContainer::Num() const
{
	return InternalTags.Num();
}

TArray<FVerseTagTypeInfo>::TConstIterator FVerseTagTypeInfoContainer::CreateTypeInfoIterator() const
{
	return InternalTags.CreateConstIterator();
}
