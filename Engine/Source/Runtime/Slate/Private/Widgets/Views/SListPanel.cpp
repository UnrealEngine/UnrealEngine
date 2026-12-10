// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
 
#include "Widgets/Views/SListPanel.h"
#include "HAL/IConsoleManager.h"
#include "Layout/ArrangedChildren.h"
#include "Types/PaintArgs.h"
#include "Widgets/Views/ITableRow.h"
#include "Widgets/Views/STableViewBase.h"


// Used to subtract a tiny amount from the available dimension to avoid floating point precision problems when arranging children
static const float FloatingPointPrecisionOffset = 0.001f;

static bool GListPanelOnDemandPreferredNumLines = true;
static FAutoConsoleVariableRef CVarListPanelOnDemandPreferredNumLines(
	TEXT("Slate.ListPanel.OnDemandPreferredNumLines"),
	GListPanelOnDemandPreferredNumLines,
	TEXT("Measures compute the preferred line count on demand instead of trusting the Tick-cached value, which is stale for pooled panels."));

SLATE_IMPLEMENT_WIDGET(SListPanel)
void SListPanel::PrivateRegisterAttributes(FSlateAttributeInitializer& AttributeInitializer)
{
	FSlateWidgetSlotAttributeInitializer Initializer = SLATE_ADD_PANELCHILDREN_DEFINITION(AttributeInitializer, Children);
	FSlot::RegisterAttributes(Initializer);

	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "ItemWidth", ItemWidthAttribute, EInvalidateWidgetReason::Layout);
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "ItemHeight", ItemHeightAttribute, EInvalidateWidgetReason::Layout);
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "NumDesiredItems", NumDesiredItemsAttribute, EInvalidateWidgetReason::Layout);
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "ItemAlignment", ItemAlignmentAttribute, EInvalidateWidgetReason::Layout);
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "FixedNumItemsPerLine", FixedNumItemsPerLineAttribute, EInvalidateWidgetReason::Layout);
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "EntrySpacing", EntrySpacingAttribute, EInvalidateWidgetReason::Layout);
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "IncludeLeadingTrailingSpacing", IncludeLeadingTrailingSpacingAttribute, EInvalidateWidgetReason::Layout);
	SLATE_ADD_MEMBER_ATTRIBUTE_DEFINITION_WITH_NAME(AttributeInitializer, "EntryAspectRatio", EntryAspectRatioAttribute, EInvalidateWidgetReason::Layout);
}

SListPanel::SListPanel()
	: Children(this)
	, ItemAlignmentAttribute(*this)
	, ItemWidthAttribute(*this, 16.0f)
	, ItemHeightAttribute(*this, 0.0f)
	, NumDesiredItemsAttribute(*this, 0)
	, FixedNumItemsPerLineAttribute(*this, 0)
	, EntrySpacingAttribute(*this, 0.f)
	, IncludeLeadingTrailingSpacingAttribute(*this, false)
	, EntryAspectRatioAttribute(*this, 0.f)
	, PaintOnTopMetaData(MakeShared<FTableRowOwnerPaintOnTopMetaData>())
{
}

SListPanel::~SListPanel() = default;

void SListPanel::Construct( const FArguments& InArgs )
{
	ItemWidthAttribute.Assign(*this, InArgs._ItemWidth);
	ItemHeightAttribute.Assign(*this, InArgs._ItemHeight);
	NumDesiredItemsAttribute.Assign(*this, InArgs._NumDesiredItems);
	ItemAlignmentAttribute.Assign(*this, InArgs._ItemAlignment);
	FixedNumItemsPerLineAttribute.Assign(*this, InArgs._FixedNumItemsPerLine);
	EntrySpacingAttribute.Assign(*this, InArgs._EntrySpacing);
	IncludeLeadingTrailingSpacingAttribute.Assign(*this, InArgs._IncludeLeadingTrailingSpacing);
	EntryAspectRatioAttribute.Assign(*this, InArgs._EntryAspectRatio);
	Orientation = InArgs._ListOrientation;
	Children.AddSlots(MoveTemp(const_cast<TArray<FSlot::FSlotArguments>&>(InArgs._Slots)));
	AddMetadata(PaintOnTopMetaData);
}

SListPanel::FSlot::FSlotArguments SListPanel::Slot()
{
	return FSlot::FSlotArguments(MakeUnique<FSlot>());
}
	
SListPanel::FScopedWidgetSlotArguments SListPanel::AddSlot(int32 InsertAtIndex)
{
	return FScopedWidgetSlotArguments{ MakeUnique<FSlot>(), Children, InsertAtIndex };
}

