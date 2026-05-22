// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "UAF/AbstractSkeleton/Sets/SSetBinding.h"

namespace UE::UAF::Editor
{
	class FSetCollectionEditor_SetDragDropOp : public FDecoratedDragDropOp
	{
	public:
		enum class EOperation : uint8
		{
			None,
			Reparent,
			Bind
		};
		
		DRAG_DROP_OPERATOR_TYPE(FSetCollectionEditor_SetDragDropOp, FDecoratedDragDropOp)

		static TSharedRef<FSetCollectionEditor_SetDragDropOp> New(TArray<FUAFSet>&& InSets);

		virtual void Construct() override;

		TSharedPtr<SWidget> GetDefaultDecorator() const override;

		void SetOperation(const EOperation InOperation, const FName InOperationSetName);
		void ClearOperation();

		const TArray<FUAFSet>& GetDraggedSets() const;
		
	private:
		TArray<FUAFSet> Sets;

		EOperation Operation = EOperation::None;
		FName OperationSetName;

		FText CachedSetsText;
	};

	class FSetBindingEditor_SetDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FSetBindingEditor_SetDragDropOp, FDecoratedDragDropOp)

		static TSharedRef<FSetBindingEditor_SetDragDropOp> New(FUAFSetGuid SetGuid, FName SetName);

		TSharedPtr<SWidget> GetDefaultDecorator() const override;

		void SetHoveredLabel(const FName InLabel)
		{
			HoveredLabel = InLabel;
		}

		FUAFSetGuid SetGuid;
		FName SetName;
		
	private:
		FName HoveredLabel;
	};
}