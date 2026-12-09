// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/StringFwd.h"
#include "Containers/UnrealString.h"

namespace UE::Editor::DataStorage
{
	/**
	 * Appends the natural-order encoding of Label to Out
	 *
	 * Unlike BuildNaturalSortKey, this does NOT include the trailing 0x00 separator + raw-label tiebreak
	 * suffix, so it's cheap to build on the stack for callers that only need the natural-order portion
	 */
	TEDSOUTLINER_API void AppendNaturalSortKey(FStringBuilderBase& Out, FStringView Label);

	/**
	 * Builds a byte-sortable natural-order key from a label string.
	 *
	 * The returned FString has the property that byte-wise lexicographic comparison produces natural ordering (e.g. "Actor2" sorts before "Actor10"). 
	 * This makes the key safe to use both as a HybridSort prefix (via TSortStringView) and in the Compare() tiebreaker, guaranteeing the two paths agree.
	 *
	 */
	TEDSOUTLINER_API FString BuildNaturalSortKey(FStringView Label);

	/**
	 * Byte-wise compare of two BuildNaturalSortKey outputs. Unlike FString::Compare and
	 * FStringView::Compare (both null-terminated via Strcmp/Strncmp),
	 * this respects the full string length and correctly handles the embedded 0x0000 TCHARs emitted by BuildNaturalSortKey (hi-bytes of the length/zeros fields).
	 *
	 * Returns <0 if A sorts before B, >0 if after, 0 if equal. 
	 * On prefix-equal inputs, the shorter key sorts first, matching UE::ComparisonUtility::CompareNaturalOrder.
	 */
	TEDSOUTLINER_API int32 CompareNaturalSortKeys(FStringView A, FStringView B);
}
