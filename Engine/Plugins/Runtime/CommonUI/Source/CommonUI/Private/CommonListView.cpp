// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CommonListView.h"
#include "CommonWidgetPaletteCategories.h"
#include "HAL/IConsoleManager.h"
#include "Input/HittestGrid.h"
#include "Layout/ArrangedWidget.h"
#include "SCommonButtonTableRow.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CommonListView)

static bool GCommonListUseOptInEntryReveal = true;
static FAutoConsoleVariableRef CVarCommonListUseOptInEntryReveal(
	TEXT("CommonUI.List.UseOptInEntryReveal"),
	GCommonListUseOptInEntryReveal,
	TEXT("Opted-in entries queue alignment reveals for focused descendants; the reveal owns the cross-entry landing and survives scroll-completion notifications. Off restores the clipped-only reveal."));

bool UE::CommonUI::ShouldUseOptInEntryReveal()
{
	return GCommonListUseOptInEntryReveal;
}

static float GCommonListVisibilityTestTolerance = 1.f;
static FAutoConsoleVariableRef CVarCommonListVisibilityTestTolerance(
	TEXT("CommonUI.List.VisibilityTestTolerance"),
	GCommonListVisibilityTestTolerance,
	TEXT("Pixels a row or tile may extend past its list's edge and still count as fully visible for focus restore and intra-entry navigation. 0 compares edges exactly."));

float UE::CommonUI::GetListVisibilityTestTolerance()
{
	return GCommonListVisibilityTestTolerance;
}

static bool GCommonListKeepEntryNavigationInEntry = true;
static FAutoConsoleVariableRef CVarCommonListKeepEntryNavigationInEntry(
	TEXT("CommonUI.List.KeepEntryNavigationInEntry"),
	GCommonListKeepEntryNavigationInEntry,
	TEXT("Intra-entry and cross-entry navigation only accept a widget inside the entry. Off also accepts any focusable widget in the area of the entry, also a widget drawn behind the list."));

TSharedPtr<SWidget> UE::CommonUI::FindNextFocusableWidgetInEntry(FHittestGrid& HittestGrid, const TSharedRef<SWidget>& SourceWidget, const TSharedRef<SWidget>& EntryRowWidget, EUINavigation Direction, int32 UserIndex)
{
	const FArrangedWidget SourceArranged(SourceWidget, SourceWidget->GetCachedGeometry());
	const FArrangedWidget BoundaryArranged(EntryRowWidget, EntryRowWidget->GetCachedGeometry());

	const FNavigationReply NavigationReply = GCommonListKeepEntryNavigationInEntry ? FNavigationReply::StopWithin(EntryRowWidget) : FNavigationReply::Stop();

	return HittestGrid.FindNextFocusableWidget(SourceArranged, Direction, NavigationReply, BoundaryArranged, UserIndex);
}

//////////////////////////////////////////////////////////////////////////
// UCommonListView
//////////////////////////////////////////////////////////////////////////

UCommonListView::UCommonListView(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetVisibilityInternal(ESlateVisibility::Visible);
	bEnableScrollAnimation = true;
}

void UCommonListView::SetEntrySpacing(float InEntrySpacing)
{
	SetHorizontalEntrySpacing(InEntrySpacing);
	SetVerticalEntrySpacing(InEntrySpacing);
}

#if WITH_EDITOR
const FText UCommonListView::GetPaletteCategory()
{
	return CommonWidgetPaletteCategories::Default;
}
#endif

TSharedRef<STableViewBase> UCommonListView::RebuildListWidget()
{
	return ConstructListView<SCommonListView>();
}

UUserWidget& UCommonListView::OnGenerateEntryWidgetInternal(UObject* Item, TSubclassOf<UUserWidget> DesiredEntryClass, const TSharedRef<STableViewBase>& OwnerTable)
{
	if (DesiredEntryClass->IsChildOf<UCommonButtonBase>())
	{
		return GenerateTypedEntry<UUserWidget, SCommonButtonTableRow<UObject*>>(DesiredEntryClass, OwnerTable);
	}
	return GenerateTypedEntry(DesiredEntryClass, OwnerTable);
}
