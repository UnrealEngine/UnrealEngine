// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Blueprint/IUserListEntry.h"
#include "Components/ListView.h"
#include "Widgets/Views/SListView.h"
#include "CommonButtonBase.h"
#include "Slate/SObjectTableRow.h"
#include "Widgets/SWindow.h"
#include "Framework/Application/SlateUser.h"
#include "CommonListView.generated.h"

#define UE_API COMMONUI_API

class FHittestGrid;
class STableViewBase;

namespace UE::CommonUI
{
	/** True when opted-in entries queue alignment reveals that own the cross-entry landing and survive scroll-completion notifications. */
	COMMONUI_API bool ShouldUseOptInEntryReveal();

	/** Pixels a row or tile may extend past its list's edge and still count as fully visible; absorbs layout rounding. */
	COMMONUI_API float GetListVisibilityTestTolerance();

	/**
	 * Finds the next focusable widget from SourceWidget in Direction among the descendants of EntryRowWidget.
	 * Widgets that overlap the entry but are not its descendants (e.g. widgets drawn behind the list) are skipped.
	 */
	COMMONUI_API TSharedPtr<SWidget> FindNextFocusableWidgetInEntry(FHittestGrid& HittestGrid, const TSharedRef<SWidget>& SourceWidget, const TSharedRef<SWidget>& EntryRowWidget, EUINavigation Direction, int32 UserIndex);
}

//////////////////////////////////////////////////////////////////////////
// SCommonListView
//////////////////////////////////////////////////////////////////////////

