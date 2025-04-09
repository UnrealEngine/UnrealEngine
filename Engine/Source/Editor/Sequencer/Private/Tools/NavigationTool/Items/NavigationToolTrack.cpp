// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolTrack.h"
#include "ISequencer.h"
#include "ISequencerTrackEditor.h"
#include "MovieSceneSequence.h"
#include "MovieSceneTrack.h"
#include "MVVM/TrackModelStorageExtension.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "ScopedTransaction.h"
#include "Styling/SlateIconFinder.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationToolScopedSelection.h"
#include "Tools/NavigationTool/Utils/NavigationToolMiscUtils.h"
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
	: Super(InTool, InParentItem)
	, WeakSequence(InSequence)
	, WeakSection(InSection)
	, SectionIndex(InSubSectionIndex)
	, WeakTrack(InTrack)
{
	OnTrackObjectChanged();
}

bool FNavigationToolTrack::IsItemValid() const
{
	return WeakTrack.IsValid();
}

UObject* FNavigationToolTrack::GetItemObject() const
{
	return GetTrack();
}

bool FNavigationToolTrack::IsAllowedInTool() const
{
	return IsItemValid();
}

FNavigationToolItemId FNavigationToolTrack::CalculateItemId() const
{
	return FNavigationToolItemId(GetParent()
		, WeakSequence.Get()
		, WeakSection.Get()
		, SectionIndex
		, FNavigationToolItemId::GetObjectPath(WeakTrack.Get()));
}

void FNavigationToolTrack::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive)
{
	Super::FindChildren(OutChildren, bInRecursive);
}

FText FNavigationToolTrack::GetDisplayName() const
{
	UMovieSceneTrack* const Track = GetTrack();
	if (IsValid(Track))
	{
		return Track->GetDisplayName();
	}
	return Super::GetDisplayName();
}

FText FNavigationToolTrack::GetClassName() const
{
	UMovieSceneTrack* const Track = GetTrack();
	if (IsValid(Track))
	{
		return FText::FromString(Track->GetClass()->GetName());
	}
	return FText::FromString(UMovieSceneTrack::StaticClass()->GetName());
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

FText FNavigationToolTrack::GetIconTooltipText() const
{
	const UMovieSceneTrack* const Track = GetTrack();
	if (IsValid(Track))
	{
		return Track->GetClass()->GetDisplayNameText();
	}
	return FText::GetEmpty();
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

void FNavigationToolTrack::OnSelect()
{
	Super::OnSelect();
}

void FNavigationToolTrack::OnDoubleClick()
{
	if (!WeakSequence.IsValid())
	{
		return;
	}

	UMovieSceneTrack* const Track = GetTrack();
	if (!IsValid(Track))
	{
		return;
	}

	FocusSequence(Tool, *WeakSequence.Get(), *this);
}

void FNavigationToolTrack::OnObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap, bool bInRecursive)
{
	// Get the Object even if it's Pending Kill (most likely it is)
	const UMovieSceneTrack* const ObjectPendingKill = WeakTrack.Get(true);
	if (ObjectPendingKill && InReplacementMap.Contains(ObjectPendingKill))
	{
		WeakTrack = Cast<UMovieSceneTrack>(InReplacementMap[ObjectPendingKill]);
	}

	// This handles calling OnObjectsReplaced for every child item
	Super::OnObjectsReplaced(InReplacementMap, bInRecursive);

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

EItemContainsPlayhead FNavigationToolTrack::ContainsPlayhead() const
{
	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return EItemContainsPlayhead::None;
	}

	if (WeakSection.IsValid())
	{
		const FQualifiedFrameTime PlayheadTime = Sequencer->GetLocalTime();
		return WeakSection.Pin()->GetTrueRange().Contains(PlayheadTime.Time.FrameNumber)
			? EItemContainsPlayhead::ContainsPlayhead : EItemContainsPlayhead::None;
	}

	const ENavigationToolCompareState State = CompareChildrenItemState<IPlayheadExtension>(this,
		[](const IPlayheadExtension* const InPlayheadItem)
			{
				return InPlayheadItem->ContainsPlayhead() == EItemContainsPlayhead::ContainsPlayhead;
			},
		[](const IPlayheadExtension* const InPlayheadItem)
			{
				return InPlayheadItem->ContainsPlayhead() != EItemContainsPlayhead::ContainsPlayhead;
			});

	return static_cast<EItemContainsPlayhead>(State);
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
	return WeakTrack.Get();
}

UMovieSceneSequence* FNavigationToolTrack::GetSequence() const
{
	return WeakSequence.Get();
}

UMovieSceneSection* FNavigationToolTrack::GetSection() const
{
	return WeakSection.Get();
}

int32 FNavigationToolTrack::GetSectionIndex() const
{
	return SectionIndex;
}

TViewModelPtr<FTrackModel> FNavigationToolTrack::GetViewModel() const
{
	UMovieSceneTrack* const Track = GetTrack();
	if (!IsValid(Track))
	{
		return nullptr;
	}

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return nullptr;
	}

	const TSharedPtr<FSequencerEditorViewModel> ViewModel = Sequencer->GetViewModel();
	if (!ViewModel.IsValid())
	{
		return nullptr;
	}

	const FViewModelPtr RootViewModel = ViewModel->GetRootModel();
	if (!RootViewModel.IsValid())
	{
		return nullptr;
	}

	const FTrackModelStorageExtension* const StorageExtension = RootViewModel->CastDynamic<FTrackModelStorageExtension>();
	if (!StorageExtension)
	{
		return nullptr;
	}

	return StorageExtension->FindModelForTrack(Track);
}

}

#undef LOCTEXT_NAMESPACE
