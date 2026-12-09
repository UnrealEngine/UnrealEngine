// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/ViewModels/Navigation/ProvenanceNavigationViewModel.h"

#include "Internationalization/Internationalization.h"

#define LOCTEXT_NAMESPACE "ProvenanceNavigation"

namespace UE::AssetProvenanceUI::ProvenanceNavigationViewModelDetail
{
/** @return The crumb titles joined by separators, root first. */
static FText JoinCrumbs(const FProvenanceLocation& InLocation)
{
	TArray<FText> Titles;
	Titles.Reserve(InLocation.Crumbs.Num());
	for (const FProvenanceCrumb& Crumb : InLocation.Crumbs)
	{
		Titles.Add(Crumb.Title);
	}

	return FText::Join(LOCTEXT("CrumbSeparator", " \u203A "), Titles);
}
}

namespace UE::AssetProvenanceUI
{
FProvenanceNavigationViewModel::FProvenanceNavigationViewModel(FProvenanceCrumb InRoot)
{
	FProvenanceLocation& Root = History.AddDefaulted_GetRef();
	Root.Id = NextLocationId++;
	Root.Crumbs.Add(MoveTemp(InRoot));
}

int32 FProvenanceNavigationViewModel::GetCurrentLocationId() const
{
	return GetCurrentLocation().Id;
}

bool FProvenanceNavigationViewModel::IsLocationInHistory(int32 InLocationId) const
{
	return History.ContainsByPredicate([InLocationId](const FProvenanceLocation& InLocation)
	{
		return InLocation.Id == InLocationId;
	});
}

TConstArrayView<FProvenanceCrumb> FProvenanceNavigationViewModel::GetCrumbs() const
{
	return GetCurrentLocation().Crumbs;
}

int32 FProvenanceNavigationViewModel::GetCurrentManifestIndex() const
{
	return GetCurrentLocation().Crumbs.Last().ManifestIndex;
}

bool FProvenanceNavigationViewModel::CanNavigateInto(int32 InManifestIndex, FText* OutReason) const
{
	if (InManifestIndex == INDEX_NONE)
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("NoManifest", "This ingredient carries no provenance of its own.");
		}
		return false;
	}

	const bool bIsOnPath = GetCurrentLocation().Crumbs.ContainsByPredicate([InManifestIndex](const FProvenanceCrumb& InCrumb)
	{
		return InCrumb.ManifestIndex == InManifestIndex;
	});
	if (bIsOnPath)
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("AlreadyOnPath", "This provenance is already on the path above.");
		}
		return false;
	}

	return true;
}

void FProvenanceNavigationViewModel::NavigateInto(int32 InManifestIndex, FText InTitle)
{
	if (!CanNavigateInto(InManifestIndex))
	{
		return;
	}

	TArray<FProvenanceCrumb> Crumbs = GetCurrentLocation().Crumbs;
	Crumbs.Add(FProvenanceCrumb{ InManifestIndex, MoveTemp(InTitle) });
	PushLocation(MoveTemp(Crumbs));
}

bool FProvenanceNavigationViewModel::CanNavigateToCrumb(int32 InCrumbIndex) const
{
	const TArray<FProvenanceCrumb>& Crumbs = GetCurrentLocation().Crumbs;
	return Crumbs.IsValidIndex(InCrumbIndex) && InCrumbIndex != Crumbs.Num() - 1;
}

void FProvenanceNavigationViewModel::NavigateToCrumb(int32 InCrumbIndex)
{
	if (!CanNavigateToCrumb(InCrumbIndex))
	{
		return;
	}

	TArray<FProvenanceCrumb> Crumbs = GetCurrentLocation().Crumbs;
	Crumbs.SetNum(InCrumbIndex + 1);
	PushLocation(MoveTemp(Crumbs));
}

bool FProvenanceNavigationViewModel::CanGoBack() const
{
	return HistoryIndex > 0;
}

void FProvenanceNavigationViewModel::GoBack()
{
	if (!CanGoBack())
	{
		return;
	}

	--HistoryIndex;
	OnLocationChangedDelegate.Broadcast();
}

bool FProvenanceNavigationViewModel::CanGoForward() const
{
	return HistoryIndex < History.Num() - 1;
}

void FProvenanceNavigationViewModel::GoForward()
{
	if (!CanGoForward())
	{
		return;
	}

	++HistoryIndex;
	OnLocationChangedDelegate.Broadcast();
}

FText FProvenanceNavigationViewModel::GetBackTooltip() const
{
	if (!CanGoBack())
	{
		return LOCTEXT("NothingToGoBackTo", "Nothing to go back to: this is the first provenance viewed in this window.");
	}

	return FText::Format(LOCTEXT("BackTo", "Back to {0}"), ProvenanceNavigationViewModelDetail::JoinCrumbs(History[HistoryIndex - 1]));
}

FText FProvenanceNavigationViewModel::GetForwardTooltip() const
{
	if (!CanGoForward())
	{
		return LOCTEXT("NothingToGoForwardTo", "Nothing to go forward to: this is the most recent provenance viewed.");
	}

	return FText::Format(LOCTEXT("ForwardTo", "Forward to {0}"), ProvenanceNavigationViewModelDetail::JoinCrumbs(History[HistoryIndex + 1]));
}

FText FProvenanceNavigationViewModel::GetCrumbTooltip(int32 InCrumbIndex) const
{
	const TArray<FProvenanceCrumb>& Crumbs = GetCurrentLocation().Crumbs;
	if (!Crumbs.IsValidIndex(InCrumbIndex))
	{
		return FText::GetEmpty();
	}

	const FText& Title = Crumbs[InCrumbIndex].Title;
	return InCrumbIndex == Crumbs.Num() - 1
		? FText::Format(LOCTEXT("CurrentCrumbTooltip", "You are currently viewing the provenance of {0}."), Title)
		: FText::Format(LOCTEXT("CrumbTooltip", "Click to view the provenance of {0}."), Title);
}

void FProvenanceNavigationViewModel::PushLocation(TArray<FProvenanceCrumb> InCrumbs)
{
	FProvenanceLocation Location;
	Location.Id = NextLocationId++;
	Location.Crumbs = MoveTemp(InCrumbs);

	History.SetNum(HistoryIndex + 1);
	History.Add(MoveTemp(Location));
	HistoryIndex = History.Num() - 1;
	OnLocationChangedDelegate.Broadcast();
}
}

#undef LOCTEXT_NAMESPACE
