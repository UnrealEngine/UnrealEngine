// Copyright Epic Games, Inc. All Rights Reserved.

#include "Filters/CurveEditorFilterBase.h"

#include "CurveEditor.h"
#include "Internationalization/Text.h"
#include "Styling/SlateIconFinder.h"
#include "Templates/SubclassOf.h"

#define LOCTEXT_NAMESPACE "CurveEditorFilterBase"

FText UCurveEditorFilterBase::GetLabel(const TSubclassOf<UCurveEditorFilterBase>& InClass)
{
	const FString* Label = InClass ? InClass->FindMetaData(TEXT("CurveEditorLabel")) : nullptr;
	return Label ? FText::FromString(*Label) : LOCTEXT("Filter.LabelEmpty", "Filter");
}

FText UCurveEditorFilterBase::GetDescription(const TSubclassOf<UCurveEditorFilterBase>& InClass)
{
	const FString* Description = InClass ? InClass->FindMetaData(TEXT("CurveEditorDescription")) : nullptr;
	return Description ? FText::FromString(*Description) : FText::GetEmpty();
}

FSlateIcon UCurveEditorFilterBase::GetIcon(const TSubclassOf<UCurveEditorFilterBase>& InClass)
{
	return FSlateIconFinder::FindIconForClass(InClass.Get());
}

bool UCurveEditorFilterBase::CanApplyFilter_Impl(TSharedRef<FCurveEditor> InCurveEditor)
{
	return InCurveEditor->GetSelection().Count() > 0;
}

#undef LOCTEXT_NAMESPACE