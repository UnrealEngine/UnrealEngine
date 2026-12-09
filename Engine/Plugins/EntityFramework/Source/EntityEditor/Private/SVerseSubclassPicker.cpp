// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SVerseSubclassPicker.h"

#include "AssetRegistry/AssetData.h"
#include "ClassViewerModule.h"
#include "Components/AssetComponentHelpers.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "EntityTypeRegistry.h"
#include "Modules/ModuleManager.h"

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
	using namespace UE::Editor::DataStorage;

	ParentClass = InParentClass;
	OnSubclassSelectedDelegate = InArgs._OnSubclassSelected;
	SubclassFilter = MakeShared<FSubclassFilter>(ParentClass, InArgs._ClassViewerFilter.Get());

	// The nested picker gates its entries on the scope we were opened in
	const RowHandle ScopeRow = GetWidgetScopeRow(*this);

	// Asset conversion actions (e.g. wrapping sound waves into a MetaSound preset) are listed ahead of the existing subclasses,
	// with a convertible Content Browser selection getting its own entry ahead of the generic pick-assets entries.
	TArray<FVerseClassComboEntryPtr> AdditionalEntries;
	if (InArgs._AllowAssetConversion)
	{
		// The conversion adds a subclass of the parent class, so it is only offered when the caller's filter allows the parent class itself
		// (e.g. the Add Component filter rejects it once every selected entity owns one).
		const TSharedPtr<IClassViewerFilterWithReason> ClassViewerFilter = InArgs._ClassViewerFilter.Get();
		const TSharedRef<FClassViewerFilterFuncs> FilterFuncs = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer").CreateFilterFuncs();

		if (!ClassViewerFilter.IsValid() || ClassViewerFilter->IsClassAllowedWithReason(FClassViewerInitializationOptions(), ParentClass, FilterFuncs, /*OutOptionalFailureReason*/nullptr))
		{
			UClass* const MutableParentClass = const_cast<UClass*>(ParentClass);

			const TArray<FAssetData> SelectedConvertibleAssets = FAssetComponentHelpers::GetConvertibleAssetsFromContentBrowserSelection(ParentClass);
			if (!SelectedConvertibleAssets.IsEmpty())
			{
				AdditionalEntries.Add(FVerseClassComboEntry::MakeConvertSelectedAssetsEntry(MutableParentClass, SelectedConvertibleAssets));
			}

			for (const UClass* ConvertibleAssetClass : FAssetComponentHelpers::GetConvertibleAssetClassesForAssetComponentBaseClass(ParentClass))
			{
				AdditionalEntries.Add(FVerseClassComboEntry::MakeConvertAssetsEntry(MutableParentClass, ConvertibleAssetClass));
			}
		}
	}

	FText ParentClassName = FText::FromString(ParentClass->GetName());
	ChildSlot
	[
		SAssignNew(SubclassPicker, SVerseClassPicker)
		.AddMetaData(MakeWidgetScopeMetaData(ScopeRow))
		.InName(ParentClassName)
		.SearchHint(FText::Format(LOCTEXT("SearchHintFormat", "Search {0}s"), ParentClassName))
		.InClassTypeRegistry(&InTypeRegistry)
		.ClassViewerFilter(SubclassFilter)
		.ClassListEmptyMessage(InArgs._ClassListEmptyMessage)
		.OnVerseClassSelected(this, &SVerseSubclassPicker::PickerClassSelected)
		.AllowNewClass(false)
		.AdditionalEntries(MoveTemp(AdditionalEntries))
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
	OnSubclassSelectedDelegate.ExecuteIfBound(SelectedClass, ClassCreateAction);
}

#undef LOCTEXT_NAMESPACE