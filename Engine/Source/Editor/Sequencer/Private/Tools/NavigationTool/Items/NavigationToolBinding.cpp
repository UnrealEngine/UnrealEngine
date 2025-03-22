// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Items/NavigationToolBinding.h"
#include "ISequencer.h"
#include "ScopedTransaction.h"
#include "Styling/SlateIconFinder.h"
#include "Tools/NavigationTool/INavigationTool.h"
#include "Tools/NavigationTool/Items/NavigationToolItemUtils.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/NavigationToolScopedSelection.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "NavigationToolBinding"

namespace UE::Sequencer::NavigationTool
{

using namespace UE::Sequencer;

FNavigationToolBinding::FNavigationToolBinding(INavigationTool& InTool
	, const FNavigationToolItemPtr& InParentItem
	, const FMovieSceneBinding& InBinding
	, UObject* const InObject
	, const FNavigationToolItemPtr& InReferencingItem)
	: Super(InTool, InParentItem, InObject, InReferencingItem, InBinding.GetObjectGuid().ToString())
	, Binding(InBinding)
{
}

void FNavigationToolBinding::FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive)
{
	Super::FindChildren(OutChildren, bInRecursive);
}

FText FNavigationToolBinding::GetDisplayName() const
{
	return FText::FromString(Binding.GetName());
}

const FSlateBrush* FNavigationToolBinding::GetDefaultIconBrush() const
{
	if (WeakObject.IsValid())
	{
		return FSlateIconFinder::FindIconForClass(WeakObject->GetClass()).GetIcon();
	}
	return FAppStyle::GetBrush(TEXT("Sequencer.InvalidSpawnableIcon"));
}

FSlateIcon FNavigationToolBinding::GetIcon() const
{
	return Icon;
}

FText FNavigationToolBinding::GetIconTooltipText() const
{
	return GetDisplayName();
}

bool FNavigationToolBinding::IsSelected(const FNavigationToolScopedSelection& InSelection) const
{
	return InSelection.IsSelected(Binding.GetObjectGuid());
}

void FNavigationToolBinding::Select(FNavigationToolScopedSelection& InSelection) const
{
	InSelection.Select(Binding.GetObjectGuid());
}

bool FNavigationToolBinding::CanDelete() const
{
	return WeakObject.IsValid();
}

bool FNavigationToolBinding::Delete()
{
	return !WeakObject.IsValid();
}

bool FNavigationToolBinding::CanRename() const
{
	return WeakObject.IsValid();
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

UObject* FNavigationToolBinding::FindBoundObject() const
{
	if (const TSharedPtr<ISequencer> Sequencer = Tool.GetSequencer())
	{
		return Sequencer->FindSpawnedObjectOrTemplate(Binding.GetObjectGuid());
	}
	return nullptr;
}

const FMovieSceneBinding& FNavigationToolBinding::GetBinding() const
{
	return Binding;
}

}

#undef LOCTEXT_NAMESPACE
