// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "ISourceControlState.h"
#include "LevelSequenceActor.h"
#include "GameFramework/Actor.h"
#include "MovieScene.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneCinematicShotSection.h"
#include "Sections/MovieSceneSubSection.h"
#include "Sequencer.h"
#include "SequencerChannelInterface.h"
#include "Styling/SlateIconFinder.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolActor.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Utils/NavigationToolMovieSceneUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSubTrack.h"
#include "Tools/NavigationTool/Items/NavigationToolTrack.h"
#include "Tools/NavigationTool/NavigationToolScopedSelection.h"
#include "Tools/NavigationTool/Utils/NavigationToolMiscUtils.h"
#include "Tracks/MovieSceneCinematicShotTrack.h"

#define LOCTEXT_NAMESPACE "NavigationToolSequence"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolSequence::FNavigationToolSequence(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, UMovieSceneSequence* const InSequence
	, UMovieSceneSubSection* const InSubSection
    , const int32 InSubSectionIndex)
	: Super(InTool, InParentItem, InSequence)
	, WeakSubSection(InSubSection)
	, SubSectionIndex(InSubSectionIndex)
{
}

bool FNavigationToolSequence::IsSelected(const FNavigationToolScopedSelection& InSelection) const
{
	return WeakSubSection.IsValid() && InSelection.IsSelected(WeakSubSection.Get());
}

void FNavigationToolSequence::Select(FNavigationToolScopedSelection& InSelection) const
{
	if (WeakSubSection.IsValid())
	{
		InSelection.Select(WeakSubSection.Get());
	}
}

void FNavigationToolSequence::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive)
{
	Super::FindChildren(OutChildren, bInRecursive);

	UMovieSceneSequence* const Sequence = GetSequence();
	if (!IsValid(Sequence))
	{
		return;
	}

	UMovieScene* const MovieScene = Sequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return;
	}

	const TSharedRef<FNavigationToolSequence> SharedThisRef = SharedThis(this);

	const TArray<UMovieSceneTrack*> MovieSceneTracks = MovieScene->GetTracks();
	for (UMovieSceneTrack* const Track : MovieSceneTracks)
	{
		FNavigationToolItemPtr NewItem;

		UMovieSceneSubTrack* const SubTrack = Cast<UMovieSceneSubTrack>(Track);
		if (IsValid(SubTrack))
		{
			NewItem = Tool.FindOrAdd<FNavigationToolSubTrack>(GetProvider()
				, SharedThisRef, SubTrack, Sequence, WeakSubSection, SubSectionIndex);
		}
		else if (IsValid(Track))
		{
			NewItem = Tool.FindOrAdd<FNavigationToolTrack>(GetProvider()
				, SharedThisRef, Track, Sequence, WeakSubSection, SubSectionIndex);
		}

		if (NewItem.IsValid())
		{
			OutChildren.Add(NewItem);
			if (bInRecursive)
			{
				NewItem->FindChildren(OutChildren, bInRecursive);
			}
		}
	}

	// Only show actor bindings for a Sequence
	const TArray<FMovieSceneBinding> Bindings = GetSortedBindings();
	for (const FMovieSceneBinding& Binding : Bindings)
	{
		const FGuid& BindingObjectGuid = Binding.GetObjectGuid();
		const UClass* const BoundObjectClass = GetBindingObjectClass(*MovieScene, BindingObjectGuid);
		if (BoundObjectClass && BoundObjectClass->IsChildOf<AActor>())
		{
			const FNavigationToolItemPtr NewItem = Tool.FindOrAdd<FNavigationToolActor>(GetProvider()
				, SharedThisRef, SharedThisRef, Binding);
			OutChildren.Add(NewItem);
			if (bInRecursive)
			{
				NewItem->FindChildren(OutChildren, bInRecursive);
			}
		}
	}
}

void FNavigationToolSequence::GetItemProxies(TArray<TSharedPtr<FNavigationToolItemProxy>>& OutItemProxies)
{
	Super::GetItemProxies(OutItemProxies);
}

bool FNavigationToolSequence::AddChild(const FNavigationToolAddItemParams& InAddItemParams)
{
	// @TODO: handle sequence being moved to this item
	return Super::AddChild(InAddItemParams);
}

bool FNavigationToolSequence::RemoveChild(const FNavigationToolRemoveItemParams& InRemoveItemParams)
{
	/// @TODO: handle sequence being moved to this item
	return Super::RemoveChild(InRemoveItemParams);
}

ENavigationToolItemViewMode FNavigationToolSequence::GetSupportedViewModes(const INavigationToolView& InToolView) const
{
	// Sequences should only be visualized in Navigation Tool View and not appear in the Item Column List
	// Support any other type of View Mode
	return ENavigationToolItemViewMode::ItemTree | ~ENavigationToolItemViewMode::HorizontalItemList;
}

bool FNavigationToolSequence::IsAllowedInTool() const
{
	return GetSequence() != nullptr;
}

