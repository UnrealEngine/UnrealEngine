// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolBinding.h"
#include "ISequencer.h"
#include "MovieScene.h"
#include "ScopedTransaction.h"
#include "MVVM/ObjectBindingModelStorageExtension.h"
#include "MVVM/TrackModelStorageExtension.h"
#include "MVVM/ViewModels/SequencerEditorViewModel.h"
#include "Sections/MovieSceneSubSection.h"
#include "Styling/SlateIconFinder.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationToolScopedSelection.h"
#include "Tools/NavigationTool/Utils/NavigationToolMiscUtils.h"
#include "Tools/NavigationTool/Utils/NavigationToolMovieSceneUtils.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "NavigationToolBinding"

namespace UE::Sequencer::NavigationTool
{

using namespace UE::Sequencer;

FNavigationToolBinding::FNavigationToolBinding(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, const TSharedPtr<FNavigationToolSequence>& InParentSequenceItem
	, const FMovieSceneBinding& InBinding)
	: Super(InTool, InParentItem)
	, WeakParentSequenceItem(InParentSequenceItem)
	, Binding(InBinding)
{
	Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Sequencer.InvalidSpawnableIcon"));

	CacheBoundObject();
}

bool FNavigationToolBinding::IsItemValid() const
{
	return Binding.GetObjectGuid().IsValid();
}

UObject* FNavigationToolBinding::GetItemObject() const
{
	return GetCachedBoundObject();
}

bool FNavigationToolBinding::IsAllowedInTool() const
{
	return IsItemValid();
}

void FNavigationToolBinding::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive)
{
	CacheBoundObject();

	Super::FindChildren(OutChildren, bInRecursive);
}

FText FNavigationToolBinding::GetDisplayName() const
{
	return FText::FromString(Binding.GetName());
}

FText FNavigationToolBinding::GetClassName() const
{
	const UClass* const BoundObjectClass = GetBoundObjectClass();
	if (IsValid(BoundObjectClass))
	{
		return BoundObjectClass->GetDisplayNameText();
	}
	return FText::GetEmpty();
}

FSlateIcon FNavigationToolBinding::GetIcon() const
{
	return Icon;
}

FText FNavigationToolBinding::GetIconTooltipText() const
{
	const UObject* const UnderlyingObject = GetCachedBoundObject();
	if (IsValid(UnderlyingObject))
	{
		return FText::Format(LOCTEXT("BoundObjectToolTip", " Class: %s (BindingID: %s)")
			, UnderlyingObject->GetClass()->GetDisplayNameText(), FText::FromString(LexToString(Binding.GetObjectGuid())));
	}
	return FText::Format(LOCTEXT("InvalidBoundObjectToolTip", "The object bound to this track is missing (BindingID: {0}).")
		, FText::FromString(LexToString(Binding.GetObjectGuid())));
}

FLinearColor FNavigationToolBinding::GetItemBrushColor() const
{
	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return FLinearColor::Red;
	}

	UMovieSceneSequence* const Sequence = GetSequence();
	if (!IsValid(Sequence))
	{
		return FLinearColor::Red;
	}

	const TArrayView<TWeakObjectPtr<>> BoundObjects = ResolveBoundObjects(*Sequencer, Sequence, Binding.GetObjectGuid());
	if (BoundObjects.Num() > 0)
	{
		int32 NumValidObjects = 0;
		for (const TWeakObjectPtr<>& BoundObject : BoundObjects)
		{
			if (BoundObject.IsValid())
			{
				++NumValidObjects;
			}
		}

		if (NumValidObjects == BoundObjects.Num())
		{
			return FNavigationToolItem::GetItemBrushColor();
		}

		if (NumValidObjects > 0)
		{
			return FLinearColor::Yellow;
		}
	}

	return FLinearColor::Red;
}

bool FNavigationToolBinding::IsSelected(const FNavigationToolScopedSelection& InSelection) const
{
	return InSelection.IsSelected(Binding.GetObjectGuid());
}

void FNavigationToolBinding::Select(FNavigationToolScopedSelection& InSelection) const
{
	const FGuid ObjectGuid = Binding.GetObjectGuid();
	if (ObjectGuid.IsValid())
	{
		InSelection.Select(ObjectGuid);
	}
}
	
void FNavigationToolBinding::OnSelect()
{
	Super::OnSelect();
}

void FNavigationToolBinding::OnDoubleClick()
{
	UMovieSceneSequence* const Sequence = GetSequence();
	if (IsValid(Sequence))
	{
		FocusSequence(Tool, *Sequence, *this);
	}
}

bool FNavigationToolBinding::CanDelete() const
{
	// Disable for now
	return false;
	//return WeakBoundObject.IsValid();
}

bool FNavigationToolBinding::Delete()
{
	return !WeakBoundObject.IsValid();
}

FNavigationToolItemId FNavigationToolBinding::CalculateItemId() const
{
	const TSharedPtr<FNavigationToolSequence> ParentSequenceItem = WeakParentSequenceItem.Pin();
	check(ParentSequenceItem.IsValid());

	return FNavigationToolItemId(GetParent()
		, ParentSequenceItem->GetSequence()
		, ParentSequenceItem->GetSubSection()
		, ParentSequenceItem->GetSubSectionIndex()
		, Binding.GetObjectGuid().ToString());
}

