// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "DragAndDrop/DecoratedDragDropOp.h"
#include "IDetailDragDropHandler.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

class IPropertyUtilities;

namespace UE::Subsonic::Editor
{
	class UK2Node_SubsonicParameterNodeBase;

	// Drag-and-drop operation carrying the node that owns a per-parameter pin row plus the parameter
	// name being reordered. Lives across a drag session.
	class FSubsonicParameterPinDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FSubsonicParameterPinDragDropOp, FDecoratedDragDropOp);

		FSubsonicParameterPinDragDropOp(UK2Node_SubsonicParameterNodeBase* InTargetNode, FName InParameterName);

		FName GetParameterName() const { return ParameterName; }
		UK2Node_SubsonicParameterNodeBase* GetTargetNode() const { return TargetNode.Get(); }

		// Builds the cursor decorator. Separate from the constructor because it needs a shared
		// reference to the operation.
		void Init();

		// Swaps the decorator between the OK and Error brushes / hover text.
		void SetValidTarget(bool bIsValidTarget);

	private:
		TWeakObjectPtr<UK2Node_SubsonicParameterNodeBase> TargetNode;
		FName ParameterName;
	};

	// Drag-and-drop handler for a single per-parameter pin row. Both source (the user grabs the
	// auto-rendered handle widget) and target (drop above/below another active row to reorder).
	class FSubsonicParameterPinDragDropHandler : public IDetailDragDropHandler
	{
	public:
		FSubsonicParameterPinDragDropHandler(
			TWeakObjectPtr<UK2Node_SubsonicParameterNodeBase> InNodeWeak,
			FName InParameterName,
			TWeakPtr<IPropertyUtilities> InPropertyUtilitiesWeak);

		//~ Begin IDetailDragDropHandler Interface
		virtual bool AcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone) const override;
		virtual TOptional<EItemDropZone> CanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone) const override;
		virtual TSharedPtr<FDragDropOperation> CreateDragDropOperation() const override;
		virtual bool UseHandleWidget() const override { return true; }
		//~ End IDetailDragDropHandler Interface

	private:
		bool ResolveMove(
			const FDragDropEvent& DragDropEvent,
			EItemDropZone DropZone,
			FName& OutSourceName,
			int32& OutOriginalIndex,
			int32& OutNewIndex) const;

		TWeakObjectPtr<UK2Node_SubsonicParameterNodeBase> NodeWeak;
		FName ParameterName;
		TWeakPtr<IPropertyUtilities> PropertyUtilitiesWeak;
	};
} // namespace UE::Subsonic::Editor
