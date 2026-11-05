// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AssetGraph.h"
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
	 * Graph may be null, in which case the asset's own name is returned unresolved. Locking is
	 * the graph's own business -- see IAssetGraph.
	 *
	 * @return the canonical variant's file name if this asset's is a placeholder and a
	 *         non-placeholder canonical exists; otherwise this asset's own name; empty if the
	 *         asset is invalid.
	 */
	FString GetDisplayFileName(
		const TSharedPtr<FIoStoreAssetInfo>& AssetInfo,
		const IAssetGraph* Graph);

	/**
	 * Line thickness for a pak-to-pak edge carrying this many asset references.
	 *
	 * Logarithmic because the real spread makes linear useless: edge weights run from single
	 * digits to hundreds of thousands, so a linear scale draws all but the heaviest few as
	 * invisible hairlines. Log keeps a 1-reference edge visible and the heaviest merely thick
	 * rather than a filled rectangle.
	 *
	 * @return MinContainerEdgeThickness for 0 or fewer, rising to MaxContainerEdgeThickness.
	 */
	float ContainerEdgeThickness(int32 Crossings);

	inline constexpr float MinContainerEdgeThickness = 1.0f;
	inline constexpr float MaxContainerEdgeThickness = 9.0f;

	/**
	 * How far outside the visible rect a curved edge can still show, at this zoom.
	 *
	 * An edge is culled by the bounding box of its endpoints, but the spline bows away from that
	 * chord, so the margin has to cover the bulge or a long curve is dropped with its middle on
	 * screen. The bow is capped at SplineBowCapPixels * zoom and a cubic reaches
	 * SplineBowReach of its control offset, hence the product.
	 *
	 * @return at least MinCullMarginPixels, so a small zoom still tolerates labels and arrowheads.
	 */
	float SplineCullMargin(float ZoomLevel);

	inline constexpr float MinCullMarginPixels = 256.0f;
	inline constexpr float SplineBowCapPixels = 260.0f;

	/** How far DrawConnection pulls each cubic handle from its endpoint toward the control point. */
	inline constexpr float SplineControlPull = 0.6f;

	// Derived, not chosen: a cubic's midpoint lands 3/4 of the control pull off the chord, so the
	// reach and DrawConnection's handles cannot drift apart.
	inline constexpr float SplineBowReach = 0.75f * SplineControlPull;

	/**
	 * Whether an axis-aligned box overlaps the visible rectangle, so a caller can skip work for
	 * what is off screen.
	 *
	 * Draw-element emission has to be bounded by what is on screen rather than by graph size: a
	 * node's outline alone costs ~37 KB of render data against ~2 KB for its box, which at
	 * millions of nodes exhausts memory before a frame finishes. The walk that tests them is
	 * still linear in the graph; it is the emission that had to stop.
	 *
	 * Takes plain coordinates rather than Slate types so it stays testable without a window.
	 * Touching edges count as visible; an empty or inverted visible rect hides everything.
	 *
	 * @param Expand grows the visible rect on all sides, so partly-visible content and anything
	 *        drawn slightly outside a box (labels, arrowheads) is not clipped early.
	 */
	bool IsBoxVisible(
		float BoxLeft, float BoxTop, float BoxRight, float BoxBottom,
		float ViewLeft, float ViewTop, float ViewRight, float ViewBottom,
		float Expand = 0.0f);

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
	 * cannot just be redrawn. AllAssets draws without a selection and still resolves edges
	 * through it, so it rebuilds too -- otherwise changing "Follow:" does nothing in the mode
	 * showing the most edges.
	 *
	 * ContainerDependencies is the exception: its graph collapses a .utoc and its twin into one
	 * node and resolves dependencies without the preference, so the preference provably cannot
	 * change the result and a rebuild there is a multi-second no-op.
	 *
	 * @return SelectedAsset whenever there is a selection; WholeGraph for AllAssets with nothing
	 *         selected; None for SelectedAssetDependencies with no selection, where there is
	 *         nothing on screen to rebuild, and for ContainerDependencies, where a rebuild could
	 *         not change anything.
	 */
	EVariantRefresh DecideVariantRefresh(bool bHasSelection, EGraphViewMode ViewMode);
}
