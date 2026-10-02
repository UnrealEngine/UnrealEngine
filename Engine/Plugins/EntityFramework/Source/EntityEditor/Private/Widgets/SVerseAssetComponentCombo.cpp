// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SVerseAssetComponentCombo.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetThumbnail.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Component.h"
#include "Components/AssetComponentHelpers.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "Editor.h"
#include "Entity.h"
#include "EntityOwnedComponentClassFilter.h"
#include "EntityTypeRegistry.h"
#include "Framework/Application/SlateApplication.h"
#include "Modules/ModuleManager.h"
#include "ScopedTransaction.h"
#include "SceneGraphEditorUtil.h"
#include "Styling/SlateIconFinder.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "SVerseSubclassPicker.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "ToolMenus.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SToolTip.h"

#define LOCTEXT_NAMESPACE "VerseAssetComponentCombo"

const float SVerseAssetComponentCombo::IconSize = 16.0f;
const float SVerseAssetComponentCombo::ThumbnailSizeHeader = 30.0f;
const float SVerseAssetComponentCombo::ThumbnailSizeTooltip = 110.0f;

void SVerseAssetComponentCombo::Construct(const FArguments& InArgs, TNotNull<verse::component*> InTargetComponent)
{
	TargetComponentWeak = InTargetComponent;
	OnNewAssetComponentTypeSelected = InArgs._OnNewAssetComponentTypeSelected;

	UClass* AssetComponentBaseClass;
	bool bIsAssetComponentBaseClass;
	if (FAssetComponentHelpers::IsAssetComponentBaseClass(InTargetComponent->GetClass()))
	{
		AssetComponentBaseClass = InTargetComponent->GetClass();
		bIsAssetComponentBaseClass = true;
	}
	else
	{
		AssetComponentBaseClass = FAssetComponentHelpers::GetAssetComponentBaseClass(InTargetComponent);
		bIsAssetComponentBaseClass = false;
	}

	if (AssetComponentBaseClass != nullptr)
	{
		AssetComponentBaseClassWeak = AssetComponentBaseClass;
		TargetAssetPath = FAssetComponentHelpers::GetAssetPathFromComponent(InTargetComponent);
		const UClass* AssetType = FAssetComponentHelpers::GetFirstAssetClassForAssetComponentBaseClass(AssetComponentBaseClass);
		if (bIsAssetComponentBaseClass == false && AssetType != nullptr && TargetAssetPath.IsValid())
		{
			TargetAssetClassWeak = AssetType;
			ComboButton = ConstructUtilityMenuButton(AssetComponentBaseClass);
			ChildSlot
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(0, 2, 10, 2)
				[
					ConstructThunbnailWidget(AssetComponentBaseClass, AssetType)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					ComboButton.ToSharedRef()
				]
			];
		}
		else
		{
			ComboButton = ConstructSwapComponentButton();
			ChildSlot
			[
				ComboButton.ToSharedRef()
			];
		}
	}
	else
	{
		SetVisibility(EVisibility::Collapsed);
	}
}

TSharedRef<SWidget> SVerseAssetComponentCombo::ConstructThunbnailWidget(TNotNull<UClass*> AssetComponentBaseClass, TNotNull<const UClass*> AssetType)
{
	TSharedPtr<SWidget> ThumbnailWidget;
	TArray<FAssetData> TargetAssetDatas;
	GetTargetAssetDatas(TargetAssetDatas);
	if (TargetAssetDatas.Num() == 1)
	{
		FAssetData TargetAssetData = TargetAssetDatas[0];
		TSharedRef<FAssetThumbnail> AssetThumbnail = MakeShared<FAssetThumbnail>(TargetAssetData, ThumbnailSizeHeader, ThumbnailSizeHeader, UThumbnailManager::Get().GetSharedThumbnailPool());
		ThumbnailWidget =  
			SNew(SBox)
			.WidthOverride(ThumbnailSizeHeader)
			.HeightOverride(ThumbnailSizeHeader)
			.Content()
			[
				AssetThumbnail->MakeThumbnailWidget()
			];
	}

	if (ThumbnailWidget.IsValid() == false)
	{
		ThumbnailWidget = 
			SNew(SBox)
			.Padding(0)
			.WidthOverride(ThumbnailSizeHeader)
			.HeightOverride(ThumbnailSizeHeader)
			[
				SNew(SImage)
				.Image(FSlateIconFinder::FindIconBrushForClass(AssetType))
			];
	}

	ThumbnailWidget->SetToolTip(TAttribute<TSharedPtr<IToolTip>>::CreateSP(this, &SVerseAssetComponentCombo::GetCachedThumbnailToolTip));
	return ThumbnailWidget.ToSharedRef();
}

