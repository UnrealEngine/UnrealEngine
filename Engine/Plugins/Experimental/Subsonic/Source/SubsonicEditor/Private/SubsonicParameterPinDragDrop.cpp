// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicParameterPinDragDrop.h"

#include "IPropertyUtilities.h"
#include "K2Node_SubsonicParameterNodeBase.h"
#include "Math/UnrealMathUtility.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "SubsonicParameterPinDragDrop"


namespace UE::Subsonic::Editor
{
	namespace ParameterPinDragDropPrivate
	{
		// Resolves the index a dropped row should land at given the row it was dropped onto and the
		// drop zone. The downshift on move-down compensates for the source's own removal from the
		// array. Mirrors the engine's FBlueprintGraphArgumentDragDropHandler math.
		int32 ComputeNewIndex(int32 OriginalIndex, int32 OntoIndex, EItemDropZone DropZone)
		{
			int32 NewIndex = OntoIndex;
			if (DropZone == EItemDropZone::BelowItem)
			{
				++NewIndex;
			}
			if (OriginalIndex < NewIndex)
			{
				--NewIndex;
			}
			return FMath::Max(0, NewIndex);
		}
	} // namespace ParameterPinDragDropPrivate

	FSubsonicParameterPinDragDropOp::FSubsonicParameterPinDragDropOp(UK2Node_SubsonicParameterNodeBase* InTargetNode, FName InParameterName)
		: TargetNode(InTargetNode)
		, ParameterName(InParameterName)
	{
		MouseCursor = EMouseCursor::GrabHandClosed;
	}

	void FSubsonicParameterPinDragDropOp::Init()
	{
		SetValidTarget(false);
		SetupDefaults();
		Construct();
	}

	void FSubsonicParameterPinDragDropOp::SetValidTarget(bool bIsValidTarget)
	{
		FFormatNamedArguments Args;
		Args.Add(TEXT("Name"), FText::FromName(ParameterName));
		if (bIsValidTarget)
		{
			CurrentHoverText = FText::Format(LOCTEXT("MoveParameterHere", "Move '{Name}' Here"), Args);
			CurrentIconBrush = FAppStyle::Get().GetBrush("Graph.ConnectorFeedback.OK");
		}
		else
		{
			CurrentHoverText = FText::Format(LOCTEXT("CannotMoveParameterHere", "Cannot Move '{Name}' Here"), Args);
			CurrentIconBrush = FAppStyle::Get().GetBrush("Graph.ConnectorFeedback.Error");
		}
	}

	FSubsonicParameterPinDragDropHandler::FSubsonicParameterPinDragDropHandler(
		TWeakObjectPtr<UK2Node_SubsonicParameterNodeBase> InNodeWeak,
		FName InParameterName,
		TWeakPtr<IPropertyUtilities> InPropertyUtilitiesWeak)
		: NodeWeak(InNodeWeak)
		, ParameterName(InParameterName)
		, PropertyUtilitiesWeak(InPropertyUtilitiesWeak)
	{
	}

	bool FSubsonicParameterPinDragDropHandler::AcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone) const
	{
		FName SourceName;
		int32 OriginalIndex = INDEX_NONE;
		int32 NewIndex = INDEX_NONE;
		if (!ResolveMove(DragDropEvent, DropZone, SourceName, OriginalIndex, NewIndex))
		{
			return false;
		}

		const FScopedTransaction Transaction(LOCTEXT("ReorderParameterPin", "Reorder Subsonic Parameter Pin"));
		NodeWeak->MoveParameterPin(SourceName, NewIndex - OriginalIndex);

		// Force-rebuild the layout so the per-parameter rows pick up the new order. Without this, the
		// node's pins reorder but the Details panel rows stay stale until the node is reselected.
		if (TSharedPtr<IPropertyUtilities> Utils = PropertyUtilitiesWeak.Pin())
		{
			Utils->RequestForceRefresh();
		}
		return true;
	}

	TOptional<EItemDropZone> FSubsonicParameterPinDragDropHandler::CanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone) const
	{
		// OntoItem isn't meaningful for a reorder -- collapse to AboveItem so the indicator picks one of
		// the two valid zones.
		const EItemDropZone Resolved = (DropZone == EItemDropZone::BelowItem) ? EItemDropZone::BelowItem : EItemDropZone::AboveItem;

		FName SourceName;
		int32 OriginalIndex = INDEX_NONE;
		int32 NewIndex = INDEX_NONE;
		if (!ResolveMove(DragDropEvent, Resolved, SourceName, OriginalIndex, NewIndex))
		{
			return TOptional<EItemDropZone>();
		}

		if (const TSharedPtr<FSubsonicParameterPinDragDropOp> DragOp = DragDropEvent.GetOperationAs<FSubsonicParameterPinDragDropOp>())
		{
			DragOp->SetValidTarget(true);
		}
		return Resolved;
	}

	TSharedPtr<FDragDropOperation> FSubsonicParameterPinDragDropHandler::CreateDragDropOperation() const
	{
		TSharedPtr<FSubsonicParameterPinDragDropOp> DragOp = MakeShared<FSubsonicParameterPinDragDropOp>(NodeWeak.Get(), ParameterName);
		DragOp->Init();
		return DragOp;
	}

	bool FSubsonicParameterPinDragDropHandler::ResolveMove(
		const FDragDropEvent& DragDropEvent,
		EItemDropZone DropZone,
		FName& OutSourceName,
		int32& OutOriginalIndex,
		int32& OutNewIndex) const
	{
		const TSharedPtr<FSubsonicParameterPinDragDropOp> DragOp = DragDropEvent.GetOperationAs<FSubsonicParameterPinDragDropOp>();
		UK2Node_SubsonicParameterNodeBase* Node = NodeWeak.Get();
		if (!DragOp.IsValid() || !Node || DragOp->GetTargetNode() != Node)
		{
			return false;
		}

		OutSourceName = DragOp->GetParameterName();
		OutOriginalIndex = Node->ActiveParameterPinNames.IndexOfByKey(OutSourceName);
		const int32 OntoIndex = Node->ActiveParameterPinNames.IndexOfByKey(ParameterName);
		if (OutOriginalIndex == INDEX_NONE || OntoIndex == INDEX_NONE)
		{
			return false;
		}

		OutNewIndex = ParameterPinDragDropPrivate::ComputeNewIndex(OutOriginalIndex, OntoIndex, DropZone);
		return OutNewIndex != OutOriginalIndex
			&& OutNewIndex >= 0
			&& OutNewIndex < Node->ActiveParameterPinNames.Num();
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
