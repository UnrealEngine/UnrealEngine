// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
 
#pragma once

#include "CoreMinimal.h"
#include "Misc/Attribute.h"
#include "Layout/Visibility.h"
#include "SlotBase.h"
#include "Layout/Children.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SPanel.h"
#include "Widgets/Views/STableViewBase.h"

class FArrangedChildren;
class FTableRowOwnerPaintOnTopMetaData;

template <>
struct TWidgetTypeTraits<class SListPanel>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

/**
 * A really simple panel that arranges its children in a vertical list with no spacing.
 * Items in this panel have a uniform height.
 * Also supports offsetting its items vertically.
 */
class SListPanel : public SPanel
{
	SLATE_DECLARE_WIDGET_API(SListPanel, SPanel, SLATE_API)

public:
	/** A ListPanel slot is very simple - it just stores a widget. */
	class FSlot : public TWidgetSlotWithAttributeSupport<FSlot>
	{
	public:
		FSlot()
		: TWidgetSlotWithAttributeSupport<FSlot>()
		{}
	};
	
	/** Make a new ListPanel::Slot  */
	static SLATE_API FSlot::FSlotArguments Slot();
	
	using FScopedWidgetSlotArguments = TPanelChildren<FSlot>::FScopedWidgetSlotArguments;
	/** Add a slot to the ListPanel */
	SLATE_API FScopedWidgetSlotArguments AddSlot(int32 InsertAtIndex = INDEX_NONE);
	
	SLATE_BEGIN_ARGS( SListPanel )
		: _ItemWidth(0)
		, _ItemHeight(16)
		, _NumDesiredItems(0)
		, _ItemAlignment(EListItemAlignment::EvenlyDistributed)
		, _FixedNumItemsPerLine(0)
		, _EntrySpacing(0)
		, _IncludeLeadingTrailingSpacing(false)
		, _EntryAspectRatio(0.f)
		, _ListOrientation(Orient_Vertical)
		{
			_Visibility = EVisibility::SelfHitTestInvisible;
			_Clipping = EWidgetClipping::ClipToBounds;
		}

		SLATE_SLOT_ARGUMENT(FSlot, Slots)
		SLATE_ATTRIBUTE( float, ItemWidth )
		SLATE_ATTRIBUTE( float, ItemHeight )
		SLATE_ATTRIBUTE( int32, NumDesiredItems )
		SLATE_ATTRIBUTE( EListItemAlignment, ItemAlignment )
		SLATE_ATTRIBUTE( int32, FixedNumItemsPerLine )
		SLATE_ATTRIBUTE( float, EntrySpacing )
		SLATE_ATTRIBUTE( bool, IncludeLeadingTrailingSpacing )
		SLATE_ATTRIBUTE( float, EntryAspectRatio )
		SLATE_ARGUMENT( EOrientation, ListOrientation )

	SLATE_END_ARGS()
	
	SLATE_API SListPanel();

	SLATE_API virtual ~SListPanel();

	/**
	 * Construct the widget
	 *
	 * @param InArgs   A declaration from which to construct the widget
	 */
	SLATE_API void Construct( const FArguments& InArgs );

public:

