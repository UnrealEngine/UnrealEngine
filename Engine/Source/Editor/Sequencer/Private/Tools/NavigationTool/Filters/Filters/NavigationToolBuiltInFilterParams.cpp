// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Filters/Filters/NavigationToolBuiltInFilterParams.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "Styling/SlateIconFinder.h"
#include "Tools/NavigationTool/Filters/NavigationToolFilterCommands.h"
#include "Tools/NavigationTool/Filters/Filters/NavigationToolFilter_Text.h"
#include "Tools/NavigationTool/Items/NavigationToolActor.h"
#include "Tools/NavigationTool/Items/NavigationToolBinding.h"
#include "Tools/NavigationTool/Items/NavigationToolComponent.h"
#include "Tools/NavigationTool/Items/NavigationToolMarker.h"
#include "Tools/NavigationTool/Items/NavigationToolSequence.h"

#define LOCTEXT_NAMESPACE "NavigationToolBuiltInFilterParams"

FNavigationToolBuiltInFilterParams::FNavigationToolBuiltInFilterParams(const FName InFilterId
	, const TSet<UE::Sequencer::NavigationTool::FNavigationToolItemTypeId>& InItemClasses
	, const TArray<TSubclassOf<UObject>>& InFilterClasses
	, const ENavigationToolFilterMode InFilterMode
	, const FSlateBrush* const InIconBrush
	, const FText& InDisplayName
	, const FText& InTooltipText
	, const TSharedPtr<FUICommandInfo>& InToggleCommand
	, const bool InEnabledByDefault
	, const EClassFlags InRequiredClassFlags
	, const EClassFlags InRestrictedClassFlags)
	: FilterId(InFilterId)
	, ItemClasses(InItemClasses)
	, ObjectClasses(InFilterClasses)
	, FilterMode(InFilterMode)
	, DisplayName(InDisplayName)
	, TooltipText(InTooltipText)
	, bUseOverrideIcon(false)
	, bEnabledByDefault(InEnabledByDefault)
	, ToggleCommand(InToggleCommand)
	, IconBrush(InIconBrush)
	, RequiredClassFlags(InRequiredClassFlags)
	, RestrictedClassFlags(InRestrictedClassFlags)
{
}

bool FNavigationToolBuiltInFilterParams::HasValidFilterData() const
{
	return !ObjectClasses.IsEmpty() || !FilterText.IsEmptyOrWhitespace();
}

FName FNavigationToolBuiltInFilterParams::GetFilterId() const
{
	return FilterId;
}

FText FNavigationToolBuiltInFilterParams::GetDisplayName() const
{
	return DisplayName;
}

FText FNavigationToolBuiltInFilterParams::GetTooltipText() const
{
	if (!TooltipText.IsEmpty())
	{
		return TooltipText;
	}

	FString SupportedClasses;

	for (TSubclassOf<UObject> FilterClass : ObjectClasses)
	{
		if (IsValid(FilterClass))
		{
			if (!SupportedClasses.IsEmpty())
			{
				SupportedClasses += TEXT(", ");
			}
			SupportedClasses += FilterClass->GetDisplayNameText().ToString();
		}
	}

	const_cast<FNavigationToolBuiltInFilterParams*>(this)->TooltipText = FText::FromString(MoveTemp(SupportedClasses));
	return TooltipText;
}

const FSlateBrush* FNavigationToolBuiltInFilterParams::GetIconBrush() const
{
	if (bUseOverrideIcon)
	{
		return &OverrideIcon;
	}

	if (IconBrush)
	{
		return IconBrush;
	}

	for (const TSubclassOf<UObject>& FilterClass : ObjectClasses)
	{
		if (IsValid(FilterClass))
		{
			const_cast<FNavigationToolBuiltInFilterParams*>(this)->IconBrush = FSlateIconFinder::FindIconForClass(FilterClass).GetIcon();
			return IconBrush;
		}
	}

	return nullptr;
}

ENavigationToolFilterMode FNavigationToolBuiltInFilterParams::GetFilterMode() const
{
	return FilterMode;
}

bool FNavigationToolBuiltInFilterParams::IsEnabledByDefault() const
{
	return bEnabledByDefault;
}

TSharedPtr<FUICommandInfo> FNavigationToolBuiltInFilterParams::GetToggleCommand() const
{
	return ToggleCommand;
}

void FNavigationToolBuiltInFilterParams::SetOverrideIconColor(const FSlateColor& InNewIconColor)
{
	OverrideIcon.TintColor = InNewIconColor;
}