int32 SListPanel::OnPaint( const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const
{
	// Rows arm this whenever their paint-on-top state may change, so lists that never raise a row skip the scan below.
	if (!PaintOnTopMetaData->bMayHaveRowsPaintingOnTop)
	{
		return SPanel::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
	}

	FArrangedChildren ArrangedChildren(EVisibility::Visible);
	ArrangeChildren(AllottedGeometry, ArrangedChildren);

	const FPaintArgs NewArgs = Args.WithNewParent(this);
	const bool bShouldBeEnabled = ShouldBeEnabled(bParentEnabled);

	// Paint the normal rows in a single pass, collecting the few raised rows to paint afterwards as tiers.
	TArray<int32, TInlineAllocator<4>> SelectedChildIndices;
	TArray<int32, TInlineAllocator<4>> HoveredChildIndices;
	int32 MaxLayerId = LayerId;
	for (int32 ChildIndex = 0; ChildIndex < ArrangedChildren.Num(); ++ChildIndex)
	{
		const FArrangedWidget& CurWidget = ArrangedChildren[ChildIndex];
		ETableRowPaintOnTopState PaintState = ETableRowPaintOnTopState::None;
		if (TSharedPtr<FTableRowPaintOnTopMetaData> PaintOnTop = CurWidget.Widget->GetMetaData<FTableRowPaintOnTopMetaData>())
		{
			PaintState = PaintOnTop->Row->GetPaintOnTopState();
		}

		if (PaintState == ETableRowPaintOnTopState::Selected)
		{
			SelectedChildIndices.Add(ChildIndex);
		}
		else if (PaintState == ETableRowPaintOnTopState::Hovered)
		{
			HoveredChildIndices.Add(ChildIndex);
		}
		else if (!IsChildWidgetCulled(MyCullingRect, CurWidget))
		{
			const int32 CurWidgetsMaxLayerId = CurWidget.Widget->Paint(NewArgs, CurWidget.Geometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bShouldBeEnabled);
			MaxLayerId = FMath::Max(MaxLayerId, CurWidgetsMaxLayerId);
		}
	}

	if (SelectedChildIndices.IsEmpty() && HoveredChildIndices.IsEmpty())
	{
		// Nothing is raised anymore; disarm so subsequent paints take the fast path until a row re-arms it.
		PaintOnTopMetaData->bMayHaveRowsPaintingOnTop = false;
		return MaxLayerId;
	}

	auto PaintChildrenAtIndices = [this, &ArrangedChildren, &NewArgs, &MyCullingRect, &OutDrawElements, &InWidgetStyle, bShouldBeEnabled](const TArray<int32, TInlineAllocator<4>>& ChildIndices, int32 ChildLayerId, int32 MaxLayerId)
	{
		for (int32 ChildIndex : ChildIndices)
		{
			const FArrangedWidget& CurWidget = ArrangedChildren[ChildIndex];
			if (!IsChildWidgetCulled(MyCullingRect, CurWidget))
			{
				const int32 CurWidgetsMaxLayerId = CurWidget.Widget->Paint(NewArgs, CurWidget.Geometry, MyCullingRect, OutDrawElements, ChildLayerId, InWidgetStyle, bShouldBeEnabled);
				MaxLayerId = FMath::Max(MaxLayerId, CurWidgetsMaxLayerId);
			}
		}
		return MaxLayerId;
	};

	// Each tier starts just above the measured max layer of the tiers below, so a raised row's whole widget tree
	// paints (and hit tests) above the whole trees of the rows beneath it, and the hovered row beats selected rows.
	MaxLayerId = PaintChildrenAtIndices(SelectedChildIndices, MaxLayerId + 1, MaxLayerId);
	MaxLayerId = PaintChildrenAtIndices(HoveredChildIndices, MaxLayerId + 1, MaxLayerId);
	return MaxLayerId;
}

void SListPanel::OnArrangeChildren( const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren ) const
{
	if (Children.Num() > 0)
	{
		const FTableViewDimensions AllottedDimensions(Orientation, AllottedGeometry.GetLocalSize());
		FTableViewDimensions DimensionsSoFar(Orientation);

		if (ShouldArrangeAsTiles())
		{
			// This is a tile view list - arrange items side by side along the line axis until there is no more room, then create a new line along the scroll axis.
			const EListItemAlignment ListItemAlignment = ItemAlignmentAttribute.Get();
			const int32 FixedNumItemsPerLine = FixedNumItemsPerLineAttribute.Get();
			const float ItemPadding = GetItemPadding(AllottedGeometry, ListItemAlignment);
			const float HalfItemPadding = ItemPadding * 0.5f;

			const FTableViewDimensions LocalItemSize = GetItemSize(AllottedGeometry, ListItemAlignment);
			DimensionsSoFar.ScrollAxis = -FMath::FloorToInt(FirstLineScrollOffset * LocalItemSize.ScrollAxis) - OverscrollAmount;

			bool bIsNewLine = true;
			for (int32 ItemIndex = 0; ItemIndex < Children.Num(); ++ItemIndex)
			{
				if (bIsNewLine)
				{
					if (ListItemAlignment == EListItemAlignment::RightAligned || ListItemAlignment == EListItemAlignment::CenterAligned)
					{
						const float LinePadding = GetLinePadding(AllottedGeometry, ItemIndex);
						const bool IsVisible = Children[ItemIndex].GetWidget()->GetVisibility().IsVisible();
						if (ListItemAlignment == EListItemAlignment::RightAligned)
						{
							DimensionsSoFar.LineAxis += IsVisible ? LinePadding : 0;
						}
						else
						{
							const float HalfLinePadding = LinePadding * 0.5f;
							DimensionsSoFar.LineAxis += IsVisible ? HalfLinePadding : 0;
						}
					}

					bIsNewLine = false;
				}

				FTableViewDimensions ChildOffset = DimensionsSoFar;
				ChildOffset.LineAxis += HalfItemPadding;
				ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(Children[ItemIndex].GetWidget(), ChildOffset.ToVector2D(), LocalItemSize.ToVector2D()));

				DimensionsSoFar.LineAxis += LocalItemSize.LineAxis + ItemPadding;

				// With a fixed items-per-line count, wrap by count rather than by measured width so float error or oversized tiles cannot change a line's item count.
				const bool bLineSizeExceeded = DimensionsSoFar.LineAxis + LocalItemSize.LineAxis + ItemPadding > AllottedDimensions.LineAxis;
				const bool bIsLineFull = FixedNumItemsPerLine > 0 ? (ItemIndex + 1) % FixedNumItemsPerLine == 0 : bLineSizeExceeded;
				if (bIsLineFull)
				{
					DimensionsSoFar.LineAxis = 0;
					DimensionsSoFar.ScrollAxis += LocalItemSize.ScrollAxis;
					bIsNewLine = true;
				}
			}
		}
		else if (const float CellExtent = ShouldSizeListItemsEvenly() ? GetEvenlySizedListItemExtent(AllottedGeometry) : 0.f; CellExtent > 0.f)
		{
			// Entries occupy uniform cells computed from the allotted area and the fixed count; the alignment
			// decides how each entry fills its cell. Invisible entries keep their cell so the pitch stays uniform.
			// A zero cell (unsized geometry, or padding that swallows the area) uses the plain list path instead.
			const EListItemAlignment ListItemAlignment = ItemAlignmentAttribute.Get();
			const float CellAdvance = CellExtent + GetEntrySpacing();
			const float LeadingSpacing = IncludeLeadingTrailingSpacingAttribute.Get() ? GetEntrySpacing() : 0.f;
			const float RatioLineAxisExtent = GetEvenlySizedListItemLineAxisExtent(CellExtent);
			const float CellLineAxisExtent = RatioLineAxisExtent > 0.f ? RatioLineAxisExtent : AllottedDimensions.LineAxis;

			DimensionsSoFar.ScrollAxis = LeadingSpacing - FMath::FloorToInt(FirstLineScrollOffset * CellAdvance) - OverscrollAmount;

			for (int32 ItemIndex = 0; ItemIndex < Children.Num(); ++ItemIndex)
			{
				const TSharedRef<SWidget>& ChildWidget = Children[ItemIndex].GetWidget();
				const FTableViewDimensions ChildDesiredDimensions(Orientation, ChildWidget->GetDesiredSize());

				FTableViewDimensions FinalWidgetDimensions(Orientation);
				FinalWidgetDimensions.LineAxis = CellLineAxisExtent;

				float OffsetInCell = 0.f;
				if (ListItemAlignment == EListItemAlignment::LeftAligned || ListItemAlignment == EListItemAlignment::RightAligned || ListItemAlignment == EListItemAlignment::CenterAligned || ListItemAlignment == EListItemAlignment::EvenlyDistributed)
				{
					FinalWidgetDimensions.ScrollAxis = FMath::Min(ChildDesiredDimensions.ScrollAxis, CellExtent);
					if (ListItemAlignment == EListItemAlignment::RightAligned)
					{
						OffsetInCell = CellExtent - FinalWidgetDimensions.ScrollAxis;
					}
					else if (ListItemAlignment != EListItemAlignment::LeftAligned)
					{
						OffsetInCell = (CellExtent - FinalWidgetDimensions.ScrollAxis) * 0.5f;
					}
				}
				else
				{
					FinalWidgetDimensions.ScrollAxis = CellExtent;
				}

				FTableViewDimensions ChildOffset = DimensionsSoFar;
				ChildOffset.ScrollAxis += OffsetInCell;
				ArrangedChildren.AddWidget(AllottedGeometry.MakeChild(ChildWidget, ChildOffset.ToVector2D(), FinalWidgetDimensions.ToVector2D()));

				DimensionsSoFar.ScrollAxis += CellAdvance;
			}
		}
		else
		{
			// This is a normal list, arrange items in a line along the scroll axis
			float ScrollAxisOffset = 0.0f;
			const int32 NumWholeWidgetsOffset = FMath::Min(FMath::Floor(FirstLineScrollOffset), Children.Num());
			for (int32 ItemIndex = 0; ItemIndex < NumWholeWidgetsOffset; ++ItemIndex)
			{
				const FTableViewDimensions CurrentChildDimensions(Orientation, Children[ItemIndex].GetWidget()->GetDesiredSize());
				ScrollAxisOffset += CurrentChildDimensions.ScrollAxis;
			}

			const int32 FractionalWidgetIndex = NumWholeWidgetsOffset;
			if (Children.IsValidIndex(FractionalWidgetIndex))
			{
				const FTableViewDimensions OffsetFractionChildDimensions(Orientation, Children[FractionalWidgetIndex].GetWidget()->GetDesiredSize());
				ScrollAxisOffset += FMath::Frac(FirstLineScrollOffset) * OffsetFractionChildDimensions.ScrollAxis;
			}

			DimensionsSoFar.ScrollAxis = -FMath::FloorToInt(ScrollAxisOffset) - OverscrollAmount;

			for (int32 ItemIndex = 0; ItemIndex < Children.Num(); ++ItemIndex)
			{
				const FTableViewDimensions WidgetDesiredDimensions(Orientation, Children[ItemIndex].GetWidget()->GetDesiredSize());
				const bool bIsVisible = Children[ItemIndex].GetWidget()->GetVisibility().IsVisible();
				
				FTableViewDimensions FinalWidgetDimensions(Orientation);
				FinalWidgetDimensions.ScrollAxis = bIsVisible ? WidgetDesiredDimensions.ScrollAxis : 0.f;
				FinalWidgetDimensions.LineAxis = AllottedDimensions.LineAxis;

				ArrangedChildren.AddWidget(
					AllottedGeometry.MakeChild(Children[ItemIndex].GetWidget(), DimensionsSoFar.ToVector2D(), FinalWidgetDimensions.ToVector2D())
				);

				DimensionsSoFar.ScrollAxis += FinalWidgetDimensions.ScrollAxis;
			}
		}
	}
}
	
