// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorPresetsView.h"

#include "Algo/RemoveIf.h"
#include "Algo/Transform.h"
#include "AssetTextFilter.h"
#include "ContentBrowserItem.h"
#include "ISettingsModule.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "Modules/ModuleManager.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorPresetsView"

void SMetaHumanCharacterEditorPresetsView::Construct(const FArguments& InArgs)
{
	AdditionalPresetClasses = InArgs._AdditionalPresetClasses;
	AdditionalPresetPaths = InArgs._AdditionalPresetPaths;
	OnSelectionChangedDelegate = InArgs._OnSelectionChanged;
	OnItemsActivatedDelegate = InArgs._OnItemsActivated;
	ExcludedObjects = InArgs._ExcludedObjects;

	PopulatePresetPaths();

	UMetaHumanCharacterEditorSettings* MetaHumanEditorSettings = GetMutableDefault<UMetaHumanCharacterEditorSettings>();
	if (!MetaHumanEditorSettings->GetOnPresetsDirectoriesChanged().IsBoundToObject(this))
	{
		MetaHumanEditorSettings->GetOnPresetsDirectoriesChanged().BindSP(this, &SMetaHumanCharacterEditorPresetsView::OnPresetsDirectoriesChanged);
	}

	ChildSlot
		[
			SNew(SVerticalBox)

			// Toolbar section
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)

				// Search Box section
				+SHorizontalBox::Slot()
				.Padding(2.f, 0.f)
				[
					SAssignNew(SearchBox, SSearchBox)
					.OnTextChanged(this, &SMetaHumanCharacterEditorPresetsView::OnSearchBoxTextChanged)
				]

				// Settings button section
				+ SHorizontalBox::Slot()
				.Padding(2.f, 0.f)
				.AutoWidth()
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
					.OnClicked(this, &SMetaHumanCharacterEditorPresetsView::OnSettingsButtonClicked)
					[
						SNew(SImage)
						.Image(FAppStyle::Get().GetBrush("Icons.Settings"))
					]
				]
			]

			// Asset Views section
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SAssignNew(AssetViewsBox, SVerticalBox)
			]
		];

	MakePresetView();
}

TArray<TSharedPtr<FAssetViewItem>> SMetaHumanCharacterEditorPresetsView::GetSelectedPresets() const
{
	TArray<TSharedPtr<FAssetViewItem>> SelectedPresets;
	for (const TSharedPtr<SAssetView>& AssetView : AssetViews)
	{
		if (!AssetView.IsValid())
		{
			continue;
		}

		const TArray<TSharedPtr<FAssetViewItem>> SelectedItems = AssetView->GetSelectedViewItems();
		if (SelectedItems.IsEmpty())
		{
			continue;
		}

		SelectedPresets.Append(SelectedItems);
	}

	return SelectedPresets;
}

