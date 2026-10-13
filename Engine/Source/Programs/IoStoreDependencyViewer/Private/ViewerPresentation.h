// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IoStoreLoader.h"

/**
 * Presentation decisions for the viewer UI, deliberately outside Slate.
 *
 * These were static members of SIoStoreDependencyViewer. None of them touched a widget, but
 * living inside one meant no harness could reach them: the program has unit suites for the
 * loader, the asset collection and crypto, and had none for any UI decision. Both UI bugs found
 * in the CL 58687432 review were in glue like this. -TestViewModelUnit covers what is here.
 */
namespace IoStoreViewer
{
	/** What the graph panel is currently showing. */
	enum class EGraphViewMode
	{
		SelectedAssetDependencies,
		AllAssets,
		ContainerDependencies
	};

	/** What has to be rebuilt after the container-variant preference changes. */
	enum class EVariantRefresh
	{
		/** Nothing: the current view resolves no dependency edges through the preference. */
		None,
		/** The info panel and the selected asset's graph. */
		SelectedAsset,
		/** The whole graph, which draws without a selection. */
		WholeGraph
	};

	/**
	 * Name to show for an asset, preferring the canonical variant's name when this asset's own
	 * is a placeholder.
	 *
	 * Returns by value, never a reference into PackageIdToAsset: a load in flight can rehash or
	 * Empty() that map. PackageIdToAsset may be null, and the caller must hold the loader's
	 * DataLock for the lifetime of the call when it is not.
	 *
	 * @return the canonical variant's file name if this asset's is a placeholder and a
	 *         non-placeholder canonical exists; otherwise this asset's own name; empty if the
	 *         asset is invalid.
	 */
	FString GetDisplayFileName(
		const TSharedPtr<FIoStoreAssetInfo>& AssetInfo,
		const TMap<FPackageId, TSharedPtr<FIoStoreAssetInfo>>* PackageIdToAsset);

	/**
	 * Tint for an asset's container variant. Matches the graph panel's node colours so the tree
	 * and the lists read as one scheme.
	 *
	 * @return neutral grey for an invalid asset, otherwise the on-demand or resident tint.
	 */
	FLinearColor GetContainerVariantColor(const TSharedPtr<FIoStoreAssetInfo>& AssetInfo);

	/**
	 * What to rebuild when the container-variant preference changes.
	 *
	 * The dependency and referencer lists resolve every row through the preference, so they
	 * cannot just be redrawn. AllAssets and ContainerDependencies draw without a selection and
	 * still resolve edges through it, so they rebuild too -- otherwise changing "Follow:" does
	 * nothing in exactly the modes showing the most edges.
	 *
	 * @return SelectedAsset whenever there is a selection; WholeGraph for a selection-free mode
	 *         with nothing selected; None only for SelectedAssetDependencies with no selection,
	 *         where there is nothing on screen to rebuild.
	 */
	EVariantRefresh DecideVariantRefresh(bool bHasSelection, EGraphViewMode ViewMode);
}
