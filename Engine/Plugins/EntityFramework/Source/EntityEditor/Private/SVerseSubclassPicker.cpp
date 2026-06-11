// Copyright Epic Games, Inc. All Rights Reserved.

#include "SVerseSubclassPicker.h"

#include "EntityTypeRegistry.h"

#define LOCTEXT_NAMESPACE "VerseSubclassPicker"

bool SVerseSubclassPicker::FSubclassFilter::IsClassAllowed(
	const FClassViewerInitializationOptions& InInitOptions,
	const UClass* InClass,
	TSharedRef<class FClassViewerFilterFuncs> InFilterFuncs)
{
	return IsClassAllowedWithReason(InInitOptions, InClass, InFilterFuncs, /*OutOptionalFailureReason*/nullptr);
}

bool SVerseSubclassPicker::FSubclassFilter::IsClassAllowedWithReason(
	const FClassViewerInitializationOptions& InInitOptions,
	const UClass* InClass,
	TSharedRef<class FClassViewerFilterFuncs> InFilterFuncs,
	FText* OutOptionalFailureReason)
{
	if (OutOptionalFailureReason)
	{
		*OutOptionalFailureReason = FText::GetEmpty();
	}

	if (InClass == ParentClass || !InClass->IsChildOf(ParentClass))
	{
		return false;
	}

	return !ClassViewerFilter || ClassViewerFilter->IsClassAllowedWithReason(InInitOptions, InClass, InFilterFuncs, OutOptionalFailureReason);
}

void SVerseSubclassPicker::Construct(const FArguments& InArgs, FVerseClassTypeRegistry& InTypeRegistry, TNotNull<const UClass*> InParentClass)
{
	ParentClass = InParentClass;
	OnSubclassSelectedDelegate = InArgs._OnSubclassSelected;
	SubclassFilter = MakeShared<FSubclassFilter>(ParentClass, InArgs._ClassViewerFilter.Get());

	FText ParentClassName = FText::FromString(ParentClass->GetName());
	ChildSlot
	[
		SAssignNew(SubclassPicker, SVerseClassPicker)
		.InName(ParentClassName)
		.SearchHint(FText::Format(LOCTEXT("SearchHintFormat", "Search {0}s"), ParentClassName))
		.InClassTypeRegistry(&InTypeRegistry)
		.ClassViewerFilter(SubclassFilter)
		.ClassListEmptyMessage(InArgs._ClassListEmptyMessage)
		.OnVerseClassSelected(this, &SVerseSubclassPicker::PickerClassSelected)
		.AllowNewClass(false)
		.SearchBoxDecorator() [InArgs._SearchBoxDecorator.Widget]
	];

	SubclassPicker->UpdateVerseClassList();
}

TSharedPtr<SWidget> SVerseSubclassPicker::GetWidgetToFocusInMenu() const
{
	return SubclassPicker.IsValid() ? SubclassPicker->GetWidgetToFocusInMenu() : TSharedPtr<SWidget>();
}

void SVerseSubclassPicker::PickerClassSelected(UClass* SelectedClass, EVerseClassCreateAction::Type ClassCreateAction, UObject* AssetOverride)
{
	OnSubclassSelectedDelegate.ExecuteIfBound(SelectedClass);
}

#undef LOCTEXT_NAMESPACE