// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolTrack.h"
#include "ISequencer.h"
#include "ISequencerTrackEditor.h"
#include "MovieSceneSequence.h"
#include "MovieSceneTrack.h"
#include "ScopedTransaction.h"
#include "Styling/SlateIconFinder.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationToolScopedSelection.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "NavigationToolTrack"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolTrack::FNavigationToolTrack(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, UMovieSceneTrack* const InTrack
	, const TWeakObjectPtr<UMovieSceneSequence>& InSequence
	, const TWeakObjectPtr<UMovieSceneSection>& InSection
	, const int32 InSubSectionIndex)
	: Super(InTool, InParentItem, InTrack)
	, WeakSequence(InSequence)
	, WeakSection(InSection)
	, SubSectionIndex(InSubSectionIndex)
{
	OnTrackObjectChanged();
}

FNavigationToolItemId FNavigationToolTrack::CalculateItemId() const
{
	UMovieSceneTrack* const Track = GetTrack();
	check(IsValid(Track));

	UMovieSceneSequence* const Sequence = WeakSequence.Get();
	check(IsValid(Sequence));

	const FNavigationToolItemPtr ParentItem = GetParent();

	FString NewId = ParentItem.IsValid() ? ParentItem->GetFullPath() : FString();

	if (WeakSection.IsValid())
	{
		NewId += FSoftObjectPath(WeakSection.Get()).ToString()
			+ FNavigationToolItemId::Separator
			+ FString::FromInt(SubSectionIndex)
			+ FNavigationToolItemId::Separator;
	}

	NewId += /*FSoftObjectPath(Sequence).ToString()
		+ FNavigationToolItemId::Separator
		+ */FSoftObjectPath(Track).ToString();

	return FNavigationToolItemId(NewId);
}

void FNavigationToolTrack::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive)
{
	Super::FindChildren(OutChildren, bInRecursive);
}

TOptional<EItemDropZone> FNavigationToolTrack::CanAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone)
{
	return Super::CanAcceptDrop(InDragDropEvent, InDropZone);
}

FReply FNavigationToolTrack::AcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone)
{
	return Super::AcceptDrop(InDragDropEvent, InDropZone);
}

FText FNavigationToolTrack::GetDisplayName() const
{
	if (const UMovieSceneTrack* const Track = GetTrack())
	{
		return Track->GetDisplayName();
	}
	return Super::GetDisplayName();
}

const FSlateBrush* FNavigationToolTrack::GetDefaultIconBrush() const
{
	UMovieSceneTrack* const Track = GetTrack();
	if (!IsValid(Track))
	{
		return nullptr;
	}

	if (const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer())
	{
		if (const TSharedPtr<ISequencerTrackEditor> TrackEditor = Sequencer->GetTrackEditor(Track))
		{
			if (const FSlateBrush* const IconBrush = TrackEditor->GetIconBrush())
			{
				return IconBrush;
			}
		}
	}

	return FSlateIconFinder::FindIconForClass(UMovieSceneTrack::StaticClass()).GetIcon();
}

FSlateIcon FNavigationToolTrack::GetIcon() const
{
	return Icon;
}

bool FNavigationToolTrack::IsSelected(const FNavigationToolScopedSelection& InSelection) const
{
	UMovieSceneTrack* const Track = GetTrack();
	return IsValid(Track) && InSelection.IsSelected(Track);
}

void FNavigationToolTrack::Select(FNavigationToolScopedSelection& InSelection) const
{
	UMovieSceneTrack* const Track = GetTrack();
	if (IsValid(Track))
	{
		InSelection.Select(Track);
	}
}

void FNavigationToolTrack::SetObject_Impl(UObject* InObject)
{
	Super::SetObject_Impl(InObject);

	OnTrackObjectChanged();
}

EItemSequenceLockState FNavigationToolTrack::GetLockState() const
{
	if (WeakSection.IsValid())
	{
		return WeakSection->IsLocked() ? EItemSequenceLockState::Locked : EItemSequenceLockState::None;
	}

	const ENavigationToolCompareState State = CompareChildrenItemState<ISequenceLockableExtension>(this,
		[](const ISequenceLockableExtension* const InLockableItem)
			{
				return InLockableItem->GetLockState() == EItemSequenceLockState::Locked;
			},
		[](const ISequenceLockableExtension* const InLockableItem)
			{
				return InLockableItem->GetLockState() != EItemSequenceLockState::Locked;
			});

	return static_cast<EItemSequenceLockState>(State);
}

void FNavigationToolTrack::SetIsLocked(const bool bInIsLocked)
{
	if (WeakSection.IsValid())
	{
		if (WeakSection->IsLocked() != bInIsLocked)
		{
			WeakSection->Modify();
			WeakSection->SetIsLocked(bInIsLocked);
		}
	}

	for (ISequenceLockableExtension* const LockableItem : GetChildrenOfType<ISequenceLockableExtension>())
	{
		LockableItem->SetIsLocked(bInIsLocked);
	}
}

void FNavigationToolTrack::OnTrackObjectChanged()
{
	UMovieSceneTrack* const Track = GetTrack();
	if (!IsValid(Track))
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	// Refresh icon from the track editor
	const TSharedPtr<ISequencerTrackEditor> TrackEditor = Sequencer->GetTrackEditor(Track);
	if (TrackEditor.IsValid())
	{
		if (const FSlateBrush* const IconBrush = TrackEditor->GetIconBrush())
		{
			Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), IconBrush->GetResourceName());
		}
	}
}

UMovieSceneTrack* FNavigationToolTrack::GetTrack() const
{
	return Cast<UMovieSceneTrack>(GetObject());
}

}

#undef LOCTEXT_NAMESPACE
