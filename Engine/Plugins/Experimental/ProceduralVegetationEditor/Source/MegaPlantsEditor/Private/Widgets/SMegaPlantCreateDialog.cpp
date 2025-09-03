// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMegaPlantCreateDialog.h"

#include "ContentBrowserModule.h"
#include "Editor.h"
#include "IContentBrowserDataModule.h"
#include "IContentBrowserSingleton.h"
#include "MegaPlant.h"
#include "SPrimaryButton.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SUniformGridPanel.h"

#define LOCTEXT_NAMESPACE "SMegaPlantCreateDialog"

void SMegaPlantCreateDialog::Construct(const FArguments& InArgs)
{
	WeakParentWindow = InArgs._ParentWindow;

	bPressedOk = false;
	bCreateNew = false;

	TSharedRef<SVerticalBox> Container = SNew(SVerticalBox);

	FName SampleTreesVirtualPath;
	IContentBrowserDataModule::Get().GetSubsystem()->ConvertInternalPathToVirtual("/ProceduralVegetationEditor/SampleTrees", SampleTreesVirtualPath);

	const FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");

	FAssetPickerConfig AssetPickerConfig;
	AssetPickerConfig.Filter.ClassPaths.Add(UMegaPlant::StaticClass()->GetClassPathName());
	AssetPickerConfig.Filter.PackagePaths.Add(SampleTreesVirtualPath);
	AssetPickerConfig.Filter.bRecursivePaths = true;

	AssetPickerConfig.InitialAssetViewType = EAssetViewType::Tile;
	AssetPickerConfig.SelectionMode = ESelectionMode::Single;

	AssetPickerConfig.bForceShowEngineContent = true;
	AssetPickerConfig.bForceShowPluginContent = true;
	AssetPickerConfig.bCanShowReadOnlyFolders = false;
	AssetPickerConfig.bCanShowFolders = false;
	AssetPickerConfig.bCanShowDevelopersFolder = false;
	AssetPickerConfig.bCanShowClasses = false;
	AssetPickerConfig.bAddFilterUI = false;
	AssetPickerConfig.bAllowDragging = false;
	AssetPickerConfig.bAllowRename = false;
	AssetPickerConfig.OnAssetSelected.BindLambda(
		[this](const FAssetData& AssetData)
		{
			SelectedMegaPlant = AssetData;
		}
	);

	Container
		->AddSlot()
		.AutoHeight()
		[
			SNew(SExpandableArea)
			.BorderImage(FStyleDefaults::GetNoBrush())
			.BodyBorderImage(FAppStyle::Get().GetBrush("Brushes.Recessed"))
			.HeaderPadding(FMargin(5.0f, 3.0f))
			.AllowAnimatedTransition(false)
			.HeaderContent()
			[
				SNew(STextBlock)
				.Text(NSLOCTEXT("SMegaPlantCreateDialog", "SampleMegaPlantsAreaTitle", "Sample MegaPlants"))
				.TextStyle(FAppStyle::Get(), "ButtonText")
				.Font(FAppStyle::Get().GetFontStyle("NormalFontBold"))
			]
			.BodyContent()
			[
				ContentBrowserModule.Get().CreateAssetPicker(AssetPickerConfig)
			]
		];

	Container
		->AddSlot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Padding(8.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.AutoWidth()
			[
				SNew(SButton)
				.Text(NSLOCTEXT("SMegaPlantCreateDialog", "MegaPlantCreateNewButton", "Create New MegaPlant"))
				.HAlign(HAlign_Center)
				.OnClicked(this, &SMegaPlantCreateDialog::OnMegaPlantCreateNew)
			]
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Right)
			[
				SNew(SUniformGridPanel)
				.SlotPadding(FAppStyle::GetMargin("StandardDialog.SlotPadding"))
				+ SUniformGridPanel::Slot(0, 0)
				[
					SNew(SPrimaryButton)
					.Text(NSLOCTEXT("SMegaPlantCreateDialog", "MegaPlantCreateButton", "Create"))
					.IsEnabled(this, &SMegaPlantCreateDialog::GetCreateButtonEnabled)
					.OnClicked(this, &SMegaPlantCreateDialog::OnMegaPlantCreate)
				]
				+ SUniformGridPanel::Slot(1, 0)
				[
					SNew(SButton)
					.Text(NSLOCTEXT("SMegaPlantCreateDialog", "MegaPlantCancelButton", "Cancel"))
					.HAlign(HAlign_Center)
					.OnClicked(this, &SMegaPlantCreateDialog::OnMegaPlantCancelled)
				]
			]
		];

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
		[
			SNew(SBox)
			.WidthOverride(610.0f)
			[
				Container
			]
		]
	];
}

bool SMegaPlantCreateDialog::OpenCreateModal(const FText& TitleText, TObjectPtr<UMegaPlant>& SampleMegaPlant)
{
	TSharedRef<SWindow> CreateWindow = SNew(SWindow)
	.Title(TitleText)
	.SizingRule(ESizingRule::Autosized)
	.ClientSize(FVector2D(0.f, 610.f))
	.SupportsMaximize(false)
	.SupportsMinimize(false);

	TSharedRef<SMegaPlantCreateDialog> CreateDialog = SNew(SMegaPlantCreateDialog)
		.ParentWindow(CreateWindow);

	CreateWindow->SetContent(CreateDialog);

	GEditor->EditorAddModalWindow(CreateWindow);

	if (CreateDialog->bPressedOk)
	{
		if (CreateDialog->bCreateNew)
		{
			SampleMegaPlant = nullptr;
			return true;
		}
		if (CreateDialog->SelectedMegaPlant.IsValid())
		{
			SampleMegaPlant = Cast<UMegaPlant>(CreateDialog->SelectedMegaPlant.GetAsset());
			return true;
		}
	}

	return false;
}

bool SMegaPlantCreateDialog::GetCreateButtonEnabled() const
{
	bool ButtonEnabled = false;
	if (SelectedMegaPlant.IsValid())
	{
		ButtonEnabled = true;
	}
	return ButtonEnabled;
}

FReply SMegaPlantCreateDialog::OnMegaPlantCreate()
{
	bPressedOk = true;
	bCreateNew = false;
	if (WeakParentWindow.IsValid())
	{
		WeakParentWindow.Pin()->RequestDestroyWindow();
	}
	return FReply::Handled();
}

FReply SMegaPlantCreateDialog::OnMegaPlantCreateNew()
{
	bPressedOk = true;
	bCreateNew = true;
	if (WeakParentWindow.IsValid())
	{
		WeakParentWindow.Pin()->RequestDestroyWindow();
	}
	return FReply::Handled();
}

FReply SMegaPlantCreateDialog::OnMegaPlantCancelled()
{
	if (WeakParentWindow.IsValid())
	{
		WeakParentWindow.Pin()->RequestDestroyWindow();
	}
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
