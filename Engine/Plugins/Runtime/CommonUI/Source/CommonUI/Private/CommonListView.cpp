// Copyright Epic Games, Inc. All Rights Reserved.

#include "CommonListView.h"
#include "CommonWidgetPaletteCategories.h"
#include "HAL/IConsoleManager.h"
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
