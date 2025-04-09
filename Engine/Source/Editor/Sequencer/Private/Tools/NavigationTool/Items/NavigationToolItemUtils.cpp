// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Containers/Array.h"
#include "MovieSceneSequence.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneCinematicShotSection.h"
#include "Sections/MovieSceneSubSection.h"
#include "ISequencer.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/Items/NavigationToolTreeRoot.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Utils/NavigationToolMovieSceneUtils.h"
#include "TrackEditors/SubTrackEditorBase.h"

#define LOCTEXT_NAMESPACE "NavigationToolItemUtils"

namespace UE::Sequencer::NavigationTool
{

bool CompareToolItemOrder(const FNavigationToolItemPtr& InA, const FNavigationToolItemPtr& InB)
{
	if (!InA.IsValid())
	{
		return false;
	}

	if (!InB.IsValid())
	{
		return false;
	}

	if (const FNavigationToolItemPtr LowestCommonAncestor = FNavigationTool::FindLowestCommonAncestor({ InA, InB }))
	{
		const TArray<FNavigationToolItemPtr> PathToA = LowestCommonAncestor->FindPath({ InA });
		const TArray<FNavigationToolItemPtr> PathToB = LowestCommonAncestor->FindPath({ InB });

		int32 Index = 0;
	
		int32 PathAIndex = -1;
		int32 PathBIndex = -1;

		while (PathAIndex == PathBIndex)
		{
			if (!PathToA.IsValidIndex(Index))
			{
				return true;
			}
			if (!PathToB.IsValidIndex(Index))
			{
				return false;
			}

			PathAIndex = LowestCommonAncestor->GetChildIndex(PathToA[Index]);
			PathBIndex = LowestCommonAncestor->GetChildIndex(PathToB[Index]);
			++Index;
		}

		return PathAIndex < PathBIndex;
	}

	return false;
}

void SplitSortableAndUnsortableItems(const TArray<FNavigationToolItemPtr>& InItems
	, TArray<FNavigationToolItemPtr>& OutSortable
	, TArray<FNavigationToolItemPtr>& OutUnsortable)
{
	// Allocate both for worst case scenarios
	OutSortable.Reserve(InItems.Num());
	OutUnsortable.Reserve(InItems.Num());

	for (const FNavigationToolItemPtr& Item : InItems)
	{
		if (!Item.IsValid())
		{
			continue;
		}

		if (Item->ShouldSort())
		{
			OutSortable.Add(Item);
		}
		else
		{
			OutUnsortable.Add(Item);
		}
	}
}

UMovieSceneSubSection* GetSequenceItemSubSection(const TSharedPtr<INavigationToolItem>& InItem)
{
	if (const FNavigationToolSequence* const SequenceItem = InItem->CastTo<FNavigationToolSequence>())
	{
		return SequenceItem->GetSubSection();
	}
	return nullptr;
}

UMovieSceneMetaData* GetSequenceItemMetaData(const TSharedPtr<INavigationToolItem>& InItem)
{
	if (const FNavigationToolSequence* const SequenceItem = InItem->CastTo<FNavigationToolSequence>())
	{
		return FSubTrackEditorUtil::FindOrAddMetaData(SequenceItem->GetSequence());
	}
	return nullptr;
}

void RemoveSequenceDisplayNameParentPrefix(FText& InOutDisplayName
	, const TSharedRef<FNavigationToolSequence>& InSequenceItem)
{
	UMovieSceneSequence* const Sequence = InSequenceItem->GetSequence();
	if (!IsValid(Sequence))
	{
		return;
	}

	const FNavigationToolItemPtr Parent = InSequenceItem->GetParent();
	if (!Parent.IsValid() || Parent->IsA<FNavigationToolTreeRoot>())
	{
		return;
	}

	// Go up the hierarchy to find the parent sequence
	const FNavigationToolSequence* const ParentSequenceItem = InSequenceItem->FindAncestorOfType<FNavigationToolSequence>();
	if (!ParentSequenceItem)
	{
		return;
	}

	UMovieSceneSequence* const ParentSequence = ParentSequenceItem->GetSequence();
	if (!IsValid(ParentSequence))
	{
		return;
	}

	const UMovieSceneCinematicShotSection* const ShotSection = Cast<UMovieSceneCinematicShotSection>(InSequenceItem->GetSubSection());

	FText NewSequenceName = IsValid(ShotSection)
		? FText::FromString(ShotSection->GetShotDisplayName()) : Sequence->GetDisplayName();
	if (NewSequenceName.IsEmpty())
	{
		return;
	}

	// Remove the parent prefix from child name
	static FString SeparatorString = TEXT("_");
	const FString ParentSequenceNameStr = ParentSequence->GetDisplayName().ToString();

	FString Prefix;
	FString BaseName;
	if (ParentSequenceNameStr.Split(SeparatorString, &Prefix, &BaseName))
	{
		Prefix += SeparatorString;

		FString NewSequenceNameStr = NewSequenceName.ToString();

		if (NewSequenceNameStr.StartsWith(Prefix)
			&& NewSequenceNameStr.Len() > Prefix.Len())
		{
			NewSequenceNameStr.RemoveFromStart(Prefix);
			NewSequenceName = FText::FromString(NewSequenceNameStr);
		}
	}

	InOutDisplayName = NewSequenceName;
}

void AppendSequenceDisplayNameDirtyStatus(FText& InOutDisplayName
	, const UMovieSceneSequence& InSequence)
{
	UPackage* const Package = InSequence.GetPackage();
	if (IsValid(Package) && Package->IsDirty())
	{
		InOutDisplayName = FText::Format(LOCTEXT("DirtySymbol", "{0}*"), InOutDisplayName);
	}
}

}

#undef LOCTEXT_NAMESPACE
