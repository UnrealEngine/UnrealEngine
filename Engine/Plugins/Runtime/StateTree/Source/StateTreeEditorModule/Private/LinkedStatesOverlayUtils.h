// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class FStateTreeViewModel;
class SBox;

namespace UE::StateTree::Editor::Private
{

/**
 * Collects linked state IDs for the current selection and builds a depth-first hierarchy order.
 * Returns false if EditorData is unavailable or no linked states exist for the selection.
 * On success, all four out-parameters are populated and ready for RebuildOverlaySections.
 */
bool BuildLinkedStatesCache(
	FStateTreeViewModel& ViewModel,
	TArray<FGuid>& OutLinkedIDs,
	TMap<FGuid, int32>& OutHierarchyOrder,
	int32& OutSelectedMin,
	int32& OutSelectedMax);

/**
 * Shows or hides TopContainer / BottomContainer depending on whether any linked state
 * lies outside the currently visible scroll viewport.
 * IsVisible returns an empty optional when the state is absent from the filtered view
 * (treated as visible, so the badge is suppressed for filtered-out states).
 */
void RebuildOverlaySections(
	TConstArrayView<FGuid> LinkedIDs,
	const TMap<FGuid, int32>& HierarchyOrder,
	int32 SelectedMin,
	int32 SelectedMax,
	TFunctionRef<TOptional<bool>(FGuid)> IsVisible,
	TSharedRef<SBox> TopContainer,
	TSharedRef<SBox> BottomContainer);

} // namespace UE::StateTree::Editor::Private
