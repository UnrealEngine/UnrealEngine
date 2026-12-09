// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"

class UStateTreeState;

/**
 * The State Graph's layout, ported from the design's layout.js (sgAlignLayout, with a layered pass standing in for
 * ELK). Containment is the hierarchy: a state with children is a box around them, recursively, Root included.
 * Siblings go into columns by transition flow (longest-path layers over the transitions between their subtrees),
 * stacked in rows within a column, then snapped to common row baselines and column positions on an 8-unit grid,
 * and containers are sized bottom-up.
 *
 * Holding still across an edit: given the last accepted placements, surviving siblings keep their columns and rows
 * and each added or reparented child gets a new column on the right. Only a fresh layout (Arrange) lays out from
 * scratch. UUAFSandboxStateTreeUXGraph keeps the placements, and skips layout entirely when the hierarchy is unchanged.
 */
namespace UE::UAF::StateTreeUX::GraphLayout
{
	struct FCard
	{
		FVector2D Position = FVector2D::ZeroVector;
		FVector2D Size = FVector2D::ZeroVector;
		bool bContainer = false;
		int32 Depth = 0;

		/** Where the align pass put this card among its siblings, so a structural edit can keep it there. */
		int32 Column = 0;
		int32 Row = 0;
	};

	/** Where one state sat in the last accepted layout: what an incremental layout holds still. */
	struct FPlacement
	{
		/** Invalid for a top-level state. */
		FGuid ParentID;
		int32 Column = 0;
		int32 Row = 0;
	};

	// Card metrics from the design (graph units)
	inline constexpr double LeafMinWidth = 136.0;
	inline constexpr double LeafHeight = 112.0;
	inline constexpr double LeafHeaderHeight = 80.0;
	inline constexpr double ContainerHeaderHeight = 68.0;

	// Spacing from layout.js: everything lands on an 8-unit grid; 64 of padding inside a group (and below its header),
	// 96 between columns and 80 between rows, so a corridor has room for a wire, its pips and its chevrons
	inline constexpr double Grid = 8.0;
	inline constexpr double LayoutPad = 64.0;
	inline constexpr double ColumnGap = 96.0;
	inline constexpr double RowGap = 80.0;
	inline constexpr double GroupMinWidth = 260.0;
	inline constexpr double GroupMinHeight = 180.0;

	/** Rounds up to the layout grid, as layout.js's snap() does. */
	double Snap(double Value);

	/** A container's header bar or a leaf's: the ports sit on it. */
	double GetHeaderHeight(bool bContainer);

	/** A leaf card is as wide as its name needs, never narrower than LeafMinWidth, on the grid. */
	double GetLeafWidth(const UStateTreeState& State);

	/** Whether the state draws as a container (it has at least one child). */
	bool HasChildren(const UStateTreeState& State);

	/** A fresh layout of the whole hierarchy. */
	TMap<const UStateTreeState*, FCard> Compute(TConstArrayView<UStateTreeState*> Roots);

	/**
	 * An incremental layout when Previous is given (keyed by state ID): sibling sets that existed keep their columns
	 * and rows, and additions get new columns on the right. Sibling sets with no history are laid out fresh.
	 */
	TMap<const UStateTreeState*, FCard> Compute(TConstArrayView<UStateTreeState*> Roots, const TMap<FGuid, FPlacement>* Previous);
}
