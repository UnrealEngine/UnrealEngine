// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolSubTrack.h"
#include "MovieSceneSequence.h"
#include "MovieSceneTrack.h"
#include "Sections/MovieSceneSubSection.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/Utils/NavigationToolMovieSceneUtils.h"
#include "Tracks/MovieSceneSubTrack.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "NavigationToolSubTrack"

namespace UE::Sequencer::NavigationTool
{

using namespace UE::Sequencer;

FNavigationToolSubTrack::FNavigationToolSubTrack(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, UMovieSceneSubTrack* const InSubTrack
	, const TWeakObjectPtr<UMovieSceneSequence>& InSequence
	, const TWeakObjectPtr<UMovieSceneSection>& InSection
	, const int32 InSubSectionIndex)
	: Super(InTool
	, InParentItem
	, InSubTrack
	, InSequence
	, InSection
	, InSubSectionIndex)
{
	OnTrackObjectChanged();
}

void FNavigationToolSubTrack::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive)
{
	Super::FindChildren(OutChildren, bInRecursive);

	UMovieSceneSubTrack* const SubTrack = GetSubTrack();
	if (IsValid(SubTrack))
	{
		const TSharedRef<FNavigationToolSubTrack> SharedThisRef = SharedThis(this);

		const TArray<UMovieSceneSection*>& AllSections = SubTrack->GetAllSections();
		for (int32 SectionIndex = 0; SectionIndex < AllSections.Num(); ++SectionIndex)
		{
			UMovieSceneSubSection* const SubSection = Cast<UMovieSceneSubSection>(AllSections[SectionIndex]);
			if (IsValid(SubSection))
			{
				UMovieSceneSequence* const Sequence = SubSection->GetSequence();
				if (ensure(IsValid(Sequence)))
				{
					const FNavigationToolItemPtr NewItem = Tool.FindOrAdd<FNavigationToolSequence>(GetProvider(), SharedThisRef, Sequence, SubSection, SectionIndex);
					OutChildren.Add(NewItem);
					if (bInRecursive)
					{
						NewItem->FindChildren(OutChildren, bInRecursive);
					}
				}
			}
		}
	}
}

TOptional<EItemDropZone> FNavigationToolSubTrack::CanAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone)
{
	return Super::CanAcceptDrop(InDragDropEvent, InDropZone);
}

FReply FNavigationToolSubTrack::AcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone)
{
	return Super::AcceptDrop(InDragDropEvent, InDropZone);
}

UMovieSceneSubTrack* FNavigationToolSubTrack::GetSubTrack() const
{
	return Cast<UMovieSceneSubTrack>(GetTrack());
}

EItemSequenceInactiveState FNavigationToolSubTrack::GetInactiveState() const
{
	UMovieSceneSubSection* const ThisSubSection = Cast<UMovieSceneSubSection>(WeakSection.Get());
	if (IsValid(ThisSubSection))
	{
		return ThisSubSection->IsActive() ? EItemSequenceInactiveState::None : EItemSequenceInactiveState::Inactive;
	}

	const ENavigationToolCompareState State = CompareChildrenItemState<ISequenceInactivableExtension>(this,
		[](const ISequenceInactivableExtension* const InInactivableItem)
			{
				return InInactivableItem->GetInactiveState() == EItemSequenceInactiveState::Inactive;
			},
		[](const ISequenceInactivableExtension* const InInactivableItem)
			{
				return InInactivableItem->GetInactiveState() == EItemSequenceInactiveState::None;
			});

	return static_cast<EItemSequenceInactiveState>(State);
}

void FNavigationToolSubTrack::SetIsInactive(const bool bInIsInactive)
{
	const bool bNewActiveState = !bInIsInactive;

	UMovieSceneSubSection* const ThisSubSection = Cast<UMovieSceneSubSection>(WeakSection.Get());
	if (IsValid(ThisSubSection))
	{
		if (ThisSubSection->IsActive() != bNewActiveState)
		{
			ThisSubSection->Modify();
			ThisSubSection->SetIsActive(bNewActiveState);
		}
	}

	for (ISequenceInactivableExtension* const InactivableItem : GetChildrenOfType<ISequenceInactivableExtension>())
	{
		InactivableItem->SetIsInactive(bInIsInactive);
	}
}

EItemMarkerVisibility FNavigationToolSubTrack::GetMarkerVisibility() const
{
	const ENavigationToolCompareState State = CompareChildrenItemState<IMarkerVisibilityExtension>(this,
		[](const IMarkerVisibilityExtension* const InInactivableItem)
			{
				return InInactivableItem->GetMarkerVisibility() == EItemMarkerVisibility::Visible;
			},
		[](const IMarkerVisibilityExtension* const InInactivableItem)
			{
				return InInactivableItem->GetMarkerVisibility() == EItemMarkerVisibility::None;
			});

	return static_cast<EItemMarkerVisibility>(State);
}

void FNavigationToolSubTrack::SetMarkerVisibility(const bool bInVisible)
{
	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	UMovieSceneSubSection* const ThisSubSection = Cast<UMovieSceneSubSection>(WeakSection.Get());
	if (IsValid(ThisSubSection))
	{
		UMovieSceneSequence* const Sequence = ThisSubSection->GetSequence();
		const bool bIsVisible = IsGloballyMarkedFramesForSequence(Sequence);
		if (bIsVisible != bInVisible)
		{
			ModifySequenceAndMovieScene(Sequence);
			ShowGloballyMarkedFramesForSequence(*Sequencer, Sequence, bInVisible);
		}
	}

	for (IMarkerVisibilityExtension* const MarkerVisibilityItem : GetChildrenOfType<IMarkerVisibilityExtension>())
	{
		MarkerVisibilityItem->SetMarkerVisibility(bInVisible);
	}
}

}

#undef LOCTEXT_NAMESPACE