bool FNavigationToolBuiltInFilterParams::IsValidItemClass(const UE::Sequencer::NavigationTool::FNavigationToolItemTypeId InClassTypeId) const
{
	if (InClassTypeId.IsValid())
	{
		return ItemClasses.IsEmpty() || ItemClasses.Contains(InClassTypeId);
	}
	return false;
}

bool FNavigationToolBuiltInFilterParams::IsValidObjectClass(const UClass* const InClass) const
{
	if (!InClass)
	{
		return false;
	}

	if (InClass->HasAllClassFlags(RequiredClassFlags) && !InClass->HasAnyClassFlags(RestrictedClassFlags))
	{
		for (const TSubclassOf<UObject>& FilterClass : ObjectClasses)
		{
			if (InClass->IsChildOf(FilterClass))
			{
				return true;
			}
		}
	}

	return false;
}

void FNavigationToolBuiltInFilterParams::SetFilterText(const FText& InText)
{
	FilterText = InText;
}

bool FNavigationToolBuiltInFilterParams::PassesFilterText(const UE::Sequencer::NavigationTool::FNavigationToolItemPtr& InItem) const
{
	// Since it needs to be a const function we have to create the TextFilter here instead of being a variable
	if (FilterText.IsEmptyOrWhitespace())
	{
		return false;
	}

	/*FNavigationToolFilter_Text TextFilterTest;
	TextFilterTest.SetFilterText(FilterText);
	return TextFilterTest.PassesFilter(InItem);*/

	return true;
}

FNavigationToolBuiltInFilterParams FNavigationToolBuiltInFilterParams::CreateSequenceFilter()
{
	return FNavigationToolBuiltInFilterParams(TEXT("Level Sequence")
		, { UE::Sequencer::NavigationTool::FNavigationToolSequence::GetStaticTypeId() }
		, { ULevelSequence::StaticClass(), UMovieSceneSequence::StaticClass() }
		, ENavigationToolFilterMode::MatchesType
		, FSlateIconFinder::FindIconForClass(ALevelSequenceActor::StaticClass()).GetIcon()
		, LOCTEXT("LevelSequenceFilterDisplayName", "Level Sequence")
		, LOCTEXT("LevelSequenceFilterTooltip", "Level Sequence")
		, FNavigationToolFilterCommands::Get().ToggleFilter_Sequence);
}

FNavigationToolBuiltInFilterParams FNavigationToolBuiltInFilterParams::CreateTrackFilter()
{
	return FNavigationToolBuiltInFilterParams(TEXT("Track")
		, { UE::Sequencer::NavigationTool::FNavigationToolTrack::GetStaticTypeId() }
		, { UMovieSceneTrack::StaticClass() }
		, ENavigationToolFilterMode::MatchesType
		, FSlateIconFinder::FindIconForClass(UMovieSceneTrack::StaticClass()).GetIcon()
		, LOCTEXT("TrackFilterDisplayName", "Track")
		, LOCTEXT("TrackFilterTooltip", "Track")
		, FNavigationToolFilterCommands::Get().ToggleFilter_Track);
}

FNavigationToolBuiltInFilterParams FNavigationToolBuiltInFilterParams::CreateBindingFilter()
{
	return FNavigationToolBuiltInFilterParams(TEXT("Binding")
		, { UE::Sequencer::NavigationTool::FNavigationToolBinding::GetStaticTypeId()
			, UE::Sequencer::NavigationTool::FNavigationToolActor::GetStaticTypeId()
			, UE::Sequencer::NavigationTool::FNavigationToolComponent::GetStaticTypeId() }
		, { }
		, ENavigationToolFilterMode::MatchesType
		, nullptr
		, LOCTEXT("BindingFilterDisplayName", "Binding")
		, LOCTEXT("BindingFilterTooltip", "Binding")
		, FNavigationToolFilterCommands::Get().ToggleFilter_Binding);
}

FNavigationToolBuiltInFilterParams FNavigationToolBuiltInFilterParams::CreateMarkerFilter()
{
	return FNavigationToolBuiltInFilterParams(TEXT("Marker")
		, { UE::Sequencer::NavigationTool::FNavigationToolMarker::GetStaticTypeId() }
		, { }
		, ENavigationToolFilterMode::MatchesType
		, nullptr
		, LOCTEXT("MarkerFilterDisplayName", "Marker")
		, LOCTEXT("MarkerFilterTooltip", "Marker")
		, FNavigationToolFilterCommands::Get().ToggleFilter_Marker);
}

#undef LOCTEXT_NAMESPACE
