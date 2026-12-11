// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

/**
 * Where to draw the stop markers of a color gradient editor so that every stop stays visible and clickable.
 *
 * Pure layout with no Slate in it so it can be unit tested (see Tests/ColorGradientStopLayoutTests.cpp).
 * A stop's real time never changes because of this layout: only where its marker is drawn and hit-tested.
 *
 * All distances are in Slate units along the color bar: time "ViewMin" is at X = 0 and "ViewMax" is at X = BarWidth.
 */
namespace UE::ColorGradientEditor
{
	/** Half the width of an unselected marker (the marker is 9 units wide). */
	inline constexpr float StopLayoutHalfWidth = 4.5f;
	/** Distance between neighboring markers that are stacked or shifted (they partly overlap). */
	inline constexpr float StopLayoutFan = 4.0f;
	/** Distance from the selected marker's center to the first shifted marker's center (clears the selected marker's edge). */
	inline constexpr float StopLayoutShift = 13.0f;
	/** After this many steps further markers stack on the last slot instead of spreading further. */
	inline constexpr int32 StopLayoutMaxFan = 5;
	/** Draw order of the selected stop. Always on top. */
	inline constexpr int32 StopLayoutSelectedZ = 30;

	struct FStopLayoutInput
	{
		/** Which row the stop is in. Only stops in the same row affect each other. 0 = color (upper) row, 1 = opacity (lower) row. */
		int32 Row = 0;
		/** Position of the stop's true time along the bar. */
		double X = 0.0;
		/** Position in the stop list. Breaks ties between stops at the same X. */
		int32 Order = 0;
	};

	struct FStopLayoutResult
	{
		/** How far to move the marker's center away from its true X. */
		double Dx = 0.0;
		/** Draw and hit-test order. Higher is on top. */
		int32 Z = 0;
	};

	/**
	 * Lays out the markers of all stops.
	 *
	 * @param Stops          The stops, in any order.
	 * @param SelectedIndex  Index into Stops of the selected stop, or INDEX_NONE.
	 * @param BarWidth       Width of the color bar.
	 * @return               One result per entry in Stops, in the same order.
	 */
	TArray<FStopLayoutResult> LayoutStopMarkers(TConstArrayView<FStopLayoutInput> Stops, int32 SelectedIndex, double BarWidth);
}