FText FNavigationToolSequence::GetDisplayName() const
{
	UMovieSceneCinematicShotSection* const ShotSection = Cast<UMovieSceneCinematicShotSection>(WeakSubSection.Get());
	if (IsValid(ShotSection))
	{
		return FText::FromString(ShotSection->GetShotDisplayName());
	}

	UMovieSceneSequence* const Sequence = GetSequence();
	if (IsValid(Sequence))
	{
		return Sequence->GetDisplayName();
	}

	return FText::GetEmpty();
}

FText FNavigationToolSequence::GetClassName() const
{
	UMovieSceneSequence* const Sequence = GetSequence();
	if (IsValid(Sequence))
	{
		return FText::FromString(Sequence->GetClass()->GetName());
	}
	return FText::FromString(UMovieSceneSequence::StaticClass()->GetName());
}

FSlateIcon FNavigationToolSequence::GetIcon() const
{
	return FSlateIconFinder::FindIconForClass(ALevelSequenceActor::StaticClass());
}

FText FNavigationToolSequence::GetIconTooltipText() const
{
	return FText::GetEmpty();
}

void FNavigationToolSequence::OnSelect()
{
	Super::OnSelect();
}

void FNavigationToolSequence::OnDoubleClick()
{
	// Allow selection of this item
	Super::OnDoubleClick();

	UMovieSceneSequence* const Sequence = GetSequence();
	if (IsValid(Sequence))
	{
		FocusSequence(Tool, *Sequence);
	}
}

FNavigationToolItemId FNavigationToolSequence::CalculateItemId() const
{
	return FNavigationToolItemId(GetParent(), GetSequence(), WeakSubSection.Get(), SubSectionIndex);
}

bool FNavigationToolSequence::CanRename() const
{
	const UMovieSceneSequence* const Sequence = GetSequence();
	if (!IsValid(Sequence))
	{
		return false;
	}

	const UMovieScene* const MovieScene = Sequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return false;
	}

	return !MovieScene->IsReadOnly();
}

bool FNavigationToolSequence::Rename(const FString& InName)
{
	UMovieSceneSequence* const Sequence = GetSequence();
	if (!IsValid(Sequence))
	{
		return false;
	}

	bool bRenamed = false;

	if (!InName.Equals(Sequence->GetName(), ESearchCase::CaseSensitive))
	{
		//const FScopedTransaction Transaction(LOCTEXT("SequenceRename", "Rename Sequence"));

		if (UMovieSceneCinematicShotSection* const ShotSection = Cast<UMovieSceneCinematicShotSection>(WeakSubSection.Get()))
		{
			ShotSection->Modify();
			ShotSection->SetShotDisplayName(InName);

			Tool.NotifyToolItemRenamed(SharedThis(this));

			bRenamed = true;
		}
		else
		{
			Sequence->Modify();

			if (Sequence->Rename(*InName))
			{
				Tool.NotifyToolItemRenamed(SharedThis(this));

				bRenamed = true;
			}
		}
	}

	return bRenamed;
}

EItemSequenceInactiveState FNavigationToolSequence::GetInactiveState() const
{
	if (WeakSubSection.IsValid())
	{
		return WeakSubSection->IsActive() ? EItemSequenceInactiveState::None : EItemSequenceInactiveState::Inactive;
	}

	const ENavigationToolCompareState State = CompareChildrenItemState<ISequenceInactivableExtension>(this,
		[](const ISequenceInactivableExtension* const InItem)
			{
				return InItem->GetInactiveState() == EItemSequenceInactiveState::Inactive;
			},
		[](const ISequenceInactivableExtension* const InItem)
			{
				return InItem->GetInactiveState() == EItemSequenceInactiveState::None;
			});

	return static_cast<EItemSequenceInactiveState>(State);
}

void FNavigationToolSequence::SetIsInactive(const bool bInIsInactive)
{
	const bool bNewActiveState = !bInIsInactive;

	if (WeakSubSection.IsValid())
	{
		if (!WeakSubSection->IsReadOnly() && WeakSubSection->IsActive() != bNewActiveState)
		{
			WeakSubSection->Modify();
			WeakSubSection->SetIsActive(bNewActiveState);
		}
	}

	for (ISequenceInactivableExtension* const InactivableItem : GetChildrenOfType<ISequenceInactivableExtension>())
	{
		InactivableItem->SetIsInactive(bInIsInactive);
	}
}

EItemMarkerVisibility FNavigationToolSequence::GetMarkerVisibility() const
{
	return IsGloballyMarkedFramesForSequence(GetSequence())
		? EItemMarkerVisibility::Visible : EItemMarkerVisibility::None;
}

void FNavigationToolSequence::SetMarkerVisibility(const bool bInVisible)
{
	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	const bool bVisible = (GetMarkerVisibility() == EItemMarkerVisibility::Visible);
	if (bVisible == bInVisible)
	{
		return;
	}

	UMovieSceneSequence* const Sequence = GetSequence();
	if (Sequence == Sequencer->GetRootMovieSceneSequence())
	{
		Sequencer->GetSequencerSettings()->SetShowMarkedFrames(bInVisible);
	}

	ShowGloballyMarkedFramesForSequence(*Sequencer, Sequence, bInVisible);

	for (IMarkerVisibilityExtension* const MarkerVisibilityItem : GetChildrenOfType<IMarkerVisibilityExtension>())
	{
		MarkerVisibilityItem->SetMarkerVisibility(bInVisible);
	}
}