TSharedRef<SComboButton> SVerseAssetComponentCombo::ConstructUtilityMenuButton(TNotNull<UClass*> AssetComponentBaseClass)
{
	
	return
		SNew(SComboButton)
		.ButtonStyle(FAppStyle::Get(), "DetailsView.NameAreaButton")
		.HasDownArrow(false)
		.ContentPadding(FMargin(0, 2))
		.ToolTipText(LOCTEXT("AssetComponentUtilityMenuToolTip", "Asset component utilities"))
		.OnGetMenuContent(this, &SVerseAssetComponentCombo::ConstructUtilityMenu)
		.ButtonContent()
		[
			SNew(SBox)
			.Padding(0)
			.WidthOverride(IconSize)
			.HeightOverride(IconSize)
			[
				SNew(SImage)
				.Image(FSlateIconFinder::FindIconBrushForClass(AssetComponentBaseClass))
			]
		];
}

TSharedRef<SComboButton> SVerseAssetComponentCombo::ConstructSwapComponentButton()
{
	return
		SNew(SComboButton)
		.ButtonStyle(FAppStyle::Get(), "DetailsView.NameAreaButton")
		.HasDownArrow(false)
		.ContentPadding(0)
		.ToolTipText(LOCTEXT("ReplaceAssetComponentToolTip", "Replace this asset component"))
		.OnGetMenuContent(this, &SVerseAssetComponentCombo::ConstructSubclassSelectorMenu)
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

TSharedRef<SWidget> SVerseAssetComponentCombo::ConstructUtilityMenu()
{
	const FName AssetComponentUtilityMenu = "AssetComponentUtilityMenu";
	UToolMenu* AssetComponentUtilityToolMenu = UToolMenus::Get()->RegisterMenu(AssetComponentUtilityMenu, NAME_None, EMultiBoxType::Menu, false);
	AssetComponentUtilityToolMenu->bShouldCloseWindowAfterMenuSelection = false;
	FToolMenuSection& AssetComponentSection = AssetComponentUtilityToolMenu->AddSection("AssetComponentActionsSection", LOCTEXT("AssetComponentActionsLabel", "Asset Component Actions"));
	
	// Browse
	AssetComponentSection.AddMenuEntry(
		"NavigateToAssetInContentBrowser",
		LOCTEXT("BrowseToAssetLabel", "Browse to Asset in Content Browser"),
		LOCTEXT("BrowseToAssetToolTip", "Shows the content browser and navigates to the asset."),
		FSlateIcon( FAppStyle::GetAppStyleSetName(), "Icons.BrowseContent"),
		FUIAction(
			FExecuteAction::CreateSP(this, &SVerseAssetComponentCombo::OnBrowseToAsset),
			FCanExecuteAction()),
		EUserInterfaceActionType::CollapsedButton);

	// Open
	AssetComponentSection.AddMenuEntry(
		"OpenAssetEditor",
		LOCTEXT("OpenAssetEditorLabel", "Open the Editor for this Asset"),
		LOCTEXT("OpenAssetEditorToolTip", "Opens the editor for the referenced asset."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "SystemWideCommands.SummonOpenAssetDialog"),
		FUIAction(
			FExecuteAction::CreateSP(this, &SVerseAssetComponentCombo::OnOpenAsset),
			FCanExecuteAction()),
		EUserInterfaceActionType::CollapsedButton);

	// Replace
	AssetComponentSection.AddMenuEntry(
		"ReplaceAssetComponent",
		LOCTEXT("ReplaceAssetComponentLabel", "Replace this asset component"),
		LOCTEXT("ReplaceAssetComponentMenuToolTip", "Replace this asset component with a component of the same base type."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Convert"),
		FUIAction(
			FExecuteAction::CreateSP(this, &SVerseAssetComponentCombo::OnReplaceComponent),
			FCanExecuteAction()),
		EUserInterfaceActionType::CollapsedButton);

	return SAssignNew(MenuContentContainer, SBox)
		.Content() [ UToolMenus::Get()->GenerateWidget(AssetComponentUtilityToolMenu) ];
}

TSharedRef<SWidget> SVerseAssetComponentCombo::ConstructSubclassSelectorMenu()
{
	using namespace UE::Editor::DataStorage;

	UClass* AssetComponentBaseClass = AssetComponentBaseClassWeak.Get();
	verse::component* TargetComponent = TargetComponentWeak.Get();

	if (AssetComponentBaseClass == nullptr || TargetComponent == nullptr || TargetComponent->GetClass() == nullptr)
	{
		return SNullWidget::NullWidget;
	}

	FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");

	TSharedRef<SVerseSubclassPicker> VerseSubclassPicker =
		SNew(SVerseSubclassPicker, FEntityComponentTypeRegistry::Get(), AssetComponentBaseClass)
		.AddMetaData(MakeWidgetScopeMetaData(GetWidgetScopeRow(*this)))
		.ClassViewerFilter(MakeShared<FEntityOwnedComponentClassFilter>(TargetComponent))
		.OnSubclassSelected(this, &SVerseAssetComponentCombo::OnComponentClassSelected);
	SubclassPicker = VerseSubclassPicker;
	
	if (ComboButton.IsValid())
	{
		ComboButton->SetMenuContentWidgetToFocus(VerseSubclassPicker->GetWidgetToFocusInMenu());
	}
	return VerseSubclassPicker;
}

TSharedPtr<IToolTip> SVerseAssetComponentCombo::GetCachedThumbnailToolTip() const
{
	if (ThumbnailToolTipCache.IsValid() == false)
	{
		verse::component* TargetComponent = TargetComponentWeak.Get();
		UClass* AssetComponentBaseClass = AssetComponentBaseClassWeak.Get();
		const UClass* TargetAssetClass = TargetAssetClassWeak.Get();

		if (TargetComponent == nullptr || AssetComponentBaseClass == nullptr || TargetAssetClass == nullptr)
		{
			return TSharedPtr<IToolTip>();
		}
		
		TArray<FAssetData> TargetAssetDatas;
		if (FAssetComponentHelpers::IsAssetComponentBaseClass(TargetComponent->GetClass()) == false &&
			FAssetComponentHelpers::ShouldAssetComponentBaseClassShowThumbnail(AssetComponentBaseClass))
		{
			GetTargetAssetDatas(TargetAssetDatas);
		}

		TSharedRef<SVerticalBox> ToolTipBox = SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Left)
			.AutoHeight()
			.Padding(0, 0, 0, 10)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.VAlign(VAlign_Center)
				.AutoWidth()
				.Padding(0, 0, 5, 0)
				[
					SNew(STextBlock)
					.Text(LOCTEXT("ThumbnailToolTipAssetComponentLabel", "Asset Component:"))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(STextBlock)
					.TextStyle(FAppStyle::Get(), "LargeText")
					.Text(UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(TargetComponent->GetClass()))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			];

		auto AddLabelValueRow = [ToolTipBox](FText LabelText, FText ValueText)
		{
			ToolTipBox->AddSlot()
				.HAlign(HAlign_Left)
				.AutoHeight()
				.Padding(0, 0, 0, 5)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0, 0, 5, 0)
					[
						SNew(STextBlock)
						.Text(LabelText)
						.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					]
					+ SHorizontalBox::Slot()
					[
						SNew(STextBlock)
						.Text(ValueText)
					]
				];
		};

		if (TargetAssetDatas.Num() == 1)
		{
			TSharedRef<FAssetThumbnail> AssetToolTipThumbnail = MakeShared<FAssetThumbnail>(TargetAssetDatas[0], ThumbnailSizeTooltip, ThumbnailSizeTooltip, UThumbnailManager::Get().GetSharedThumbnailPool());
			ToolTipBox->AddSlot()
				.HAlign(HAlign_Left)
				.AutoHeight()
				.Padding(0, 0, 0, 10)
				[
					SNew(SBox)
					.WidthOverride(ThumbnailSizeTooltip)
					.HeightOverride(ThumbnailSizeTooltip)
					.Content()
					[
						AssetToolTipThumbnail->MakeThumbnailWidget()
					]
				];
		}

		AddLabelValueRow(LOCTEXT("ThumbnailToolTipComponentBaseClassLabel", "Component Base Class:"), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass));
		AddLabelValueRow(LOCTEXT("ThumbnailToolTipAssetClassLabel", "Asset Class:"), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(TargetAssetClass));
		AddLabelValueRow(LOCTEXT("ThumbnailToolTipAssetPathLabel", "Asset Path:"), FText::FromName(TargetAssetPath.GetPackageName()));

		ThumbnailToolTipCache =
			SNew(SToolTip)
			.TextMargin(FMargin(5))
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Background"))
				.Padding(10, 5, 10, 0)
				[
					ToolTipBox
				]
			];
	}

	return ThumbnailToolTipCache;
}

