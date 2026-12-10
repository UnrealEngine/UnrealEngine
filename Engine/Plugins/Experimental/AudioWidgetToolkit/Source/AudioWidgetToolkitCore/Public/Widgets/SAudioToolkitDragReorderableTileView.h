// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Input/CursorReply.h"
#include "Input/DragAndDrop.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Layout/Geometry.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STileView.h"

#define UE_API AUDIOWIDGETTOOLKITCORE_API

namespace UE::Audio::WidgetToolkit
{
	// Draws the vertical line that shows where a dragged tile would land, at the tile's left, center or right edge.
	UE_API int32 DrawTileDropIndicator(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, EHorizontalAlignment InHorizontalAlignment);

	template <typename DragDropOperationT>
	class SAudioToolkitDragReorderableTileView;

	/**
	 * An item dragged from a tile view. Curiously recurring, so FDragDropOperation's type checks can tell the operations apart.
	 */
	template <typename ItemT, typename DragDropOperationT>
	class TAudioToolkitTileDragDropOperation : public FDragDropOperation
	{
	public:
		using ItemType = ItemT;
		using STileViewType = SAudioToolkitDragReorderableTileView<DragDropOperationT>;

		explicit TAudioToolkitTileDragDropOperation(const TSharedRef<STileViewType>& InSourceTileView)
			: WeakSourceTileView(InSourceTileView)
		{
		}

		virtual const ItemType& GetItem() const = 0;

		TSharedPtr<STileViewType> GetSourceTileView() const
		{
			return WeakSourceTileView.Pin();
		}

		// FDragDropOperation interface overrides
		virtual FCursorReply OnCursorQuery() override
		{
			return FCursorReply::Cursor(EMouseCursor::GrabHand);
		}

	private:
		const TWeakPtr<STileViewType> WeakSourceTileView;
	};

	template <typename T>
	concept CAudioToolkitTileDragDropOperation = requires { typename T::ItemType; };

	/**
	 * A tile view whose tiles can be dragged to reorder them, or onto its linked tile view to move them there; drags from
	 * any other view are refused. An empty tile view takes a drop anywhere. Reordering and showing an item are the owner's
	 * to apply, through the delegates; the tile view only reports them, then reports the drop finished.
	 */
	template <typename DragDropOperationT>
	class SAudioToolkitDragReorderableTileView : public STileView<typename DragDropOperationT::ItemType>
	{
	public:
		using Base = STileView<typename DragDropOperationT::ItemType>;
		using ItemType = typename DragDropOperationT::ItemType;

		DECLARE_DELEGATE_TwoParams(FOnSetShowItem, const ItemType& /*InItem*/, bool /*bInShow*/);
		DECLARE_DELEGATE_ThreeParams(FOnReorderItems, const ItemType& /*InItemDroppedOnto*/, bool /*bInInsertAfter*/, const ItemType& /*InDraggedItem*/);

		// InOnDropFinished fires once a drop reported through the other two delegates is complete, so the owner can take
		// the drop as one edit.
		void Construct(const typename Base::FArguments& InArgs, const FOnSetShowItem& InOnSetShowItem, const FOnReorderItems& InOnReorderItems, const FSimpleDelegate& InOnDropFinished)
		{
			Base::Construct(InArgs);

			OnSetShowItem = InOnSetShowItem;
			OnReorderItems = InOnReorderItems;
			OnDropFinished = InOnDropFinished;
		}

		// Links two views both ways: each takes drops only from itself and the other.
		static void LinkTileViews(const TSharedRef<SAudioToolkitDragReorderableTileView>& InTileView, const TSharedRef<SAudioToolkitDragReorderableTileView>& InOtherTileView)
		{
			InTileView->WeakLinkedTileView = InOtherTileView;
			InOtherTileView->WeakLinkedTileView = InTileView;
		}

		// The operation for the selected tile, or null when none is selected.
		virtual TSharedPtr<DragDropOperationT> CreateDragDropOperation() = 0;