	// SWidget interface
	SLATE_API virtual int32 OnPaint( const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const override;
	SLATE_API virtual void OnArrangeChildren( const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren ) const override;
	SLATE_API virtual FVector2D ComputeDesiredSize(float) const override;
	SLATE_API virtual FChildren* GetAllChildren() override;
	SLATE_API virtual FChildren* GetChildren() override;
	SLATE_API virtual void Tick( const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime ) override;
	// End of SWidget interface

	/** Fraction of the first line that we should offset by to account for the current scroll amount. */
	SLATE_API void SetFirstLineScrollOffset(float InFirstLineScrollOffset);

	/** Set how much we should appear to have scrolled past the beginning/end of the list. */
	SLATE_API void SetOverscrollAmount( float InOverscrollAmount );
	
	/** Remove all the children from this panel */
	SLATE_API void ClearItems();

	/** @return the uniform desired item dimensions used when arranging children. */
	SLATE_API FTableViewDimensions GetDesiredItemDimensions() const;

	/** @return the uniform item width used when arranging children. */
	SLATE_API FTableViewDimensions GetItemSize(const FGeometry& AllottedGeometry) const;

	/** @return the uniform item width used when arranging children. */
	SLATE_API FTableViewDimensions GetItemSize(const FGeometry& AllottedGeometry, const EListItemAlignment ListItemAlignment) const;

	/** @return the horizontal padding applied to each tile item */
	SLATE_API float GetItemPadding(const FGeometry& AllottedGeometry) const;

	/** @return the horizontal padding applied to each tile item */
	SLATE_API float GetItemPadding(const FGeometry& AllottedGeometry, const EListItemAlignment ListItemAlignment) const;

	/** @return the horizontal padding applied to all the items on a line */
	SLATE_API float GetLinePadding(const FGeometry& AllottedGeometry, const int32 LineStartIndex) const;

	/** Tells the list panel whether items in the list are pending a refresh */
	SLATE_API void SetRefreshPending( bool IsPendingRefresh );

	/** Returns true if this list panel is pending a refresh, false otherwise */
	SLATE_API bool IsRefreshPending() const;

	/** See ItemHeight attribute */
	SLATE_API void SetItemHeight(TAttribute<float> Height);

	/** See ItemWidth attribute */
	SLATE_API void SetItemWidth(TAttribute<float> Width);

	/** See ItemAlignment attribute */
	SLATE_API void SetItemAlignment(TAttribute<EListItemAlignment> Alignment);

	/** See FixedNumItemsPerLine attribute */
	SLATE_API void SetFixedNumItemsPerLine(TAttribute<int32> NumItemsPerLine);

	/** @return the fixed items-per-line count; values <= 0 mean the count comes from how many items fit per line */
	SLATE_API int32 GetFixedNumItemsPerLine() const;

	/** See EntrySpacing attribute */
	SLATE_API void SetEntrySpacing(TAttribute<float> InEntrySpacing);

	/** @return the spacing between entries along the scroll axis. Only relevant for evenly sized list cells. */
	SLATE_API float GetEntrySpacing() const;

	/** See IncludeLeadingTrailingSpacing attribute */
	SLATE_API void SetIncludeLeadingTrailingSpacing(TAttribute<bool> InIncludeLeadingTrailingSpacing);

	/** @return whether evenly sized list cells also reserve spacing at the leading and trailing edges */
	SLATE_API bool GetIncludeLeadingTrailingSpacing() const;

	/** See EntryAspectRatio attribute */
	SLATE_API void SetEntryAspectRatio(TAttribute<float> InEntryAspectRatio);

	/** @return the width divided by height that evenly sized list cells keep; zero means entries take the allotted line-axis size */
	SLATE_API float GetEntryAspectRatio() const;

	/** @return true if this panel should arrange items as tiles placed alongside one another in each line */
	SLATE_API bool ShouldArrangeAsTiles() const;

	/** @return true if this non-tile list sizes its entries evenly from the allotted area and a fixed count */
	SLATE_API bool ShouldSizeListItemsEvenly() const;

	/** @return the scroll-axis extent of one evenly sized list cell: the allotted area minus spacing gaps, divided by the fixed count */
	SLATE_API float GetEvenlySizedListItemExtent(const FGeometry& AllottedGeometry) const;

	/** @return the scroll-axis extent of one evenly sized list cell for the given allotted scroll-axis size */
	SLATE_API float GetEvenlySizedListItemExtent(float AllottedScrollAxisSize) const;

	/** @return the line-axis extent that keeps the entry aspect ratio for an evenly sized cell of the given scroll-axis extent, or 0 when no ratio is set */
	SLATE_API float GetEvenlySizedListItemLineAxisExtent(float CellExtent) const;

protected:

	/** @return the fixed items-per-line count when > 0; otherwise floor(allotted / item size), or 0 for a non-positive item size */
	SLATE_API int32 GetNumItemsPerLine(float AllottedLineAxisSize, float ItemLineAxisSize) const;

protected:
	/** The children being arranged by this panel */
	TPanelChildren<FSlot> Children;
	
	/**
	 * The offset of the view area from the top of the list in item heights.
	 * Translate to physical units based on first line in list.
	 */
	float FirstLineScrollOffset = 0.f;

	/** Amount scrolled past beginning/end of list in Slate Units. */
	float OverscrollAmount = 0.f;

	/** The preferred number of lines that this widget should have orthogonal to the scroll axis. Only relevant for tile views. */
	int32 PreferredNumLines = 1;

	/** Line-axis size from the last Tick, letting measures compute the line count on demand. */
	float LastAllottedLineAxisSize = 0.f;

	/** Scroll-axis size from the last Tick, letting measures compute the fixed-ratio cell of an evenly sized list on demand. */
	float LastAllottedScrollAxisSize = 0.f;

	/** Overall orientation of the list for layout and scrolling. Only relevant for tile views. */
	EOrientation Orientation;

	/**
	 * When true, a refresh of the table view control that is using this panel is pending.
	 * Some of the widgets in this panel are associated with items that may no longer be sound data.
	 */
	bool bIsRefreshPending = false;

private:
	/** How should be horizontally aligned? Only relevant for tile views. */
	TSlateAttribute<EListItemAlignment> ItemAlignmentAttribute;

	/** The uniform item width used to arrange the children. Only relevant for tile views. */
	TSlateAttribute<float> ItemWidthAttribute;

	/** The uniform item height used to arrange the children */
	TSlateAttribute<float> ItemHeightAttribute;

	/** Total number of items that the tree wants to visualize */
	TSlateAttribute<int32> NumDesiredItemsAttribute;

	/** When > 0, lines wrap after exactly this many items rather than after as many items as fit. Only relevant for tile views. */
	TSlateAttribute<int32> FixedNumItemsPerLineAttribute;

	/** Spacing between entries along the scroll axis. Only relevant for evenly sized list cells. */
	TSlateAttribute<float> EntrySpacingAttribute;

	/** Whether evenly sized list cells also reserve spacing at the leading and trailing edges of the allotted area. */
	TSlateAttribute<bool> IncludeLeadingTrailingSpacingAttribute;

	/** Width divided by height that evenly sized list cells keep on the line axis; zero disables it. */
	TSlateAttribute<float> EntryAspectRatioAttribute;

	/** Shared with rows through this panel's metadata; while disarmed, OnPaint skips all paint-on-top handling. */
	TSharedRef<FTableRowOwnerPaintOnTopMetaData> PaintOnTopMetaData;
};