void SVerseAssetComponentCombo::GetTargetAssetDatas(TArray<FAssetData>& OutTargetAssetDatas) const
{
	verse::component* TargetComponent = TargetComponentWeak.Get();
	if (TargetComponent != nullptr && TargetAssetPath.IsValid())
	{
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(AssetRegistryConstants::ModuleName);
		IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

		AssetRegistry.GetAssetsByPackageName(TargetAssetPath.GetPackageName(), OutTargetAssetDatas);
	}
}

void SVerseAssetComponentCombo::GetTargetAssetObjects(TArray<TNotNull<UObject*>>& OutTargetAssetObjects) const
{
	TArray<FAssetData> TargetAssetDatas;
	GetTargetAssetDatas(TargetAssetDatas);

	OutTargetAssetObjects.Reserve(TargetAssetDatas.Num());
	for (const FAssetData& TargetAssetData : TargetAssetDatas)
	{
		UObject* TargetAssetObject = TargetAssetData.GetAsset();
		if (TargetAssetObject != nullptr)
		{
			OutTargetAssetObjects.Add(TargetAssetObject);
		}
	}
}

void SVerseAssetComponentCombo::OnBrowseToAsset()
{
	TArray<FAssetData> TargetAssetDatas;
	GetTargetAssetDatas(TargetAssetDatas);
	if (TargetAssetDatas.Num() > 0)
	{
		GEditor->SyncBrowserToObjects(TargetAssetDatas);
	}
	
	if (ComboButton.IsValid())
	{
		ComboButton->SetIsOpen(false);
	}
}