		// The event's operation when it drags a tile from this view or its linked one, else null.
		TSharedPtr<DragDropOperationT> GetAcceptedOperation(const FDragDropEvent& InDragDropEvent) const
		{
			const TSharedPtr<DragDropOperationT> DragDropOperation = InDragDropEvent.GetOperationAs<DragDropOperationT>();
			if (!DragDropOperation.IsValid())
			{
				return nullptr;
			}

			const TSharedPtr<SAudioToolkitDragReorderableTileView> SourceTileView = DragDropOperation->GetSourceTileView();
			const bool bFromThisOrLinkedView = SourceTileView.IsValid() && (SourceTileView.Get() == this || SourceTileView == WeakLinkedTileView.Pin());

			return bFromThisOrLinkedView ? DragDropOperation : nullptr;
		}

		void SetShowItem(const ItemType& InItem, bool bInShow)
		{
			OnSetShowItem.ExecuteIfBound(InItem, bInShow);
		}

		// A drop onto one of this view's tiles: a reorder when the item came from here, a move when it came from the linked view.
		void HandleItemDrop(const ItemType& InItemDroppedOnto, bool bInInsertAfter, const ItemType& InDraggedItem, const TSharedPtr<SAudioToolkitDragReorderableTileView>& InDragSourceTileView)
		{
			const bool bFromOtherView = InDragSourceTileView.IsValid() && InDragSourceTileView.Get() != this;
			const bool bReorder = InItemDroppedOnto != InDraggedItem;

			if (bFromOtherView && Base::GetItems().Find(InDraggedItem) != INDEX_NONE)
			{
				return;
			}
			else if (!bFromOtherView && !bReorder)
			{
				return;
			}

			if (bReorder)
			{
				Base::ClearSelection();
				OnReorderItems.ExecuteIfBound(InItemDroppedOnto, bInInsertAfter, InDraggedItem);
			}

			if (bFromOtherView)
			{
				InDragSourceTileView->SetShowItem(InDraggedItem, false);
				SetShowItem(InDraggedItem, true);
			}

			OnDropFinished.ExecuteIfBound();
		}

		// SWidget interface overrides
		virtual FReply OnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent) override
		{
			if (GetAcceptedOperation(InDragDropEvent).IsValid())
			{
				SetPaintDropIndicator(Base::GetItems().IsEmpty());

				return FReply::Handled();
			}

			return FReply::Unhandled();
		}

		virtual void OnDragLeave(const FDragDropEvent& InDragDropEvent) override
		{
			SetPaintDropIndicator(false);
		}

