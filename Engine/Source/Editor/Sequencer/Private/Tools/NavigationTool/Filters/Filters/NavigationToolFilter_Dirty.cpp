// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Filters/Filters/NavigationToolFilter_Dirty.h"
#include "Sequencer.h"
#include "Tools/NavigationTool/Filters/NavigationToolFilterCommands.h"
#include "Tools/NavigationTool/Items/NavigationToolBinding.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"
#include "Tools/NavigationTool/Items/NavigationToolTrack.h"

#define LOCTEXT_NAMESPACE "NavigationToolFilter_Dirty"

namespace UE::Sequencer::NavigationTool
{

using namespace UE::Sequencer;

FNavigationToolFilter_Dirty::FNavigationToolFilter_Dirty(INavigationToolFilterBar& InFilterInterface, TSharedPtr<FFilterCategory> InCategory)
	: FNavigationToolFilter(InFilterInterface, MoveTemp(InCategory))
{
}

FText FNavigationToolFilter_Dirty::GetDefaultToolTipText() const
{
	return LOCTEXT("Tooltip", "Show only items that are Dirty");
}

TSharedPtr<FUICommandInfo> FNavigationToolFilter_Dirty::GetToggleCommand() const
{
	return FNavigationToolFilterCommands::Get().ToggleFilter_Dirty;
}

FText FNavigationToolFilter_Dirty::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "Dirty");
}

FSlateIcon FNavigationToolFilter_Dirty::GetIcon() const
{
	return FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("Icons.DirtyBadge"));
}

FString FNavigationToolFilter_Dirty::GetName() const
{
	return StaticName();
}

bool FNavigationToolFilter_Dirty::PassesFilter(FNavigationToolFilterType InItem) const
{
	if (const FNavigationToolSequence* const SequenceItem = InItem->CastTo<FNavigationToolSequence>())
	{
		const UMovieSceneSequence* const Sequence = SequenceItem->GetSequence();
		return IsValid(Sequence) && IsObjectPackageDirty(Sequence);
	}

	if (const FNavigationToolTrack* const TrackItem = InItem->CastTo<FNavigationToolTrack>())
	{
		const UMovieSceneTrack* const Track = TrackItem->GetTrack();
		return IsValid(Track) && IsObjectPackageDirty(Track);
	}

	if (const FNavigationToolBinding* const BindingItem = InItem->CastTo<FNavigationToolBinding>())
	{
		const UObject* const BoundObject = BindingItem->GetCachedBoundObject();
		return IsValid(BoundObject) && IsObjectPackageDirty(BoundObject);
	}

	return false;
}

bool FNavigationToolFilter_Dirty::IsObjectPackageDirty(const UObject* const InObject)
{
	if (IsValid(InObject))
	{
		const UPackage* const Package = InObject->GetPackage();
		return IsValid(Package) && Package->IsDirty();
	}
	return false;
}

}

#undef LOCTEXT_NAMESPACE