void SVerseAssetComponentCombo::OnOpenAsset()
{
	TArray<TNotNull<UObject*>> TargetAssetObjects;
	GetTargetAssetObjects(TargetAssetObjects);
	if (TargetAssetObjects.Num() == 1)
	{
		TNotNull<UObject*> TargetAssetObject = TargetAssetObjects[0];
		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();

		if (AssetEditorSubsystem->CanOpenEditorForAsset(TargetAssetObject, EAssetTypeActivationOpenedMethod::Edit, nullptr))
		{
			AssetEditorSubsystem->OpenEditorForAssets({ TargetAssetObject }, EAssetTypeActivationOpenedMethod::Edit);
		}
		else if (AssetEditorSubsystem->CanOpenEditorForAsset(TargetAssetObject, EAssetTypeActivationOpenedMethod::View, nullptr))
		{
			AssetEditorSubsystem->OpenEditorForAssets({ TargetAssetObject }, EAssetTypeActivationOpenedMethod::View);
		}
	}
	
	if (ComboButton.IsValid())
	{
		ComboButton->SetIsOpen(false);
	}
}

void SVerseAssetComponentCombo::OnReplaceComponent()
{
	if (MenuContentContainer.IsValid())
	{
		MenuContentContainer->SetContent(ConstructSubclassSelectorMenu());
		if (SubclassPicker.IsValid())
		{
			FSlateApplication::Get().SetAllUserFocus(SubclassPicker.Pin()->GetWidgetToFocusInMenu());
		}
	}
}

void SVerseAssetComponentCombo::OnComponentClassSelected(UClass* SelectedComponentClass, EVerseClassCreateAction::Type InCreateAction)
{
	verse::component* TargetComponent = TargetComponentWeak.Get();
	if (TargetComponent != nullptr && OnNewAssetComponentTypeSelected.IsBound())
	{
		OnNewAssetComponentTypeSelected.Execute(*TargetComponent, SelectedComponentClass);
	}
	
	if (ComboButton.IsValid())
	{
		ComboButton->SetIsOpen(false);
	}
}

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