template <typename ItemType>
class SCommonListView : public SListView<ItemType>
{
public:
	virtual FReply OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent) override
	{
		if (bScrollToSelectedOnFocus && (InFocusEvent.GetCause() == EFocusCause::Navigation || InFocusEvent.GetCause() == EFocusCause::SetDirectly))
		{
			if (this->HasValidItemsSource() && this->GetItems().Num() > 0)
			{
				typename TListTypeTraits<ItemType>::NullableType ItemNavigatedTo = TListTypeTraits<ItemType>::MakeNullPtr();

				if (this->bEnableProximateEntryNavigation)
				{
					// Resolve spatially via proximate entry. If proximate fails, this falls back
					// to the previously selected item, then to item 0.
					this->TryResolveProximateFocusEntry(ItemNavigatedTo, InFocusEvent);
				}
				else
				{
					// Set selection to the first item in a list if no items are selected.
					// If bReturnFocusToSelection is true find the last selected object and focus on that.
					if (this->GetNumItemsSelected() == 0)
					{
						ItemNavigatedTo = this->GetItems()[0];
					}
					else if (this->bReturnFocusToSelection)
					{
						ItemNavigatedTo = this->GetSelectorItemIfInItemsSource();
					}
				}

				if (TListTypeTraits<ItemType>::IsPtrValid(ItemNavigatedTo))
				{
					ItemType SelectedItem = TListTypeTraits<ItemType>::NullableItemTypeConvertToItemType(ItemNavigatedTo);

					TOptional<ItemType> FirstValidItem = this->Private_FindNextSelectableOrNavigable(SelectedItem);
					if (FirstValidItem.IsSet())
					{
						if (this->bSelectItemOnNavigation)
						{
							this->SetSelection(FirstValidItem.GetValue(), ESelectInfo::OnNavigation);
						}
						else
						{
							this->SelectorItem = FirstValidItem.GetValue();
						}

						// On focus restore, focusing the row immediately lets the descendant's own reveal land the view in one
						// motion and keeps the nested view's selection; without the opt-in reveal the row must be visible first.
						bool bFocusedImmediately = false;
						if (this->bEnableProximateEntryNavigation && InFocusEvent.GetCause() == EFocusCause::SetDirectly)
						{
							if (TSharedPtr<ITableRow> Row = this->WidgetFromItem(FirstValidItem.GetValue()))
							{
								const FSlateRect ListRect = this->GetCachedGeometry().GetRenderBoundingRect();
								const FSlateRect ItemRect = Row->AsWidget()->GetCachedGeometry().GetRenderBoundingRect();
								const bool bRowVisible = ListRect.ExtendBy(UE::CommonUI::GetListVisibilityTestTolerance()).ContainsRect(ItemRect);
								UE_LOGF(LogListScroll, Verbose, "FocusRestoreRect: list=%p row=%p contains=%d list=[%.2f %.2f %.2f %.2f] item=[%.2f %.2f %.2f %.2f]",
									this, &Row->AsWidget().Get(), bRowVisible ? 1 : 0, ListRect.Left, ListRect.Top, ListRect.Right, ListRect.Bottom, ItemRect.Left, ItemRect.Top, ItemRect.Right, ItemRect.Bottom);
								if ((UE::CommonUI::ShouldUseOptInEntryReveal() && IsOutermostTableView()) || bRowVisible)
								{
									FSlateApplication::Get().SetUserFocus(InFocusEvent.GetUser(), Row->AsWidget(), EFocusCause::SetDirectly);
									bFocusedImmediately = true;
								}
							}
						}
						if (!bFocusedImmediately)
						{
							this->RequestNavigateToItem(FirstValidItem.GetValue(), InFocusEvent.GetUser());
						}
					}
				}
			}
		}
		bScrollToSelectedOnFocus = true;

		return SListView<ItemType>::OnFocusReceived(MyGeometry, InFocusEvent);
	}

	virtual void OnFocusChanging(const FWeakWidgetPath& PreviousFocusPath, const FWidgetPath& NewWidgetPath, const FFocusEvent& InFocusEvent) override
	{
		SListView<ItemType>::OnFocusChanging(PreviousFocusPath, NewWidgetPath, InFocusEvent);

		if (!NewWidgetPath.IsValid())
		{
			return;
		}

		const TSharedPtr<SWidget> NewWidget = NewWidgetPath.GetLastWidget();
		if (this->bEnableProximateEntryNavigation && NewWidget.IsValid() && NewWidget.Get() != this && NewWidgetPath.ContainsWidget(this))
		{
			if (!PreviousFocusPath.ContainsWidget(this) || !TListTypeTraits<ItemType>::IsPtrValid(this->SelectorItem))
			{
				this->SyncSelectorItemFromFocusPath(NewWidgetPath, InFocusEvent.GetUser());
			}

			// Keep IntraEntrySourceWidget current for intra-entry/cross-entry spatial routing.
			// When focus lands on the row, seed from GetDesiredFocusWidget().
			// When it lands on a sub-widget directly, cache it as-is.
			TSharedPtr<SWidget> RowWidget;
			TSharedPtr<ITableRow> SelectorRow;
			if (TListTypeTraits<ItemType>::IsPtrValid(this->SelectorItem))
			{
				const ItemType CurrentItem = TListTypeTraits<ItemType>::NullableItemTypeConvertToItemType(this->SelectorItem);
				SelectorRow = this->WidgetFromItem(CurrentItem);
				if (SelectorRow.IsValid())
				{
					RowWidget = SelectorRow->AsWidget();
				}
			}

			if (RowWidget.IsValid() && NewWidget == RowWidget)
			{
				// Row received focus - seed from GetDesiredFocusWidget() for intra-entry spatial routing.
				const UUserWidget* EntryWidget = SelectorRow->GetUserWidget();
				if (EntryWidget && !EntryWidget->IsA<UCommonButtonBase>())
				{
					if (const UWidget* DesiredFocus = EntryWidget->GetDesiredFocusWidget())
					{
						IntraEntrySourceWidget = DesiredFocus->GetCachedWidget();
					}
				}
			}
			else
			{
				// Sub-widget received focus - cache it directly.
				IntraEntrySourceWidget = NewWidget;
			}

			bool bIsOutermostList = true;
			for (int32 i = 0; i < NewWidgetPath.Widgets.Num(); ++i)
			{
				if (&NewWidgetPath.Widgets[i].Widget.Get() == this) break;
				if (NewWidgetPath.Widgets[i].Widget->IsTableView())
				{
					bIsOutermostList = false;
					break;
				}
			}
			if (bIsOutermostList)
			{
				const bool bRevealIdle = UE::CommonUI::ShouldUseOptInEntryReveal() && !this->bNavigateOnScrollIntoView && this->PendingProximateNavType == EUINavigation::Invalid;
				typename TListTypeTraits<ItemType>::NullableType NewRowItem = typename TListTypeTraits<ItemType>::NullableType();
				TSharedPtr<ITableRow> NewRow;
				const bool bEnteredRow = bRevealIdle && EnteredDifferentRowForFocus(PreviousFocusPath, NewWidgetPath, InFocusEvent, NewRowItem, NewRow);
				if (bEnteredRow)
				{
					// The hop bypassed the list's own navigation, so the selector would otherwise still point at the old row,
					// and a request or reveal queued from another row would scroll away. A request for this row keeps its callback.
					// IntraEntrySourceWidget was cached above from the focused widget. A row that is not the selector's row has
					// always been cached as itself, so this sync leaves that cache alone.
					this->SelectorItem = NewRowItem;
					if (this->ItemToScrollIntoView != NewRowItem)
					{
						this->CancelScrollIntoView();
					}
					this->PendingScrollContextWidget.Reset();
				}

				if (bRevealIdle && ShouldForceAlignmentScrollForFocus(NewWidgetPath, InFocusEvent))
				{
					// Entry opted in: queue the alignment scroll even when the focused widget is not clipped.
					UE_LOGF(LogListScroll, Verbose, "OptQueue: list=%p widget=%ls@%p cur=%.3f des=%.3f",
						this, *NewWidget->GetTypeAsString(), NewWidget.Get(), this->CurrentScrollOffset, this->DesiredScrollOffset);
					this->QueueNestedRevealWidget(NewWidget.ToSharedRef());
				}
				else if (bEnteredRow && EntryFitsViewport(*NewRow))
				{
					// Focus moved into another entry without a navigate scroll (direct focus or an explicit nav rule),
					// so align that entry the way the list's own navigation would. The opt-in only adds the inner-item case.
					UE_LOGF(LogListScroll, Verbose, "EntryAlign: list=%p widget=%ls@%p cur=%.3f des=%.3f",
						this, *NewWidget->GetTypeAsString(), NewWidget.Get(), this->CurrentScrollOffset, this->DesiredScrollOffset);
					this->RequestScrollIntoView(TListTypeTraits<ItemType>::NullableItemTypeConvertToItemType(NewRowItem), InFocusEvent.GetUser());
				}
				else
				{
					this->ScrollNestedClippedWidgetIntoView(*NewWidget);
				}
			}
		}
		else if (this->bEnableProximateEntryNavigation && NewWidget.IsValid() && NewWidget.Get() == this && InFocusEvent.GetCause() == EFocusCause::Navigation && !PreviousFocusPath.ContainsWidget(this))
		{
			// Focus entered this list from an external widget. The escape block in SListView::OnNavigation
			// only fires for other lists, so no context has been written yet. Infer the navigation
			// direction geometrically and seed the context so OnFocusReceived can find the proximate item.
			if (!FSlateApplication::Get().GetPendingNavigationContext<UE::Slate::Private::FListViewNavigationContext>(InFocusEvent.GetUser()).IsValid())
			{
				if (const TSharedPtr<SWidget> PreviousWidget = PreviousFocusPath.GetLastWidget().Pin())
				{
					const FSlateRect SourceRect = PreviousWidget->GetCachedGeometry().GetRenderBoundingRect();
					const FSlateRect ListRect   = this->GetCachedGeometry().GetRenderBoundingRect();

					EUINavigation InferredType = EUINavigation::Invalid;
					if      (SourceRect.Bottom <= ListRect.Top)    InferredType = EUINavigation::Down;
					else if (SourceRect.Top    >= ListRect.Bottom) InferredType = EUINavigation::Up;
					else if (SourceRect.Right  <= ListRect.Left)   InferredType = EUINavigation::Right;
					else if (SourceRect.Left   >= ListRect.Right)  InferredType = EUINavigation::Left;

					if (InferredType != EUINavigation::Invalid)
					{
						TSharedRef<UE::Slate::Private::FListViewNavigationContext> NavContext =
							MakeShared<UE::Slate::Private::FListViewNavigationContext>();
						NavContext->SourceWidget   = PreviousWidget;
						NavContext->NavigationType = InferredType;
						FSlateApplication::Get().SetPendingNavigationContext(InFocusEvent.GetUser(), NavContext);
					}
				}
			}
		}
	}

	virtual FNavigationReply OnNavigation(const FGeometry& MyGeometry, const FNavigationEvent& InNavigationEvent) override
	{
		if (!this->bEnableProximateEntryNavigation)
		{
			return SListView<ItemType>::OnNavigation(MyGeometry, InNavigationEvent);
		}

		// Snapshot the precise source widget before calling super - SListView::OnNavigation's
		// escape block overwrites the pending context's SourceWidget with the full row; we upgrade it below.
		TSharedPtr<SWidget> SourceWidget = IntraEntrySourceWidget.Pin();
		if (!SourceWidget.IsValid())
		{
			if (const TSharedPtr<FSlateUser> User = FSlateApplication::Get().GetUser(InNavigationEvent.GetUserIndex()))
			{
				SourceWidget = User->GetFocusedWidget();
			}
		}

		// Intra-entry navigation: route focus between focusable widgets within the current entry.
		if (SourceWidget.IsValid() && TListTypeTraits<ItemType>::IsPtrValid(this->SelectorItem))
		{
			const ItemType CurrentItem = TListTypeTraits<ItemType>::NullableItemTypeConvertToItemType(this->SelectorItem);
			if (const TSharedPtr<ITableRow> CurrentRow = this->WidgetFromItem(CurrentItem))
			{
				const TSharedRef<SWidget> RowWidget = CurrentRow->AsWidget();
				const UUserWidget* EntryWidget = CurrentRow->GetUserWidget();

				if (EntryWidget && !EntryWidget->IsA<UCommonButtonBase>())
				{
					if (const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(SourceWidget.ToSharedRef()))
					{
						if (const TSharedPtr<SWidget> IntraEntryTarget = UE::CommonUI::FindNextFocusableWidgetInEntry(
							Window->GetHittestGrid(),
							SourceWidget.ToSharedRef(),
							RowWidget,
							InNavigationEvent.GetNavigationType(),
							InNavigationEvent.GetUserIndex()))
						{
							const FSlateRect ListRect = this->GetCachedGeometry().GetRenderBoundingRect();
							const FSlateRect ChildRect = IntraEntryTarget->GetCachedGeometry().GetRenderBoundingRect();
							const bool bFullyVisible = ListRect.ExtendBy(UE::CommonUI::GetListVisibilityTestTolerance()).ContainsRect(ChildRect);

							if (bFullyVisible)
							{
								// Route to the intra-entry target without advancing selection.
								IntraEntrySourceWidget.Reset();
								FSlateApplication::Get().SetUserFocus(
									InNavigationEvent.GetUserIndex(),
									IntraEntryTarget.ToSharedRef(),
									EFocusCause::Navigation);
								return FNavigationReply::Explicit(nullptr);
							}
						}
					}
				}
			}
		}

		// No intra-entry target found: let SListView handle navigation.
		const FNavigationReply Reply = SListView<ItemType>::OnNavigation(MyGeometry, InNavigationEvent);

		// Upgrade the pending context's SourceWidget to the precise sub-widget so the receiving
		// list's FindProximateBoundaryItem uses the button rect rather than the full row rect.
		if (const TSharedPtr<UE::Slate::Private::FListViewNavigationContext> NavContext =
			FSlateApplication::Get().GetPendingNavigationContext<UE::Slate::Private::FListViewNavigationContext>(InNavigationEvent.GetUserIndex()))
		{
			if (const TSharedPtr<SWidget> PreciseSource = IntraEntrySourceWidget.Pin())
			{
				NavContext->SourceWidget = PreciseSource;
			}
		}
		IntraEntrySourceWidget.Reset();

		// Cross-entry proximate focus: resolve focus to the nearest focusable widget in the newly selected entry.
		if (Reply.GetBoundaryRule() == EUINavigationRule::Explicit && SourceWidget.IsValid() && TListTypeTraits<ItemType>::IsPtrValid(this->SelectorItem))
		{
			// Reset any previously deferred cross-entry proximate focus state before deciding what to do this frame.
			UE_CLOGF(this->PendingScrollContextWidget.IsValid(), LogListScroll, Verbose, "XEntryReset: list=%p cleared pending widget, navType=%d", this, (int32)this->PendingProximateNavType);
			this->PendingScrollContextWidget.Reset();
			this->PendingProximateNavType = EUINavigation::Invalid;

			const ItemType NewItem = TListTypeTraits<ItemType>::NullableItemTypeConvertToItemType(this->SelectorItem);
			if (const TSharedPtr<ITableRow> NewRow = this->WidgetFromItem(NewItem))
			{
				const TSharedRef<SWidget> RowWidget = NewRow->AsWidget();
				const UUserWidget* EntryWidget = NewRow->GetUserWidget();

				if (EntryWidget && !EntryWidget->IsA<UCommonButtonBase>())
				{
					if (const TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(SourceWidget.ToSharedRef()))
					{
						if (const TSharedPtr<SWidget> ProximateChild = UE::CommonUI::FindNextFocusableWidgetInEntry(
							Window->GetHittestGrid(),
							SourceWidget.ToSharedRef(),
							RowWidget,
							InNavigationEvent.GetNavigationType(),
							InNavigationEvent.GetUserIndex()))
						{
							const FSlateRect ListRect = this->GetCachedGeometry().GetRenderBoundingRect();
							const FSlateRect ChildRect = ProximateChild->GetCachedGeometry().GetRenderBoundingRect();
							const bool bFullyVisible = ListRect.ExtendBy(UE::CommonUI::GetListVisibilityTestTolerance()).ContainsRect(ChildRect);

							// An opted-in destination lets its own reveal own the landing, clipped or not; scrolling
							// here too would retarget the reveal's glide one frame later.
							bool bEntryRevealOwnsLanding = false;
							if (UE::CommonUI::ShouldUseOptInEntryReveal() && IsOutermostTableView())
							{
								UUserWidget* DestinationEntryWidget = NewRow->GetUserWidget();
								bEntryRevealOwnsLanding = DestinationEntryWidget && IUserListEntry::ShouldScrollDescendantFocusToAlignment(*DestinationEntryWidget);
							}

							if (bEntryRevealOwnsLanding)
							{
								UE_LOGF(LogListScroll, Verbose, "XEntryLanding: list=%p child=%ls@%p clipped=%d deferred to entry reveal",
									this, *ProximateChild->GetTypeAsString(), ProximateChild.Get(), bFullyVisible ? 0 : 1);

								// Clear the navigate flag first so the focus change is free to queue the entry reveal.
								this->CancelScrollIntoView();
								FSlateApplication::Get().SetUserFocus(
									InNavigationEvent.GetUserIndex(),
									ProximateChild.ToSharedRef(),
									EFocusCause::Navigation);
							}
							else if (bFullyVisible)
							{
								UE_LOGF(LogListScroll, Verbose, "XEntryVisible: list=%p child=%ls@%p cur=%.3f des=%.3f (row scroll left pending)",
									this, *ProximateChild->GetTypeAsString(), ProximateChild.Get(), this->CurrentScrollOffset, this->DesiredScrollOffset);
								FSlateApplication::Get().SetUserFocus(
									InNavigationEvent.GetUserIndex(),
									ProximateChild.ToSharedRef(),
									EFocusCause::Navigation);

								// Suppress the pending RequestNavigateToItem focus override - it always
								// routes to DesiredFocusWidget regardless of navigation direction.
								this->bNavigateOnScrollIntoView = false;
							}
							else
							{
								const FGeometry& ListGeo = this->GetCachedGeometry();
								const FGeometry& ChildGeo = ProximateChild->GetCachedGeometry();
								const float ScrollDelta = this->ComputeScrollDeltaForAlignment(ListGeo, ChildGeo);

								UE_LOGF(LogListScroll, Verbose, "XEntryClipped: list=%p child=%ls@%p deltaPx=%.2f cur=%.3f des=%.3f",
									this, *ProximateChild->GetTypeAsString(), ProximateChild.Get(), ScrollDelta, this->CurrentScrollOffset, this->DesiredScrollOffset);
								// The delta comes from painted geometry, so it must land from the painted offset even mid-glide
								const typename SListView<ItemType>::EPixelWalkResult WalkResult = this->ScrollByPaintedPixelDelta(ListGeo, ScrollDelta);

								// Focus before clearing the navigate flag so the OnFocusChanging clip-scroll early-returns.
								FSlateApplication::Get().SetUserFocus(
									InNavigationEvent.GetUserIndex(),
									ProximateChild.ToSharedRef(),
									EFocusCause::Navigation);

								this->CancelScrollIntoView();
								if (WalkResult != SListView<ItemType>::EPixelWalkResult::Exact)
								{
									// The walk outran the generated rows, so the landing is an estimate. Hand the widget that actually
									// took focus (SetUserFocus may redirect to a desired descendant) to the reveal queue to converge.
									const TSharedPtr<SWidget> LandedWidget = FSlateApplication::Get().GetUserFocusedWidget(InNavigationEvent.GetUserIndex());
									bool bLandedInList = false;
									for (TSharedPtr<SWidget> Widget = LandedWidget; Widget.IsValid(); Widget = Widget->GetParentWidget())
									{
										if (Widget.Get() == this)
										{
											bLandedInList = true;
											break;
										}
									}
									// Focus that was redirected out of this list has nothing here to converge on, so the estimate stands.
									if (bLandedInList)
									{
										UE_LOGF(LogListScroll, Verbose, "XEntryRetry: list=%p widget=%ls@%p walk=%d", this, *LandedWidget->GetTypeAsString(), LandedWidget.Get(), (int32)WalkResult);
										this->QueueNestedRevealWidget(LandedWidget.ToSharedRef());
									}
								}
							}
						}
						else
						{
							// ProximateChild not found (tiles may be culled/not yet generated).
							// Defer cross-entry proximate focus to NotifyItemScrolledIntoView.
							// Consumed by NotifyItemScrolledIntoView
							UE_LOGF(LogListScroll, Verbose, "XEntryDefer: list=%p no proximate child, navType=%d", this, (int32)InNavigationEvent.GetNavigationType());
							this->PendingScrollContextWidget = SourceWidget;
							this->PendingProximateNavType = InNavigationEvent.GetNavigationType();
						}
					}
				}
			}
			else
			{
				// Destination entry is off-screen: defer cross-entry proximate focus to NotifyItemScrolledIntoView.
				// Consumed by NotifyItemScrolledIntoView
				UE_LOGF(LogListScroll, Verbose, "XEntryDefer: list=%p destination off-screen, navType=%d", this, (int32)InNavigationEvent.GetNavigationType());
				this->PendingScrollContextWidget = SourceWidget;
				this->PendingProximateNavType = InNavigationEvent.GetNavigationType();
			}
		}

		return Reply;
	}

	virtual void NotifyItemScrolledIntoView() override
	{
		if (!this->bEnableProximateEntryNavigation)
		{
			SListView<ItemType>::NotifyItemScrolledIntoView();
			return;
		}

		// A queued reveal (case 2 of the pending-widget contract) is not ours to consume;
		// only the deferred proximate handoff (case 1, NavType set) is.
		if (UE::CommonUI::ShouldUseOptInEntryReveal() && this->PendingProximateNavType == EUINavigation::Invalid)
		{
			UE_CLOGF(this->PendingScrollContextWidget.IsValid(), LogListScroll, Verbose, "NotifyPreservedReveal: list=%p", this);
			SListView<ItemType>::NotifyItemScrolledIntoView();
			return;
		}

		const TSharedPtr<SWidget> Source  = this->PendingScrollContextWidget.Pin();
		const EUINavigation       NavType = this->PendingProximateNavType;
		this->PendingScrollContextWidget.Reset();
		this->PendingProximateNavType = EUINavigation::Invalid;

		if (Source.IsValid() && NavType != EUINavigation::Invalid)
		{
			UE_LOGF(LogListScroll, Verbose, "XEntryDeferConsume: list=%p navType=%d cur=%.3f des=%.3f", this, (int32)NavType, this->CurrentScrollOffset, this->DesiredScrollOffset);
			TSharedRef<UE::Slate::Private::FListViewNavigationContext> NavContext =
				MakeShared<UE::Slate::Private::FListViewNavigationContext>();
			NavContext->SourceWidget    = Source;
			NavContext->NavigationType  = NavType;

			FSlateApplication::Get().SetPendingNavigationContext(this->UserRequestingScrollIntoView, NavContext);
		}

		SListView<ItemType>::NotifyItemScrolledIntoView();
	}

	virtual void OnFocusLost(const FFocusEvent& InFocusEvent) override
	{
		SListView<ItemType>::OnFocusLost(InFocusEvent);
		this->bNavigateOnScrollIntoView = false;
	}

	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override
	{
		SListView<ItemType>::OnMouseLeave(MouseEvent);

		if (MouseEvent.IsTouchEvent() && this->HasMouseCapture())
		{
			// Regular list views will clear this flag when the pointer leaves the list. To
			// continue scrolling outside the list, we need this to remain on.
			this->bStartedTouchInteraction = true;
		}
	}

	virtual FReply OnTouchMoved(const FGeometry& MyGeometry, const FPointerEvent& InTouchEvent) override
	{
		FReply Reply = SListView<ItemType>::OnTouchMoved(MyGeometry, InTouchEvent);

		if (Reply.IsEventHandled() && this->HasMouseCapture())
		{
			bScrollToSelectedOnFocus = false;
			Reply.SetUserFocus(this->AsShared());
		}

		return Reply;
	}

	virtual FReply OnTouchEnded(const FGeometry& MyGeometry, const FPointerEvent& InTouchEvent) override
	{
		return SListView<ItemType>::OnTouchEnded(MyGeometry, InTouchEvent);
	}