void SMetaHumanCharacterEditorPresetsView::MakePresetView()
{
	if (!AssetViewsBox.IsValid())
	{
		return;
	}

	AssetViewsBox->ClearChildren();
	AssetViews.Empty();

	TArray<FTopLevelAssetPath> AllowedClassPaths = GetAllowedClassPaths();
	for (const FName& PathName : PresetPaths)
	{
		FARFilter Filter;
		Filter.PackagePaths.Add(PathName);
		Filter.ClassPaths = AllowedClassPaths;
		Filter.bRecursiveClasses = false;
		Filter.bRecursivePaths = false;

		if (!TextFilter.IsValid())
		{
			TextFilter = MakeShared<FAssetTextFilter>();
			TextFilter->SetIncludeClassName(true);
			TextFilter->SetIncludeAssetPath(true);
			TextFilter->SetIncludeCollectionNames(true);
			// Removing references to self in preset list.
			FString AssetFilter;
			const int32 NumExcludedAssets = ExcludedObjects.Num();
			for (int32 AssetIndex = 0; AssetIndex < NumExcludedAssets; AssetIndex++)
			{
				AssetFilter += TEXT("!") + ExcludedObjects[AssetIndex]->GetPathName();
				if (AssetIndex != NumExcludedAssets - 1)
				{
					AssetFilter += TEXT(" AND ");
				}
			}
			if (!AssetFilter.IsEmpty())
			{
				TextFilter->SetRawFilterText(FText::FromString(AssetFilter));
			}
		}

		const FString FolderName = GetFolderNameFromPath(PathName.ToString());
		const TSharedRef<SMetaHumanCharacterEditorArrowButton> ArrowButton = SNew(SMetaHumanCharacterEditorArrowButton);
		TSharedPtr<SAssetView> NewAssetView;

		AssetViewsBox->AddSlot()
			.Padding(0.f, 4.f)
			.AutoHeight()
			[
				SNew(SVerticalBox)

				// Folder Label section
				+SVerticalBox::Slot()
				.MinHeight(20.f)
				.Padding(2.f)
				.AutoHeight()
				[
					SNew(SHorizontalBox)

					+SHorizontalBox::Slot()
					.Padding(2.f)
					.VAlign(VAlign_Center)
					.AutoWidth()
					[
						ArrowButton
					]

					+ SHorizontalBox::Slot()
					.Padding(4.f, 1.f, 4.f, 2.f)
					.VAlign(VAlign_Center)
					.AutoWidth()
					[
						SNew(SImage)
						.DesiredSizeOverride(FVector2D(20.f, 20.f))
						.Image(FAppStyle::Get().GetBrush(TEXT("Icons.FolderClosed")))
					]

					+ SHorizontalBox::Slot()
					.Padding(2.f)
					.VAlign(VAlign_Center)
					.AutoWidth()
					[
						SNew(STextBlock)
						.Text(FText::FromString(FolderName.ToUpper()))
					]

					+ SHorizontalBox::Slot()
					.VAlign(VAlign_Center)
					.Padding(2.f)
					[
						SNew(SVerticalBox)

						+SVerticalBox::Slot()
						.VAlign(VAlign_Center)
						.AutoHeight()
						[
							SNew(SBox)
							.HeightOverride(2.f)
							[
								SNew(SImage)
								.Image(FMetaHumanCharacterEditorStyle::Get().GetBrush(TEXT("MetaHumanCharacterEditorTools.Rounded.WhiteBrush")))
							]
						]
					]
				]

				// Asset View section
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SAssignNew(NewAssetView, SAssetView)
					.CanShowFolders(false)
					.AllowDragging(true)
					.SelectionMode(ESelectionMode::Single)
					.InitialViewType(EAssetViewType::Tile)
					.InitialThumbnailSize(EThumbnailSize::Medium)
					.FilterRecursivelyWithBackendFilter(true)
					.ShowViewOptions(false)
					.CanShowDevelopersFolder(false)
					.ShowTypeInTileView(false)
					.CanShowReadOnlyFolders(false)
					.CanShowClasses(false)
					.InitialBackendFilter(Filter)
					.TextFilter(TextFilter)
					.ThumbnailLabel(EThumbnailLabel::AssetName)
					.InitialCategoryFilter(EContentBrowserItemCategoryFilter::IncludeAll)
					.OnItemSelectionChanged(this, &SMetaHumanCharacterEditorPresetsView::OnItemSelectionChanged)
					.OnItemsActivated(this, &SMetaHumanCharacterEditorPresetsView::OnItemsActivated)
					.Visibility_Lambda([ArrowButton]()
					{
						return ArrowButton->IsExpanded() ? EVisibility::Visible : EVisibility::Collapsed;
					})
				]
			];

		if (NewAssetView.IsValid())
		{
			AssetViews.Add(NewAssetView);
			NewAssetView->RequestSlowFullListRefresh();
		}
	}
}

void SMetaHumanCharacterEditorPresetsView::PopulatePresetPaths()
{
	PresetPaths.Empty();

	const UMetaHumanCharacterEditorSettings* MetaHumanEditorSettings = GetDefault<UMetaHumanCharacterEditorSettings>();
	if (MetaHumanEditorSettings)
	{
		// Add user selected directory paths from project settings
		const TArray<FDirectoryPath> PresetsDirectories = MetaHumanEditorSettings->PresetsDirectories;
		Algo::TransformIf(PresetsDirectories, PresetPaths,
			[this](const FDirectoryPath& DirectoryPath)
			{
				FString RelativePath; 
				if (!DirectoryPath.Path.IsEmpty())
				{
					RelativePath = FPackageName::FilenameToLongPackageName(DirectoryPath.Path);
				}
				return !RelativePath.IsEmpty() && !PresetPaths.Contains(FName(RelativePath));
			},
			[](const FDirectoryPath& DirectoryPath)
			{
				const FString RelativePath = FPackageName::FilenameToLongPackageName(DirectoryPath.Path);
				return FName(RelativePath);
			});

		// Add additional directory paths from code source
		TArray<FName> AdditionalPaths = AdditionalPresetPaths;
		AdditionalPaths.SetNum(Algo::RemoveIf(AdditionalPaths,
			[this](const FName& PresetPath)
			{
				return PresetPaths.Contains(PresetPath);
			}));

		PresetPaths.Append(AdditionalPaths);

		// remove invalid paths
		PresetPaths.SetNum(Algo::RemoveIf(PresetPaths,
			[this](const FName& PresetPath)
			{
				FString LongPathName;
				const bool bIsValidPath = 
						FPackageName::TryConvertLongPackageNameToFilename(PresetPath.ToString(), LongPathName) &&
						FPaths::DirectoryExists(LongPathName);

				return !bIsValidPath;
			}));
	}
}