bool FNavigationToolBinding::CanRename() const
{
	// Disable for now
	return false;
	//return WeakBoundObject.IsValid();
}

bool FNavigationToolBinding::Rename(const FString& InName)
{
	Binding.SetName(InName);

	return false;
}
/*
EItemSequenceLockState FNavigationToolBinding::GetLockState() const
{
	TArray<UMovieSceneSection*> Sections;

	for (UMovieSceneTrack* const Track : Binding.GetTracks())
	{
		for (UMovieSceneSection* const Section : Track->GetAllSections())
		{
			Sections.Add(Section);
		}
	}

	const ENavigationToolCompareState State = CompareArrayState<UMovieSceneSection>(Sections,
		[](const UMovieSceneSection* const InSection)
			{
				return InSection->IsLocked();
			},
		[](const UMovieSceneSection* const InSection)
			{
				return !InSection->IsLocked();
			}); 

	return static_cast<EItemSequenceLockState>(State);
}

void FNavigationToolBinding::SetIsLocked(const bool bInIsLocked)
{
	for (UMovieSceneTrack* const Track : Binding.GetTracks())
	{
		for (UMovieSceneSection* const Section : Track->GetAllSections())
		{
			if (Section->IsLocked() != bInIsLocked)
			{
				Section->Modify();
				Section->SetIsLocked(bInIsLocked);
			}
		}
	}

	for (ISequenceLockableExtension* const LockableItem : GetChildrenOfType<ISequenceLockableExtension>())
	{
		LockableItem->SetIsLocked(bInIsLocked);
	}
}*/

EItemContainsPlayhead FNavigationToolBinding::ContainsPlayhead() const
{
	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return EItemContainsPlayhead::None;
	}

	FTrackModelStorageExtension* const TrackModelStorage = Sequencer->GetViewModel()->CastDynamic<FTrackModelStorageExtension>();
	if (!TrackModelStorage)
	{
		return EItemContainsPlayhead::None;
	}

	const FQualifiedFrameTime PlayheadTime = Sequencer->GetLocalTime();

	for (UMovieSceneTrack* const Track : Binding.GetTracks())
	{
		const TSharedPtr<FTrackModel> TrackModel = TrackModelStorage->FindModelForTrack(Track);
		if (!TrackModel.IsValid())
		{
			continue;
		}

		for (const TViewModelPtr<ILayerBarExtension>& TrackAreaModel : TrackModel->GetTrackAreaModelListAs<ILayerBarExtension>())
		{
			if (const TViewModelPtr<ILayerBarExtension> BarModel = TrackAreaModel.ImplicitCast())
			{
				if (BarModel->GetLayerBarRange().Contains(PlayheadTime.Time.FrameNumber))
				{
					return EItemContainsPlayhead::ContainsPlayhead;
				}
			}
		}
	}

	return EItemContainsPlayhead::None;
}

const UClass* FNavigationToolBinding::GetBoundObjectClass() const
{
	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return nullptr;
	}

	UMovieSceneSequence* const Sequence = GetSequence();
	if (!IsValid(Sequence))
	{
		return nullptr;
	}

	UMovieScene* const MovieScene = Sequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return nullptr;
	}

	return MovieSceneHelpers::GetBoundObjectClass(Sequence, Binding.GetObjectGuid());
}

UObject* FNavigationToolBinding::GetCachedBoundObject() const
{
	return WeakBoundObject.Get();
}

UObject* FNavigationToolBinding::CacheBoundObject()
{
	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return nullptr;
	}

	UMovieSceneSequence* const Sequence = GetSequence();
	if (!IsValid(Sequence))
	{
		return nullptr;
	}

	const TArrayView<TWeakObjectPtr<>> WeakBoundObjects = ResolveBoundObjects(*Sequencer, Sequence, Binding.GetObjectGuid());
	WeakBoundObject = WeakBoundObjects.IsEmpty() ? nullptr : WeakBoundObjects[0];

	const UClass* const BoundObjectClass = MovieSceneHelpers::GetBoundObjectClass(Sequence, Binding.GetObjectGuid());
	Icon = FSlateIconFinder::FindIconForClass(BoundObjectClass);

	return WeakBoundObject.Get();
}

const FMovieSceneBinding& FNavigationToolBinding::GetBinding() const
{
	return Binding;
}

UMovieSceneSequence* FNavigationToolBinding::GetSequence() const
{
	if (const TSharedPtr<FNavigationToolSequence> ParentSequenceItem = WeakParentSequenceItem.Pin())
	{
		return ParentSequenceItem->GetSequence();
	}
	return nullptr;
}

TViewModelPtr<FObjectBindingModel> FNavigationToolBinding::GetViewModel() const
{
	const FGuid ObjectGuid = Binding.GetObjectGuid();
	if (!ObjectGuid.IsValid())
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

	const FObjectBindingModelStorageExtension* const StorageExtension = RootViewModel->CastDynamic<FObjectBindingModelStorageExtension>();
	if (!StorageExtension)
	{
		return nullptr;
	}

	return StorageExtension->FindModelForObjectBinding(ObjectGuid);
}

}

#undef LOCTEXT_NAMESPACE
