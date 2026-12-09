// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Delegates/Delegate.h"
#include "ProvenanceLineage/ViewModels/Navigation/ProvenanceCrumb.h"
#include "Templates/UnrealTemplate.h"

namespace UE::AssetProvenanceUI
{
/**
 * Owns which manifest the provenance viewer displays, the path that led to it, and the back / forward history of
 * visited paths. Every navigation is a new history entry and drops the entries ahead of the current one.
 */
class FProvenanceNavigationViewModel : public FNoncopyable
{
public:

	/** Starts at a path holding only InRoot, with nothing to go back or forward to. */
	explicit FProvenanceNavigationViewModel(FProvenanceCrumb InRoot);

	/** Identifies the displayed history entry. Each navigation creates an entry with a new identifier; Back and Forward return to existing ones. */
	int32 GetCurrentLocationId() const;

	/** Whether Back or Forward can still reach the history entry InLocationId identifies, or it is displayed. */
	bool IsLocationInHistory(int32 InLocationId) const;

	/** The displayed path, root first. Never empty. */
	TConstArrayView<FProvenanceCrumb> GetCrumbs() const;

	/** The manifest at the end of GetCrumbs. */
	int32 GetCurrentManifestIndex() const;

	/** False for INDEX_NONE and for a manifest already on the displayed path. */
	bool CanNavigateInto(int32 InManifestIndex, FText* OutReason = nullptr) const;

	/** Displays the current path extended by InManifestIndex. */
	void NavigateInto(int32 InManifestIndex, FText InTitle);

	/** False for the last crumb and for an index naming no crumb. */
	bool CanNavigateToCrumb(int32 InCrumbIndex) const;

	/** Displays the current path cut after the crumb at InCrumbIndex. */
	void NavigateToCrumb(int32 InCrumbIndex);

	bool CanGoBack() const;

	/** Displays the previously visited path. */
	void GoBack();

	bool CanGoForward() const;

	/** Displays the path GoBack left. */
	void GoForward();

	/** "Back to A > B", or why there is nothing to go back to. */
	FText GetBackTooltip() const;

	/** "Forward to A > B", or why there is nothing to go forward to. */
	FText GetForwardTooltip() const;

	/** What clicking the crumb at InCrumbIndex does. Empty for an index naming no crumb. */
	FText GetCrumbTooltip(int32 InCrumbIndex) const;

	/** Broadcast after every change of the displayed path. */
	FSimpleMulticastDelegate& OnLocationChanged() { return OnLocationChangedDelegate; }

private:

	/** Visited paths, oldest first. Never empty. */
	TArray<FProvenanceLocation> History;

	/** The displayed entry of History. */
	int32 HistoryIndex = 0;

	/** The identifier the next history entry receives. */
	int32 NextLocationId = 0;

	FSimpleMulticastDelegate OnLocationChangedDelegate;

	const FProvenanceLocation& GetCurrentLocation() const { return History[HistoryIndex]; }

	/** Drops the entries after HistoryIndex, appends a new entry showing InCrumbs, makes it current and broadcasts. */
	void PushLocation(TArray<FProvenanceCrumb> InCrumbs);
};
}
