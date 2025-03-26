// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolBinding.h"
#include "ISequencer.h"
#include "MovieScene.h"
#include "ScopedTransaction.h"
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
	CacheBoundObject();
}

bool FNavigationToolBinding::IsItemValid() const
{
	return FNavigationToolItem::IsItemValid() && Binding.GetObjectGuid().IsValid();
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
	const UObject* const UnderlyingObject = GetCachedBoundObject();
	if (IsValid(UnderlyingObject))
	{
		return FNavigationToolItem::GetItemBrushColor();
	}
	return FStyleColors::Error.GetSpecifiedColor();
}

bool FNavigationToolBinding::IsSelected(const FNavigationToolScopedSelection& InSelection) const
{
	return InSelection.IsSelected(Binding.GetObjectGuid());
}

void FNavigationToolBinding::Select(FNavigationToolScopedSelection& InSelection) const
{
	InSelection.Select(Binding.GetObjectGuid());
}
	
void FNavigationToolBinding::OnSelect()
{
	Super::OnSelect();
}

void FNavigationToolBinding::OnDoubleClick()
{
	Super::OnDoubleClick();

	const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer();
	if (!Sequencer.IsValid())
	{
		return;
	}

	UObject* const BoundObject = GetCachedBoundObject();
	if (!IsValid(BoundObject))
	{
		return;
	}

	const FGuid ObjectId = Sequencer->FindObjectId(*BoundObject, Sequencer->GetFocusedTemplateID());
	Sequencer->SelectObject(ObjectId);
}

bool FNavigationToolBinding::CanDelete() const
{
	return WeakBoundObject.IsValid();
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
		, Binding.GetName());
}

bool FNavigationToolBinding::CanRename() const
{
	return WeakBoundObject.IsValid();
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

const UClass* FNavigationToolBinding::GetBoundObjectClass() const
{
	const TSharedPtr<FNavigationToolSequence> ParentSequenceItem = WeakParentSequenceItem.Pin();
	if (!ParentSequenceItem.IsValid())
	{
		return nullptr;
	}

	UMovieSceneSequence* const Sequence = ParentSequenceItem->GetSequence();
	if (!IsValid(Sequence))
	{
		return nullptr;
	}

	UMovieScene* const MovieScene = Sequence->GetMovieScene();
	if (!IsValid(MovieScene))
	{
		return nullptr;
	}

	return GetBindingObjectClass(*MovieScene, Binding.GetObjectGuid());
}

UObject* FNavigationToolBinding::GetCachedBoundObject() const
{
	return WeakBoundObject.Get();
}

UObject* FNavigationToolBinding::CacheBoundObject()
{
	if (const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer())
	{
		UMovieSceneSequence* const Sequence = WeakParentSequenceItem.Pin()->GetSequence();
		const TArrayView<TWeakObjectPtr<>> WeakBoundObjects = ResolveBoundObjects(*Sequencer, Sequence, Binding.GetObjectGuid());
		WeakBoundObject = WeakBoundObjects.IsEmpty() ? nullptr : WeakBoundObjects[0];

		if (WeakBoundObject.IsValid())
		{
			Icon = FSlateIconFinder::FindIconForClass(WeakBoundObject->GetClass());
		}
		else
		{
			Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Sequencer.InvalidSpawnableIcon"));
		}

		return WeakBoundObject.Get();
	}
	return nullptr;
}

const FMovieSceneBinding& FNavigationToolBinding::GetBinding() const
{
	return Binding;
}

}

#undef LOCTEXT_NAMESPACE
