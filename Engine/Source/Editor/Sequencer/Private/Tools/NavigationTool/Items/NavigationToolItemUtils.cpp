// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Containers/Array.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "MovieSceneSequence.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneCinematicShotSection.h"
#include "Sections/MovieSceneSubSection.h"
#include "Sequencer.h"
#include "SequencerUtilities.h"
#include "Tools/NavigationTool/Items/INavigationToolItem.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/Items/NavigationToolTreeRoot.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "Tools/NavigationTool/Items/NavigationToolSubTrack.h"
#include "TrackEditors/SubTrackEditorBase.h"
#include "Tracks/MovieSceneSubTrack.h"

namespace UE::Sequencer::NavigationTool
{

bool CompareToolItemOrder(const FNavigationToolItemPtr& A, const FNavigationToolItemPtr& B)
{
	if (!A.IsValid())
	{
		return false;
	}
	if (!B.IsValid())
	{
		return false;
	}
	if (const FNavigationToolItemPtr LowestCommonAncestor = FNavigationTool::FindLowestCommonAncestor({A, B}))
	{
		const TArray<FNavigationToolItemPtr> PathToA = LowestCommonAncestor->FindPath({A});
		const TArray<FNavigationToolItemPtr> PathToB = LowestCommonAncestor->FindPath({B});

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

FText SequenceDisplayNameWithModifyAndInactiveStatus(const TSharedPtr<FNavigationToolSequence>& InSequenceItem
	, const bool bInRemoveParentName
	, const bool bInIsActive)
{
	if (!InSequenceItem.IsValid())
	{
		return FText::GetEmpty();
	}

	UMovieSceneSequence* const Sequence = InSequenceItem->GetSequence();
	if (!IsValid(Sequence))
	{
		return FText::GetEmpty();
	}

	UMovieSceneCinematicShotSection* const ShotSection = Cast<UMovieSceneCinematicShotSection>(InSequenceItem->GetSubSection());

	const FText OriginalSequenceName = IsValid(ShotSection)
		? FText::FromString(ShotSection->GetShotDisplayName()) : Sequence->GetDisplayName();

	FText ParentSequenceName = FText::GetEmpty();
	FText NewSequenceName = OriginalSequenceName;

	// Remove parent name from child name if it contains it
	if (bInRemoveParentName)
	{
		if (const FNavigationToolItemPtr Parent = InSequenceItem->GetParent())
		{
			if (!Parent->IsA<FNavigationToolTreeRoot>())
			{
				// Go up the hierarchy to find the parent sequence
				if (const FNavigationToolSequence* const ParentSequenceItem = InSequenceItem->FindAncestorOfType<FNavigationToolSequence>())
				{
					UMovieSceneSequence* const ParentSequence = ParentSequenceItem->GetSequence();
					if (IsValid(ParentSequence))
					{
						ParentSequenceName = ParentSequence->GetDisplayName();
					}
				}

				// Remove the parent name from children
				FString NewSequenceNameStr = ParentSequenceName.IsEmpty() ? NewSequenceName.ToString() : ParentSequenceName.ToString();
				const FString ParentSequenceNameStr = ParentSequenceName.ToString();

				if (NewSequenceNameStr.StartsWith(ParentSequenceNameStr) && NewSequenceNameStr.Len() > ParentSequenceNameStr.Len())
				{
					NewSequenceNameStr.RemoveFromStart(ParentSequenceNameStr);
					ParentSequenceName = FText::FromString(NewSequenceNameStr);
				}
			}
		}
	}

	FText OutText = NewSequenceName;

	const bool bIsDirty = Sequence->GetPackage()->IsDirty();

	if (bInIsActive)
	{
		if (bIsDirty)
		{
			OutText = FText::Format(NSLOCTEXT("Sequencer", "ActiveDirtySequenceLabel", "{0}*"), NewSequenceName);
		}
	}
	else
	{
		const FText InactiveSequenceLabel = NSLOCTEXT("Sequencer", "InactiveSequenceLabel", "Inactive");

		if (bIsDirty)
		{
			OutText = FText::Format(NSLOCTEXT("Sequencer", "InactiveDirtySequenceLabel", "{0}* [{1}]")
				, NewSequenceName, InactiveSequenceLabel);
		}
		else
		{
			OutText = FText::Format(NSLOCTEXT("Sequencer", "InactiveDirtySequenceLabel", "{0} [{1}]")
				, NewSequenceName, InactiveSequenceLabel);
		}
	}

	return OutText;
}

}
