// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolItemId.h"
#include "MovieSceneSequence.h"
#include "MovieSceneSection.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/Items/NavigationToolItem.h"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolItemId FNavigationToolItemId::RootId = FNavigationToolItemId(TEXT("Root"));

FNavigationToolItemId::FNavigationToolItemId(const FString& InUniqueId)
{
	Id = InUniqueId;
	CalculateTypeHash();
}

FNavigationToolItemId::FNavigationToolItemId(const UObject* InObject)
{
	Id = GetObjectPath(InObject);
	CalculateTypeHash();
}

FNavigationToolItemId::FNavigationToolItemId(const UObject* InObject
	, const FNavigationToolItemPtr& InReferencingItem
	, const FString& InReferencingId)
	: FNavigationToolItemId(InReferencingItem->GetItemId())
{
	AddSeparatedSegment(Id, GetObjectPath(InObject));
	AddSeparatedSegment(Id, InReferencingId);
	CalculateTypeHash();
}

FNavigationToolItemId::FNavigationToolItemId(const FNavigationToolItemPtr& InParentItem
	, const INavigationToolItemProxyFactory& InItemProxyFactory)
	: FNavigationToolItemId(InParentItem->GetItemId())
{
	AddSeparatedSegment(Id, InItemProxyFactory.GetItemProxyTypeName().ToString());
	CalculateTypeHash();
}

FNavigationToolItemId::FNavigationToolItemId(const FNavigationToolItemPtr& InParentItem
	, const INavigationToolItem& InItemProxy)
	: FNavigationToolItemId(InParentItem->GetItemId())
{
	AddSeparatedSegment(Id, InItemProxy.GetTypeId().ToString());
	CalculateTypeHash();
}

FNavigationToolItemId::FNavigationToolItemId(const FNavigationToolItemPtr& InParentItem
	, const UMovieSceneSequence* const InSequence
	, const UMovieSceneSection* const InSection
	, const int32 InSectionIndex
	, const FString& InReferenceId)
{
	check(InSequence);

	if (InParentItem.IsValid())
	{
		AddSeparatedSegment(Id, InParentItem->GetFullPath());
	}

	AddSeparatedSegment(Id, GetObjectPath(InSequence));

	if (InSection)
	{
		AddSeparatedSegment(Id, GetObjectPath(InSection));
		AddSeparatedSegment(Id, FString::FromInt(InSectionIndex));
	}

	if (!InReferenceId.IsEmpty())
	{
		AddSeparatedSegment(Id, InReferenceId);
	}
}

FNavigationToolItemId::FNavigationToolItemId(const FNavigationToolItemId& Other)
{
	*this = Other;
}

FNavigationToolItemId::FNavigationToolItemId(FNavigationToolItemId&& Other) noexcept
{
	*this = MoveTemp(Other);
}

FNavigationToolItemId& FNavigationToolItemId::operator=(const FNavigationToolItemId& Other)
{
	Id = Other.Id;
	CalculateTypeHash();
	return *this;
}

FNavigationToolItemId& FNavigationToolItemId::operator=(FNavigationToolItemId&& Other) noexcept
{
	Swap(*this, Other);
	CalculateTypeHash();
	return *this;
}

bool FNavigationToolItemId::operator==(const FNavigationToolItemId& Other) const
{
	return Id == Other.Id && CachedHash == Other.CachedHash;
}

bool FNavigationToolItemId::IsValid() const
{
	return bHasCachedHash;
}

FString FNavigationToolItemId::GetStringId() const
{
	return Id;
}

FString FNavigationToolItemId::GetObjectPath(const UObject* const InObject)
{
	return FSoftObjectPath(InObject).ToString();
}

void FNavigationToolItemId::AddSeparatedSegment(FString& OutString, const FString& InSegment)
{
	if (OutString.IsEmpty())
	{
		OutString = InSegment;
		return;
	}

	OutString += Separator + InSegment;
}

void FNavigationToolItemId::CalculateTypeHash()
{
	CachedHash = GetTypeHash(Id);
	bHasCachedHash = true;
}

}
