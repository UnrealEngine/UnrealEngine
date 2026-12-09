// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SVerseAssetComponentCombo.h"

#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Component.h"
#include "Components/AssetComponentHelpers.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "Entity.h"
#include "EntityTypeRegistry.h"
#include "Modules/ModuleManager.h"
#include "SVerseSubclassPicker.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "VerseAssetComponentCombo"

const float SVerseAssetComponentComboSimple::IconSize = 16.0f;
const float SVerseAssetComponentComboSimple::ThumbnailSizeHeader = 30.0f;
const float SVerseAssetComponentComboSimple::ThumbnailSizeTooltip = 110.0f;

void SVerseAssetComponentComboSimple::Construct(const FArguments& InArgs, UVerseClass* InAssetComponentClass)
{
	OnNewAssetComponentTypeSelected = InArgs._OnNewAssetComponentTypeSelected;
	
	// Two modes:
	// A) If the passed in class is an AssetComponent Base Class (ie. something like mesh_component)
	//    then the button will let you select a subclass of that type to replace
	//    Often, this would be in the case of multi-select where the components are different asset components with the same base type
	// B) If the passed in class is an AssetComponent Asset Class (ie. a type that defines a component which is a type of mesh_component)
	//    Then the button will get additional capabilities of letting the user browse to the asset
	//    Often this would be in the case of single select or multi-edit where the components are the same type
	
	bool bBuildButton = false;
	if(FAssetComponentHelpers::IsAssetComponentAssetClass(InAssetComponentClass))
	{
		TargetAssetClassWeak = InAssetComponentClass;
		AssetComponentBaseClassWeak = FAssetComponentHelpers::GetAssetComponentBaseClass(InAssetComponentClass);
		
		bBuildButton = true; 
	}
	else if (FAssetComponentHelpers::IsAssetComponentBaseClass(InAssetComponentClass))
	{
		AssetComponentBaseClassWeak = InAssetComponentClass;
		bBuildButton = true;
	}
	
	if (bBuildButton)
	{		
		ComboButton = SNew(SComboButton)
			.ButtonStyle(FAppStyle::Get(), "DetailsView.NameAreaButton")
			.HasDownArrow(false)
			.ContentPadding(FMargin(0, 2))
			.ToolTipText(LOCTEXT("ReplaceComponentAsset", "Replace component asset"))
			.OnGetMenuContent(this, &SVerseAssetComponentComboSimple::ConstructSubclassSelectorMenu)
			.ButtonContent()
			[
				SNew(SBox)
				.Padding(0)
				.WidthOverride(IconSize)
				.HeightOverride(IconSize)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Convert"))
				]
			];
	}
	
	if (ComboButton)
	{
		ChildSlot
		[
			ComboButton.ToSharedRef()
		];
	}
	else
	{
		ChildSlot
		[
			SNullWidget::NullWidget
		];
	}
}

TSharedRef<SComboButton> SVerseAssetComponentComboSimple::ConstructSwapComponentButton()
{
	return
		SNew(SComboButton)
		.ButtonStyle(FAppStyle::Get(), "DetailsView.NameAreaButton")
		.HasDownArrow(false)
		.ContentPadding(0)
		.ToolTipText(LOCTEXT("ReplaceAssetComponentToolTip", "Replace this asset component"))
		.OnGetMenuContent(this, &SVerseAssetComponentComboSimple::ConstructSubclassSelectorMenu)
		.ButtonContent()
		[
			SNew(SBox)
			.Padding(0)
			.WidthOverride(IconSize)
			.HeightOverride(IconSize)
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.Convert"))
			]
		];
}

TSharedRef<SWidget> SVerseAssetComponentComboSimple::ConstructSubclassSelectorMenu()
{
	using namespace UE::Editor::DataStorage;

	UClass* AssetComponentBaseClass = AssetComponentBaseClassWeak.Get();

	if (AssetComponentBaseClass == nullptr)
	{
		return SNullWidget::NullWidget;
	}

	FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");

	TSharedRef<SVerseSubclassPicker> VerseSubclassPicker =
		SNew(SVerseSubclassPicker, FEntityComponentTypeRegistry::Get(), AssetComponentBaseClass)
		.AddMetaData(MakeWidgetScopeMetaData(GetWidgetScopeRow(*this)))
		.OnSubclassSelected(this, &SVerseAssetComponentComboSimple::OnComponentClassSelected);
	SubclassPicker = VerseSubclassPicker;
	
	if (ComboButton.IsValid())
	{
		ComboButton->SetMenuContentWidgetToFocus(VerseSubclassPicker->GetWidgetToFocusInMenu());
	}
	return VerseSubclassPicker;
}

void SVerseAssetComponentComboSimple::OnComponentClassSelected(UClass* SelectedComponentClass, EVerseClassCreateAction::Type InCreateAction)
{
	if (OnNewAssetComponentTypeSelected.IsBound() && SelectedComponentClass->IsChildOf<verse::component>())
	{
		OnNewAssetComponentTypeSelected.Execute(SelectedComponentClass);
	}
	
	if (ComboButton.IsValid())
	{
		ComboButton->SetIsOpen(false);
	}
}

#undef LOCTEXT_NAMESPACE