// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinkedStatesOverlayUtils.h"

#include "StateTreeEditorData.h"
#include "StateTreeState.h"
#include "StateTreeViewModel.h"
#include "Math/NumericLimits.h"
#include "Widgets/Layout/SBox.h"

namespace UE::StateTree::Editor::Private
{

bool BuildLinkedStatesCache(
	FStateTreeViewModel& ViewModel,
	TArray<FGuid>& OutLinkedIDs,
	TMap<FGuid, int32>& OutHierarchyOrder,
	int32& OutSelectedMin,
	int32& OutSelectedMax)
{
	OutLinkedIDs.Reset();
	OutHierarchyOrder.Reset();
	OutSelectedMin = 0;
	OutSelectedMax = 0;

	const UStateTreeEditorData* EditorData = ViewModel.GetStateTreeEditorData();
	if (!EditorData)
	{
		return false;
	}

	TArray<UStateTreeState*> SelectedStates;
	ViewModel.GetSelectedStates(SelectedStates);

	for (const UStateTreeState* State : SelectedStates)
	{
		TArray<FGuid> LinkingIn, LinkedOut;
		ViewModel.GetLinkStates(State->ID, LinkingIn, LinkedOut);
		for (const FGuid& ID : LinkingIn)
		{
			OutLinkedIDs.AddUnique(ID);
		}
		for (const FGuid& ID : LinkedOut)
		{
			OutLinkedIDs.AddUnique(ID);
		}
	}

	if (OutLinkedIDs.IsEmpty())
	{
		return false;
	}

	int32 OrderIndex = 0;
	EditorData->VisitHierarchy([&OutHierarchyOrder, &OrderIndex](UStateTreeState& State, UStateTreeState* /*ParentState*/)
	{
		OutHierarchyOrder.Add(State.ID, OrderIndex++);
		return EStateTreeVisitor::Continue;
	});

	OutSelectedMin = TNumericLimits<int32>::Max();
	OutSelectedMax = TNumericLimits<int32>::Min();
	for (const UStateTreeState* State : SelectedStates)
	{
		if (const int32* Index = OutHierarchyOrder.Find(State->ID))
		{
			OutSelectedMin = FMath::Min(OutSelectedMin, *Index);
			OutSelectedMax = FMath::Max(OutSelectedMax, *Index);
		}
	}

	return true;
}

void RebuildOverlaySections(
	TConstArrayView<FGuid> LinkedIDs,
	const TMap<FGuid, int32>& HierarchyOrder,
	int32 SelectedMin,
	int32 SelectedMax,
	TFunctionRef<TOptional<bool>(FGuid)> IsVisible,
	TSharedRef<SBox> TopContainer,
	TSharedRef<SBox> BottomContainer)
{
	bool bShowTop = false;
	bool bShowBottom = false;
	for (const FGuid& LinkedID : LinkedIDs)
	{
		const int32* LinkedIndex = HierarchyOrder.Find(LinkedID);
		if (!LinkedIndex)
		{
			continue;
		}

		if (*LinkedIndex < SelectedMin)
		{
			bShowTop = bShowTop || !IsVisible(LinkedID).Get(true);
		}

		if (*LinkedIndex > SelectedMax)
		{
			bShowBottom = bShowBottom || !IsVisible(LinkedID).Get(true);
		}
	}

	TopContainer->SetVisibility(bShowTop ? EVisibility::Visible : EVisibility::Hidden);
	BottomContainer->SetVisibility(bShowBottom ? EVisibility::Visible : EVisibility::Hidden);
}

} // namespace UE::StateTree::Editor::Private