		virtual FReply OnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent) override
		{
			SetPaintDropIndicator(false);

			const TSharedPtr<DragDropOperationT> DragDropOperation = GetAcceptedOperation(InDragDropEvent);
			if (!DragDropOperation.IsValid())
			{
				return FReply::Unhandled();
			}

			const TSharedPtr<SAudioToolkitDragReorderableTileView> DragSourceTileView = DragDropOperation->GetSourceTileView();
			if (!DragSourceTileView.IsValid())
			{
				return FReply::Unhandled();
			}

			const ItemType& DraggedItem = DragDropOperation->GetItem();
			const TConstArrayView<ItemType> Items = Base::GetItems();

			if (Items.IsEmpty())
			{
				DragSourceTileView->SetShowItem(DraggedItem, false);
				SetShowItem(DraggedItem, true);
				OnDropFinished.ExecuteIfBound();

				return FReply::Handled();
			}

			// A drop between the tiles lands at the nearer end of the row.
			const FVector2f LocalPosition = InGeometry.AbsoluteToLocal(InDragDropEvent.GetScreenSpacePosition());
			const bool bDropAtEnd = LocalPosition.X >= InGeometry.GetLocalSize().X * 0.5f;

			// A copy, as the owner may replace the items while it applies the drop.
			const ItemType DroppedOntoItem = bDropAtEnd ? Items.Last() : Items[0];

			HandleItemDrop(DroppedOntoItem, bDropAtEnd, DraggedItem, DragSourceTileView);

			return FReply::Handled();
		}

		virtual int32 OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const override
		{
			const int32 LayerId = Base::OnPaint(InArgs, InAllottedGeometry, InCullingRect, OutDrawElements, InLayerId, InWidgetStyle, bInParentEnabled);

			if (bPaintDropIndicator)
			{
				return DrawTileDropIndicator(InAllottedGeometry, OutDrawElements, LayerId, InWidgetStyle, HAlign_Center);
			}

			return LayerId;
		}

	private:
		void SetPaintDropIndicator(bool bInPaintDropIndicator)
		{
			if (bPaintDropIndicator != bInPaintDropIndicator)
			{
				bPaintDropIndicator = bInPaintDropIndicator;
				Base::Invalidate(EInvalidateWidgetReason::Paint);
			}
		}

		FOnSetShowItem OnSetShowItem;
		FOnReorderItems OnReorderItems;
		FSimpleDelegate OnDropFinished;
		TWeakPtr<SAudioToolkitDragReorderableTileView> WeakLinkedTileView;
		bool bPaintDropIndicator = false;
	};

	/**
	 * A tile of SAudioToolkitDragReorderableTileView: a left-button drag starts the view's drag operation, and a drop on
	 * the tile's left or right half inserts before or after it.
	 */
	template <CAudioToolkitTileDragDropOperation DragDropOperationT>
	class SAudioToolkitDragReorderableTile : public STableRow<typename DragDropOperationT::ItemType>
	{
	public:
		using Base = STableRow<typename DragDropOperationT::ItemType>;
		using ItemType = typename DragDropOperationT::ItemType;
		using STileViewType = SAudioToolkitDragReorderableTileView<DragDropOperationT>;

		bool IsBeingDragged() const
		{
			return WeakDragDropOperation.IsValid();
		}

	protected:
		// SWidget interface overrides
		virtual FReply OnDragDetected(const FGeometry& InGeometry, const FPointerEvent& InPointerEvent) override
		{
			const FReply BaseReply = Base::OnDragDetected(InGeometry, InPointerEvent);
			if (BaseReply.IsEventHandled() || !InPointerEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
			{
				return BaseReply;
			}

			const TSharedPtr<STileViewType> OwnerTileView = GetPinnedTileView();
			if (!OwnerTileView.IsValid())
			{
				return BaseReply;
			}

			const TSharedPtr<DragDropOperationT> DragDropOperation = OwnerTileView->CreateDragDropOperation();
			if (!DragDropOperation.IsValid())
			{
				return BaseReply;
			}

			// Kept weakly, so the tile can tell it is being dragged while the operation lives.
			WeakDragDropOperation = DragDropOperation;

			return FReply::Handled().BeginDragDrop(DragDropOperation.ToSharedRef());
		}

		virtual FReply OnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent) override
		{
			// A set drop zone makes STableRow paint the drop indicator.
			Base::SetItemDropZone(FindAcceptableDropZone(InGeometry, InDragDropEvent));

			// Drags this view does not take, from unlinked views or of other kinds, go on to the enclosing widgets.
			const TSharedPtr<STileViewType> OwnerTileView = GetPinnedTileView();
			const bool bAcceptedOperation = OwnerTileView.IsValid() && OwnerTileView->GetAcceptedOperation(InDragDropEvent).IsValid();

			return bAcceptedOperation ? FReply::Handled() : FReply::Unhandled();
		}

		virtual FReply OnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent) override
		{
			Base::SetItemDropZone(TOptional<EItemDropZone>());

			// A rejected tile drop stops here, so the view does not take it as a drop between the tiles.
			const TOptional<EItemDropZone> DropZone = FindAcceptableDropZone(InGeometry, InDragDropEvent);
			if (!DropZone.IsSet())
			{
				return InDragDropEvent.GetOperationAs<DragDropOperationT>().IsValid() ? FReply::Handled() : FReply::Unhandled();
			}

			return AcceptDrop(InDragDropEvent, DropZone.GetValue());
		}

		// STableRow interface overrides
		virtual int32 OnPaintDropIndicator(EItemDropZone InItemDropZone, const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const override
		{
			const EHorizontalAlignment HorizontalAlignment = InItemDropZone == EItemDropZone::BelowItem ? HAlign_Right : HAlign_Left;

			return DrawTileDropIndicator(InAllottedGeometry, OutDrawElements, InLayerId, InWidgetStyle, HorizontalAlignment);
		}

	private:
		TOptional<EItemDropZone> FindAcceptableDropZone(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent)
		{
			const TSharedPtr<STileViewType> OwnerTileView = GetPinnedTileView();
			if (!OwnerTileView.IsValid())
			{
				return TOptional<EItemDropZone>();
			}

			const TSharedPtr<DragDropOperationT> DragDropOperation = OwnerTileView->GetAcceptedOperation(InDragDropEvent);
			if (!DragDropOperation.IsValid() || !DragDropOperation->GetSourceTileView().IsValid())
			{
				return TOptional<EItemDropZone>();
			}

			const EItemDropZone HoverZone = GetItemHoverZone(InGeometry, InDragDropEvent);

			return IsValidDrop(OwnerTileView.ToSharedRef(), HoverZone, DragDropOperation.ToSharedRef()) ? TOptional<EItemDropZone>(HoverZone) : TOptional<EItemDropZone>();
		}

		bool IsValidDrop(const TSharedRef<STileViewType>& InOwnerTileView, EItemDropZone InHoverZone, const TSharedRef<DragDropOperationT>& InDragDropOperation) const
		{
			const TConstArrayView<ItemType> Items = InOwnerTileView->GetItems();
			const int32 DraggedIndex = Items.Find(InDragDropOperation->GetItem());

			// An item from the linked view that this one does not show yet can land anywhere.
			if (DraggedIndex == INDEX_NONE)
			{
				return true;
			}

			// This view already shows the item, so it can only come from here.
			if (InDragDropOperation->GetSourceTileView() != InOwnerTileView)
			{
				return false;
			}

			const ItemType* const DroppedOntoItem = Base::GetItemForThis(InOwnerTileView);
			if (DroppedOntoItem == nullptr)
			{
				return false;
			}

			const int32 DroppedOntoIndex = Items.Find(*DroppedOntoItem);
			if (DroppedOntoIndex == INDEX_NONE || DroppedOntoIndex == DraggedIndex)
			{
				return false;
			}

			// Valid only when the drop moves the item.
			const int32 InsertIndex = InHoverZone == EItemDropZone::BelowItem ? DroppedOntoIndex + 1 : DroppedOntoIndex - 1;

			return InsertIndex != DraggedIndex;
		}

		FReply AcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InHoverZone)
		{
			const TSharedPtr<DragDropOperationT> DragDropOperation = InDragDropEvent.GetOperationAs<DragDropOperationT>();
			const TSharedPtr<STileViewType> OwnerTileView = GetPinnedTileView();

			if (!DragDropOperation.IsValid() || !OwnerTileView.IsValid())
			{
				return FReply::Unhandled();
			}

			const ItemType* const DroppedOntoItem = Base::GetItemForThis(OwnerTileView.ToSharedRef());
			if (DroppedOntoItem == nullptr)
			{
				return FReply::Unhandled();
			}

			OwnerTileView->HandleItemDrop(*DroppedOntoItem, InHoverZone == EItemDropZone::BelowItem, DragDropOperation->GetItem(), DragDropOperation->GetSourceTileView());

			return FReply::Handled();
		}

		TSharedPtr<STileViewType> GetPinnedTileView() const
		{
			return StaticCastSharedPtr<STileViewType>(Base::OwnerTablePtr.Pin());
		}

		EItemDropZone GetItemHoverZone(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent)
		{
			const FVector2f LocalPointerPosition = InGeometry.AbsoluteToLocal(InDragDropEvent.GetScreenSpacePosition());

			return LocalPointerPosition.X < InGeometry.GetLocalSize().X * 0.5f ? EItemDropZone::AboveItem : EItemDropZone::BelowItem;
		}

		TWeakPtr<FDragDropOperation> WeakDragDropOperation;
	};
}

#undef UE_API