void SListPanel::Tick( const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime )
{
	int32 OldPreferredNumLines = PreferredNumLines;
	const float OldAllottedLineAxisSize = LastAllottedLineAxisSize;
	const float OldAllottedScrollAxisSize = LastAllottedScrollAxisSize;
	const FTableViewDimensions LastAllottedDimensions(Orientation, AllottedGeometry.GetLocalSize());
	LastAllottedLineAxisSize = LastAllottedDimensions.LineAxis;
	LastAllottedScrollAxisSize = LastAllottedDimensions.ScrollAxis;

	if (ShouldArrangeAsTiles())
	{
		const FTableViewDimensions AllottedDimensions(Orientation, AllottedGeometry.GetLocalSize());

		const EListItemAlignment ListItemAlignment = ItemAlignmentAttribute.Get();
		const float ItemPadding = GetItemPadding(AllottedGeometry, ListItemAlignment);
		FTableViewDimensions ItemDimensions = GetItemSize(AllottedGeometry, ListItemAlignment);
		ItemDimensions.LineAxis += ItemPadding;

		const int32 NumChildren = NumDesiredItemsAttribute.Get();
		const int32 FixedNumItemsPerLine = FixedNumItemsPerLineAttribute.Get();

		if (FixedNumItemsPerLine > 0 && NumChildren > 0)
		{
			PreferredNumLines = FMath::CeilToInt(NumChildren / (float)FixedNumItemsPerLine);
		}
		else if (ItemDimensions.LineAxis > 0.0f && NumChildren > 0)
		{
			const int32 NumItemsPerLine = GListPanelOnDemandPreferredNumLines
				? FMath::Clamp(GetNumItemsPerLine(AllottedDimensions.LineAxis, GetDesiredItemDimensions().LineAxis), 1, NumChildren)
				: FMath::Clamp(FMath::CeilToInt(AllottedDimensions.LineAxis / ItemDimensions.LineAxis) - 1, 1, NumChildren);
			PreferredNumLines = FMath::CeilToInt(NumChildren / (float)NumItemsPerLine);
		}
		else
		{
			PreferredNumLines = 1;
		}
	}
	else
	{
		PreferredNumLines = NumDesiredItemsAttribute.Get();
	}

	const float DesiredItemLineAxis = GetDesiredItemDimensions().LineAxis;
	const bool bMeasureInputChanged = GListPanelOnDemandPreferredNumLines && ShouldArrangeAsTiles()
		&& GetNumItemsPerLine(OldAllottedLineAxisSize, DesiredItemLineAxis) != GetNumItemsPerLine(LastAllottedLineAxisSize, DesiredItemLineAxis);
	// A fixed-ratio list measures its line axis from the scroll-axis size, so a resize along that axis re-measures too.
	const bool bRatioCellChanged = OldAllottedScrollAxisSize != LastAllottedScrollAxisSize && ShouldSizeListItemsEvenly() && GetEvenlySizedListItemLineAxisExtent(GetEvenlySizedListItemExtent(LastAllottedScrollAxisSize)) > 0.f;
	if (OldPreferredNumLines != PreferredNumLines || bMeasureInputChanged || bRatioCellChanged)
	{
		UE_CLOGF(OldPreferredNumLines != PreferredNumLines, LogListScroll, Verbose, "PreferredNumLinesFlip: panel=%p %d -> %d allottedLine=%.0f", this, OldPreferredNumLines, PreferredNumLines, LastAllottedLineAxisSize);
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

FVector2D SListPanel::ComputeDesiredSize( float ) const
{
	FTableViewDimensions DesiredListPanelDimensions(Orientation);

	if (ShouldArrangeAsTiles())
	{
		FTableViewDimensions ItemDimensions = GetDesiredItemDimensions();
		const int32 FixedNumItemsPerLine = FixedNumItemsPerLineAttribute.Get();

		// With a fixed items-per-line count, ask for a full line so size-to-content parents do not shrink the row.
		DesiredListPanelDimensions.LineAxis = FixedNumItemsPerLine > 0 ? ItemDimensions.LineAxis * FixedNumItemsPerLine : ItemDimensions.LineAxis;
		DesiredListPanelDimensions.ScrollAxis = ItemDimensions.ScrollAxis;

		// A fixed count makes the line count knowable before the first tick, when widgets generated
		// on demand are measured while the Tick-cached PreferredNumLines is still stale.
		const int32 NumDesiredItems = NumDesiredItemsAttribute.Get();
		if (FixedNumItemsPerLine > 0 && NumDesiredItems > 0)
		{
			DesiredListPanelDimensions.ScrollAxis *= FMath::CeilToInt(NumDesiredItems / (float)FixedNumItemsPerLine);
			return FVector2D(DesiredListPanelDimensions.ToVector2D());
		}

		// An emptied panel is one line tall, which is what Tick will cache next frame.
		if (GListPanelOnDemandPreferredNumLines && NumDesiredItems <= 0)
		{
			return FVector2D(DesiredListPanelDimensions.ToVector2D());
		}

		// Same on-demand principle for flowing tiles: pooled panels are often measured while the
		// Tick-cached line count still reflects the previous content.
		if (GListPanelOnDemandPreferredNumLines && NumDesiredItems > 0 && ItemDimensions.LineAxis > 0.f && LastAllottedLineAxisSize > 0.f)
		{
			const int32 NumItemsPerLine = FMath::Clamp(GetNumItemsPerLine(LastAllottedLineAxisSize, ItemDimensions.LineAxis), 1, NumDesiredItems);
			DesiredListPanelDimensions.ScrollAxis *= FMath::CeilToInt(NumDesiredItems / (float)NumItemsPerLine);
			return FVector2D(DesiredListPanelDimensions.ToVector2D());
		}
	}
	else if (Children.Num() > 0)
	{
		// Simply the sum of all the children along the scroll axis and the largest width along the line axis.
		for (int32 ItemIndex = 0; ItemIndex < Children.Num(); ++ItemIndex)
		{
			// Notice that we do not respect child Visibility - it's not useful for ListPanels.
			FTableViewDimensions ChildDimensions(Orientation, Children[ItemIndex].GetWidget()->GetDesiredSize());
			DesiredListPanelDimensions.ScrollAxis += ChildDimensions.ScrollAxis;
			DesiredListPanelDimensions.LineAxis = FMath::Max(DesiredListPanelDimensions.LineAxis, ChildDimensions.LineAxis);
		}

		if (ShouldSizeListItemsEvenly())
		{
			// One view of entries at their natural size. The allotted size would feed back into itself under size-to-content
			// parents, and mixed natural sizes can shift this as rows recycle: evenly sized lists target fixed-extent parents.
			const int32 NumItemsPerView = FixedNumItemsPerLineAttribute.Get();
			const float AverageEntryExtent = DesiredListPanelDimensions.ScrollAxis / Children.Num();
			const int32 NumGaps = NumItemsPerView - 1 + (IncludeLeadingTrailingSpacingAttribute.Get() ? 2 : 0);
			DesiredListPanelDimensions.ScrollAxis = NumItemsPerView * AverageEntryExtent + NumGaps * GetEntrySpacing();

			// An entry aspect ratio ties the line axis to the cell, which only last Tick's geometry can size, as the tile path does for its lines.
			const float RatioLineAxisExtent = GetEvenlySizedListItemLineAxisExtent(GetEvenlySizedListItemExtent(LastAllottedScrollAxisSize));
			if (RatioLineAxisExtent > 0.f)
			{
				DesiredListPanelDimensions.LineAxis = RatioLineAxisExtent;
			}
			return FVector2D(DesiredListPanelDimensions.ToVector2D());
		}

		DesiredListPanelDimensions.ScrollAxis /= Children.Num();
	}

	// Plain lists know their line count without geometry; bypass the possibly stale Tick cache.
	const int32 NumLines = (GListPanelOnDemandPreferredNumLines && !ShouldArrangeAsTiles())
		? FMath::Max(0, NumDesiredItemsAttribute.Get())
		: PreferredNumLines;
	DesiredListPanelDimensions.ScrollAxis *= NumLines;
	return FVector2D(DesiredListPanelDimensions.ToVector2D());
}

FChildren* SListPanel::GetAllChildren()
{
	return &Children;
}

FChildren* SListPanel::GetChildren()
{
	if (bIsRefreshPending)
	{
		// When a refresh is pending it is unsafe to cache the desired sizes of our children because
		// they may be representing unsound data structures. Any delegates/attributes accessing unsound
		// data will cause a crash.
		return &FNoChildren::NoChildrenInstance;
	}
	else
	{
		return &Children;
	}
	
}

void SListPanel::SetFirstLineScrollOffset(float InFirstLineScrollOffset)
{
	if (FirstLineScrollOffset != InFirstLineScrollOffset)
	{
		FirstLineScrollOffset = InFirstLineScrollOffset;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

void SListPanel::SetOverscrollAmount( float InOverscrollAmount )
{
	if (OverscrollAmount != InOverscrollAmount)
	{
		OverscrollAmount = InOverscrollAmount;
		Invalidate(EInvalidateWidgetReason::Layout);
	}
}

void SListPanel::ClearItems()
{
	Children.Empty();
}

FTableViewDimensions SListPanel::GetDesiredItemDimensions() const
{
	return FTableViewDimensions(Orientation, ItemWidthAttribute.Get(), ItemHeightAttribute.Get());
}

bool SListPanel::ShouldSizeListItemsEvenly() const
{
	// Only plain lists declare no item size. A tile view with one zero dimension must not fall into this path.
	const FTableViewDimensions DesiredItemDimensions = GetDesiredItemDimensions();
	return DesiredItemDimensions.LineAxis <= 0.f && DesiredItemDimensions.ScrollAxis <= 0.f && FixedNumItemsPerLineAttribute.Get() > 0;
}

float SListPanel::GetEvenlySizedListItemExtent(const FGeometry& AllottedGeometry) const
{
	const int32 NumItemsPerView = FixedNumItemsPerLineAttribute.Get();
	if (NumItemsPerView <= 0)
	{
		return 0.f;
	}

	return GetEvenlySizedListItemExtent(FTableViewDimensions(Orientation, AllottedGeometry.GetLocalSize()).ScrollAxis);
}

float SListPanel::GetEvenlySizedListItemExtent(float AllottedScrollAxisSize) const
{
	const int32 NumItemsPerView = FixedNumItemsPerLineAttribute.Get();
	if (NumItemsPerView <= 0)
	{
		return 0.f;
	}

	const int32 NumGaps = NumItemsPerView - 1 + (IncludeLeadingTrailingSpacingAttribute.Get() ? 2 : 0);
	const float SpacingTotal = NumGaps * GetEntrySpacing();
	return FMath::Max(0.f, (AllottedScrollAxisSize - FloatingPointPrecisionOffset - SpacingTotal) / NumItemsPerView);
}

float SListPanel::GetEvenlySizedListItemLineAxisExtent(float CellExtent) const
{
	const float EntryAspectRatio = EntryAspectRatioAttribute.Get();
	if (CellExtent <= 0.f || EntryAspectRatio <= 0.f)
	{
		return 0.f;
	}

	// The ratio is width over height. A horizontal list's cell extent is its width, a vertical list's is its height.
	return Orientation == Orient_Horizontal ? CellExtent / EntryAspectRatio : CellExtent * EntryAspectRatio;
}

float SListPanel::GetItemPadding(const FGeometry& AllottedGeometry) const
{
	return GetItemPadding(AllottedGeometry, ItemAlignmentAttribute.Get());
}

float SListPanel::GetItemPadding(const FGeometry& AllottedGeometry, const EListItemAlignment ListItemAlignment) const
{
	if (ListItemAlignment == EListItemAlignment::EvenlyDistributed)
	{
		FTableViewDimensions AllottedDimensions(Orientation, AllottedGeometry.GetLocalSize());
		FTableViewDimensions DesiredDimensions = GetDesiredItemDimensions();

		// Only add padding between items if we have more total items that we can fit on a single line.  Otherwise,
		// the padding around items would continue to change proportionately with the (ample) free space along the line axis
		const int32 NumItemsPerLine = GetNumItemsPerLine(AllottedDimensions.LineAxis, DesiredDimensions.LineAxis);

		if (NumItemsPerLine > 0 && Children.Num() >= NumItemsPerLine)
		{
			return FMath::Max(0.f, (AllottedDimensions.LineAxis - FloatingPointPrecisionOffset - (NumItemsPerLine * DesiredDimensions.LineAxis)) / NumItemsPerLine);
		}
	}

	return 0.f;
}

FTableViewDimensions SListPanel::GetItemSize(const FGeometry& AllottedGeometry) const
{
	return GetItemSize(AllottedGeometry, ItemAlignmentAttribute.Get());
}

FTableViewDimensions SListPanel::GetItemSize(const FGeometry& AllottedGeometry, const EListItemAlignment ListItemAlignment) const
{
	const FTableViewDimensions AllottedDimensions(Orientation, AllottedGeometry.GetLocalSize());
	const FTableViewDimensions ItemDimensions = GetDesiredItemDimensions();

	// Only add padding between items if we have more total items that we can fit on a single line.  Otherwise,
	// the padding around items would continue to change proportionately with the (ample) free space in our minor axis
	const int32 NumItemsPerLine = GetNumItemsPerLine(AllottedDimensions.LineAxis, ItemDimensions.LineAxis);

	FTableViewDimensions ExtraDimensions(Orientation);

	// The allotted size check stops a fixed items-per-line count from stretching against empty pre-layout geometry, which would yield zero or negative tile sizes.
	if (NumItemsPerLine > 0 && AllottedDimensions.LineAxis > FloatingPointPrecisionOffset)
	{
		if (ListItemAlignment == EListItemAlignment::Fill || ListItemAlignment == EListItemAlignment::EvenlyWide || ListItemAlignment == EListItemAlignment::EvenlySize)
		{
			// With a fixed items-per-line count the extra can be negative, shrinking tiles so a full line still fits.
			ExtraDimensions.LineAxis = (AllottedDimensions.LineAxis - FloatingPointPrecisionOffset - NumItemsPerLine * ItemDimensions.LineAxis) / NumItemsPerLine;

			if (ListItemAlignment == EListItemAlignment::EvenlySize)
			{
				// A fixed items-per-line count scales the scroll axis proportionally in both directions to preserve the tile aspect ratio.
				// Auto-fit views keep the legacy enlarge ratio (and the proportional shrink ratio, which goes negative past 50% shrink).
				const bool bPreserveAspectRatio = FixedNumItemsPerLineAttribute.Get() > 0 && ItemDimensions.LineAxis > 0.f;
				ExtraDimensions.ScrollAxis = !bPreserveAspectRatio && ExtraDimensions.LineAxis >= 0.f
					? ItemDimensions.ScrollAxis * (ExtraDimensions.LineAxis / (ItemDimensions.LineAxis + ExtraDimensions.LineAxis))
					: ItemDimensions.ScrollAxis * (ExtraDimensions.LineAxis / ItemDimensions.LineAxis);
			}
		}
	}

	return ItemDimensions + ExtraDimensions;
}

float SListPanel::GetLinePadding(const FGeometry& AllottedGeometry, const int32 LineStartIndex) const
{
	const int32 NumItemsLeft = Children.Num() - LineStartIndex;
	if(NumItemsLeft <= 0)
	{
		return 0.0f;
	}

	const FTableViewDimensions AllottedDimensions(Orientation, AllottedGeometry.GetLocalSize());
	const FTableViewDimensions ItemSize = GetItemSize(AllottedGeometry);

	const int32 MaxNumItemsOnLine = GetNumItemsPerLine(AllottedDimensions.LineAxis, ItemSize.LineAxis);
	const int32 NumItemsOnLine = FMath::Min(NumItemsLeft, MaxNumItemsOnLine);

	return FMath::Max(0.f, AllottedDimensions.LineAxis - FloatingPointPrecisionOffset - (NumItemsOnLine * ItemSize.LineAxis));
}

void SListPanel::SetRefreshPending( bool IsPendingRefresh )
{
	bIsRefreshPending = IsPendingRefresh;
}

bool SListPanel::IsRefreshPending() const
{
	return bIsRefreshPending;
}

bool SListPanel::ShouldArrangeAsTiles() const
{
	FTableViewDimensions DesiredItemDimensions = GetDesiredItemDimensions();
	return DesiredItemDimensions.LineAxis > 0 && DesiredItemDimensions.ScrollAxis > 0;
}

int32 SListPanel::GetNumItemsPerLine(float AllottedLineAxisSize, float ItemLineAxisSize) const
{
	const int32 FixedNumItemsPerLine = FixedNumItemsPerLineAttribute.Get();
	if (FixedNumItemsPerLine > 0)
	{
		return FixedNumItemsPerLine;
	}

	return ItemLineAxisSize > 0.f ? FMath::FloorToInt(AllottedLineAxisSize / ItemLineAxisSize) : 0;
}

void SListPanel::SetItemHeight(TAttribute<float> Height)
{
	ItemHeightAttribute.Assign(*this, MoveTemp(Height));
}

void SListPanel::SetItemWidth(TAttribute<float> Width)
{
	ItemWidthAttribute.Assign(*this, MoveTemp(Width));
}

void SListPanel::SetFixedNumItemsPerLine(TAttribute<int32> NumItemsPerLine)
{
	FixedNumItemsPerLineAttribute.Assign(*this, MoveTemp(NumItemsPerLine));
}

int32 SListPanel::GetFixedNumItemsPerLine() const
{
	return FixedNumItemsPerLineAttribute.Get();
}

void SListPanel::SetItemAlignment(TAttribute<EListItemAlignment> Alignment)
{
	ItemAlignmentAttribute.Assign(*this, MoveTemp(Alignment));
}

void SListPanel::SetEntrySpacing(TAttribute<float> InEntrySpacing)
{
	EntrySpacingAttribute.Assign(*this, MoveTemp(InEntrySpacing));
}

float SListPanel::GetEntrySpacing() const
{
	// Negative spacing would let cells overlap or advance backward.
	return FMath::Max(0.f, EntrySpacingAttribute.Get());
}

void SListPanel::SetIncludeLeadingTrailingSpacing(TAttribute<bool> InIncludeLeadingTrailingSpacing)
{
	IncludeLeadingTrailingSpacingAttribute.Assign(*this, MoveTemp(InIncludeLeadingTrailingSpacing));
}

bool SListPanel::GetIncludeLeadingTrailingSpacing() const
{
	return IncludeLeadingTrailingSpacingAttribute.Get();
}

void SListPanel::SetEntryAspectRatio(TAttribute<float> InEntryAspectRatio)
{
	EntryAspectRatioAttribute.Assign(*this, MoveTemp(InEntryAspectRatio));
}

float SListPanel::GetEntryAspectRatio() const
{
	return EntryAspectRatioAttribute.Get();
}