void SMetaHumanCharacterEditorPresetsView::OnSearchBoxTextChanged(const FText& InText)
{
	if (TextFilter.IsValid())
	{
		TextFilter->SetRawFilterText(InText);
	}
}

FReply SMetaHumanCharacterEditorPresetsView::OnSettingsButtonClicked()
{
	const UMetaHumanCharacterEditorSettings* MetaHumanEditorSettings = GetDefault<UMetaHumanCharacterEditorSettings>();
	if (MetaHumanEditorSettings)
	{
		ISettingsModule& SettingsModule = FModuleManager::GetModuleChecked<ISettingsModule>("Settings");
		SettingsModule.ShowViewer(
			MetaHumanEditorSettings->GetContainerName(), 
			MetaHumanEditorSettings->GetCategoryName(), 
			MetaHumanEditorSettings->GetSectionName());
	}

	return FReply::Handled();
}

void SMetaHumanCharacterEditorPresetsView::OnPresetsDirectoriesChanged()
{
	PopulatePresetPaths();
	MakePresetView();
}

void SMetaHumanCharacterEditorPresetsView::OnItemSelectionChanged(const FContentBrowserItem& InSelectedItem, ESelectInfo::Type InSelectInfo)
{
	if (InSelectInfo == ESelectInfo::Direct)
	{
		return;
	}

	for (const TSharedPtr<SAssetView>& AssetView : AssetViews)
	{
		if (!AssetView.IsValid())
		{
			continue;
		}

		const TArray<FContentBrowserItem> SelectedItems = AssetView->GetSelectedItems();
		const bool bIsSelectedItemInAssetView = SelectedItems.ContainsByPredicate(
			[InSelectedItem](const FContentBrowserItem& SelectedItem)
			{
				return SelectedItem.GetInvariantPath() == InSelectedItem.GetInvariantPath();
			});
		
		if (bIsSelectedItemInAssetView || SelectedItems.IsEmpty())
		{
			continue;
		}

		AssetView->ClearSelection();
	}

	OnSelectionChangedDelegate.ExecuteIfBound(InSelectedItem, InSelectInfo);
}

void SMetaHumanCharacterEditorPresetsView::OnItemsActivated(TArrayView<const FContentBrowserItem> ActivatedItems, EAssetTypeActivationMethod::Type ActivationMethod)
{
	if (ActivationMethod != EAssetTypeActivationMethod::Type::DoubleClicked)
	{
		return;
	}
	if (ActivatedItems.Num() != 1)
	{
		return;
	}
	OnItemsActivatedDelegate.ExecuteIfBound(ActivatedItems, ActivationMethod);
}

TArray<FTopLevelAssetPath> SMetaHumanCharacterEditorPresetsView::GetAllowedClassPaths() const
{
	TArray<FTopLevelAssetPath> AllowedClassesNames;
	for (const UClass* PresetClass : AdditionalPresetClasses)
	{
		if (PresetClass)
		{
			const FTopLevelAssetPath ClassPath = PresetClass->GetClassPathName();
			AllowedClassesNames.AddUnique(ClassPath);
		}
	}

	AllowedClassesNames.AddUnique(UMetaHumanCharacter::StaticClass()->GetClassPathName());
	return AllowedClassesNames;
}

FString SMetaHumanCharacterEditorPresetsView::GetFolderNameFromPath(const FString& InPath) const
{
	FString FolderName = InPath;

	if (FolderName.EndsWith(TEXT("/")))
	{
		FolderName.LeftChopInline(1);
	}

	int32 LastSlashIndex;
	if (FolderName.FindLastChar(TEXT('/'), LastSlashIndex))
	{
		return FolderName.Mid(LastSlashIndex + 1);
	}

	return FolderName;
}

#undef LOCTEXT_NAMESPACE