protected:
	/** Parent-chain form of the widget-path test OnFocusChanging runs; the landing handoff has no path to walk. */
	bool IsOutermostTableView() const
	{
		for (TSharedPtr<SWidget> Ancestor = this->GetParentWidget(); Ancestor.IsValid(); Ancestor = Ancestor->GetParentWidget())
		{
			if (Ancestor->IsTableView())
			{
				return false;
			}
		}
		return true;
	}

	/** True when this list's entry hosting the newly focused widget opts into alignment scrolls for unclipped descendants. */
	bool ShouldForceAlignmentScrollForFocus(const FWidgetPath& NewWidgetPath, const FFocusEvent& InFocusEvent) const
	{
		if (InFocusEvent.GetCause() != EFocusCause::Navigation && InFocusEvent.GetCause() != EFocusCause::SetDirectly)
		{
			return false;
		}

		bool bFoundSelf = false;
		for (int32 i = 0; i < NewWidgetPath.Widgets.Num(); ++i)
		{
			const TSharedRef<SWidget>& Candidate = NewWidgetPath.Widgets[i].Widget;
			if (!bFoundSelf)
			{
				bFoundSelf = (&Candidate.Get() == this);
				continue;
			}

			for (const TPair<ItemType, TSharedRef<ITableRow>>& GeneratedRow : this->WidgetGenerator.ItemToWidgetMap)
			{
				if (GeneratedRow.Value->AsWidget() == Candidate)
				{
					UUserWidget* EntryWidget = GeneratedRow.Value->GetUserWidget();
					return EntryWidget && IUserListEntry::ShouldScrollDescendantFocusToAlignment(*EntryWidget);
				}
			}
		}
		return false;
	}

	/** Finds this list's own generated row on a focus path. False when the path holds none. */
	bool FindOwnRowOnFocusPath(const FWidgetPath& Path, typename TListTypeTraits<ItemType>::NullableType& OutItem, TSharedPtr<ITableRow>& OutRow) const
	{
		bool bFoundSelf = false;
		for (int32 i = 0; i < Path.Widgets.Num(); ++i)
		{
			const TSharedRef<SWidget>& Candidate = Path.Widgets[i].Widget;
			if (!bFoundSelf)
			{
				bFoundSelf = (&Candidate.Get() == this);
				continue;
			}

			for (const TPair<ItemType, TSharedRef<ITableRow>>& GeneratedRow : this->WidgetGenerator.ItemToWidgetMap)
			{
				if (GeneratedRow.Value->AsWidget() == Candidate)
				{
					OutItem = GeneratedRow.Key;
					OutRow = GeneratedRow.Value;
					return true;
				}
			}
		}
		return false;
	}

	/** True when a navigation or direct focus change lands in a different entry of this list than the one it left. */
	bool EnteredDifferentRowForFocus(const FWeakWidgetPath& PreviousFocusPath, const FWidgetPath& NewWidgetPath, const FFocusEvent& InFocusEvent, typename TListTypeTraits<ItemType>::NullableType& OutNewItem, TSharedPtr<ITableRow>& OutNewRow) const
	{
		if (InFocusEvent.GetCause() != EFocusCause::Navigation && InFocusEvent.GetCause() != EFocusCause::SetDirectly)
		{
			return false;
		}

		if (!FindOwnRowOnFocusPath(NewWidgetPath, OutNewItem, OutNewRow))
		{
			return false;
		}

		typename TListTypeTraits<ItemType>::NullableType PreviousItem = typename TListTypeTraits<ItemType>::NullableType();
		TSharedPtr<ITableRow> PreviousRow;
		FindOwnRowOnFocusPath(PreviousFocusPath.ToWidgetPath(), PreviousItem, PreviousRow);
		return OutNewRow != PreviousRow;
	}

	/** An entry taller than the viewport only top-aligns, which can leave its focused descendant clipped;
	 * the clipped reveal of that descendant is the better scroll for it. */
	bool EntryFitsViewport(ITableRow& Row) const
	{
		const float RowSize = FTableViewDimensions(this->Orientation, Row.AsWidget()->GetCachedGeometry().GetLocalSize()).ScrollAxis;
		const float PanelSize = FTableViewDimensions(this->Orientation, this->PanelGeometryLastTick.GetLocalSize()).ScrollAxis;
		return RowSize <= PanelSize;
	}

	/** Last sub-widget that held focus within an entry. Written by OnFocusChanging;
	 * consumed by OnNavigation intra-entry navigation and the cross-list source precision correction.
	 */
	TWeakPtr<SWidget> IntraEntrySourceWidget;

	bool bScrollToSelectedOnFocus = true;

private:
};

//////////////////////////////////////////////////////////////////////////
// UCommonListView
//////////////////////////////////////////////////////////////////////////

UCLASS(MinimalAPI)
class UCommonListView : public UListView
{
	GENERATED_BODY()

public:
	UE_API UCommonListView(const FObjectInitializer& ObjectInitializer);
	
	UFUNCTION(BlueprintCallable, Category = ListView)
	UE_API void SetEntrySpacing(float InEntrySpacing);

#if WITH_EDITOR
	UE_API virtual const FText GetPaletteCategory() override;
#endif

protected:
	UE_API virtual TSharedRef<STableViewBase> RebuildListWidget() override;
	UE_API virtual UUserWidget& OnGenerateEntryWidgetInternal(UObject* Item, TSubclassOf<UUserWidget> DesiredEntryClass, const TSharedRef<STableViewBase>& OwnerTable) override;
};

#undef UE_API