EItemSequenceLockState FNavigationToolSequence::GetLockState() const
{
	if (WeakSubSection.IsValid())
	{
		return WeakSubSection->IsLocked() ? EItemSequenceLockState::Locked : EItemSequenceLockState::None;
	}

	const ENavigationToolCompareState State = CompareChildrenItemState<ISequenceLockableExtension>(this,
		[](const ISequenceLockableExtension* const InItem)
			{
				return InItem->GetLockState() == EItemSequenceLockState::Locked;
			},
		[](const ISequenceLockableExtension* const InItem)
			{
				return InItem->GetLockState() != EItemSequenceLockState::Locked;
			});

	return static_cast<EItemSequenceLockState>(State);
}

void FNavigationToolSequence::SetIsLocked(const bool bInIsLocked)
{
	if (WeakSubSection.IsValid())
	{
		if (WeakSubSection->IsLocked() != bInIsLocked)
		{
			WeakSubSection->Modify();
			WeakSubSection->SetIsLocked(bInIsLocked);
		}

		return;
	}

	for (ISequenceLockableExtension* const LockableItem : GetChildrenOfType<ISequenceLockableExtension>())
	{
		LockableItem->SetIsLocked(bInIsLocked);
	}
}

TOptional<FColor> FNavigationToolSequence::GetColor() const
{
	if (!WeakSubSection.IsValid())
	{
		return FColor::Transparent;
	}

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return FColor::Transparent;
	}

	const FColor TrackColor = WeakSubSection->GetColorTint();
	return (TrackColor == FColor()) ? TOptional<FColor>() : WeakSubSection->GetColorTint();
}

void FNavigationToolSequence::SetColor(const TOptional<FColor>& InColor)
{
	if (!WeakSubSection.IsValid())
	{
		return;
	}

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	WeakSubSection->Modify();
	WeakSubSection->SetColorTint(InColor.Get(FColor()));
}

EItemRevisionControlState FNavigationToolSequence::GetRevisionControlState() const
{
	if (!WeakSubSection.IsValid())
	{
		return EItemRevisionControlState::None;
	}

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return EItemRevisionControlState::None;
	}

	const FSourceControlStatePtr RevisionControlState = FindSourceControlState(WeakSubSection->GetPackage());
	if (!RevisionControlState.IsValid())
	{
		return EItemRevisionControlState::None;
	}

	return RevisionControlState->IsCheckedOut() ? EItemRevisionControlState::CheckedOut : EItemRevisionControlState::None;
}

void FNavigationToolSequence::SetIsRevisionControlled(const bool bInIsRevisionControlled)
{
	// Revision Control is only used to view state.
}

const FSlateBrush* FNavigationToolSequence::GetRevisionControlStatusIcon() const
{
	if (!WeakSubSection.IsValid())
	{
		return nullptr;
	}

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return nullptr;
	}

	return FindSourceControlStatusBrush(WeakSubSection->GetPackage());
}

FText FNavigationToolSequence::GetRevisionControlStatusText() const
{
	if (!WeakSubSection.IsValid())
	{
		return FText::GetEmpty();
	}

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return FText::GetEmpty();
	}

	return FindSourceControlStatusText(WeakSubSection->GetPackage());
}

UMovieSceneSequence* FNavigationToolSequence::GetSequence() const
{
	return Cast<UMovieSceneSequence>(GetObject());
}

UMovieSceneSubSection* FNavigationToolSequence::GetSubSection() const
{
	return WeakSubSection.IsValid() ? WeakSubSection.Get() : nullptr;
}

int32 FNavigationToolSequence::GetSubSectionIndex() const
{
	return SubSectionIndex;
}

UMovieScene* FNavigationToolSequence::GetSequenceMovieScene() const
{
	UMovieSceneSequence* const Sequence = GetSequence();
	if (IsValid(Sequence))
	{
		return Sequence->GetMovieScene();
	}
	return nullptr;
}

TArray<FMovieSceneBinding> FNavigationToolSequence::GetSortedBindings() const
{
	UMovieScene* const MovieScene = GetSequenceMovieScene();
	if (!IsValid(MovieScene))
	{
		return {};
	}

	TArray<FMovieSceneBinding> Bindings = MovieScene->GetBindings();

	Bindings.Sort([](const FMovieSceneBinding& InA, const FMovieSceneBinding& InB)
		{
			const int32 SortingOrderA = InA.GetSortingOrder();
			const int32 SortingOrderB = InB.GetSortingOrder();
			if (SortingOrderA == SortingOrderB)
			{
				return InA.GetName() < InB.GetName();
			}
			return SortingOrderA < SortingOrderB;
		});

	return MoveTemp(Bindings);
}

}

#undef LOCTEXT_NAMESPACE
