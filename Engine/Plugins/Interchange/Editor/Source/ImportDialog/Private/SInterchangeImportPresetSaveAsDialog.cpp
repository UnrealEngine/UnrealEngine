// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SInterchangeImportPresetSaveAsDialog.h"

#include "InterchangeImportPresetAsset.h"
#include "InterchangeImportPresetUtilities.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "AssetViewUtils.h"
#include "ContentBrowserDataSubsystem.h"
#include "ContentBrowserItem.h"
#include "ContentBrowserModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/Commands/InputChord.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "IContentBrowserDataModule.h"
#include "IContentBrowserSingleton.h"
#include "InputCoreTypes.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "SAssetView.h"
#include "SPrimaryButton.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::Interchange::ImportDialog
{
	namespace
	{
		static bool IsPresetAssetInternalOnly()
		{
			// Owned by the InterchangeEditorPipelines module, so it is looked up by name rather than linked to.
			// Not cached: a lookup made before that module registers it would stay null.
			const IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Interchange.FeatureFlags.PresetAsset.InternalOnly"));
			return CVar && CVar->GetBool();
		}

		/** Starts creating a uniquely named folder; it only exists once the returned context is finalized. */
		static FContentBrowserItemTemporaryContext BeginCreateFolder(const FName ParentVirtualPath)
		{
			UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem();
			if (!ContentBrowserData->CanCreateFolder(ParentVirtualPath, nullptr))
			{
				return {};
			}

			const FString BaseFolderPath = ParentVirtualPath.ToString() / NSLOCTEXT("ImportDialogPresetSection", "DefaultFolderName", "NewFolder").ToString();
			FString FolderPath = BaseFolderPath;
			for (int32 Suffix = 1; ContentBrowserData->GetItemAtPath(FName(*FolderPath), EContentBrowserItemTypeFilter::IncludeFolders).IsValid(); ++Suffix)
			{
				FolderPath = BaseFolderPath + FString::FromInt(Suffix);
			}

			return ContentBrowserData->CreateFolder(FName(*FolderPath));
		}

		static FText GetNewFolderLabel()
		{
			return NSLOCTEXT("ImportDialogPresetSection", "NewFolder", "New Folder");
		}

		/** Matches the Content Browser's CreateNewFolder command, which is not exported. */
		static FInputChord GetNewFolderChord()
		{
			return FInputChord(EModifierKey::Control | EModifierKey::Shift, EKeys::N);
		}

		/** The absolute path on disk of the folder or asset, if it exists there. */
		static bool TryGetItemPhysicalPath(const FString& FolderPackagePath, const FAssetData& AssetData, FString& OutPhysicalPath)
		{
			UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem();

			FContentBrowserItem Item;
			if (!FolderPackagePath.IsEmpty())
			{
				Item = ContentBrowserData->GetItemAtPath(ContentBrowserData->ConvertInternalPathToVirtual(FName(*FolderPackagePath)), EContentBrowserItemTypeFilter::IncludeFolders);
			}
			else if (AssetData.IsValid())
			{
				Item = ContentBrowserData->GetItemAtPath(ContentBrowserData->ConvertInternalPathToVirtual(AssetData.PackageName), EContentBrowserItemTypeFilter::IncludeFiles);
			}

			FString ItemPhysicalPath;
			if (!Item.IsValid() || !Item.GetItemPhysicalPath(ItemPhysicalPath))
			{
				return false;
			}

			const bool bExists = Item.IsFile() ? FPaths::FileExists(ItemPhysicalPath) : FPaths::DirectoryExists(ItemPhysicalPath);
			if (!bExists)
			{
				return false;
			}

			OutPhysicalPath = IFileManager::Get().ConvertToAbsolutePathForExternalAppForRead(*ItemPhysicalPath);
			return true;
		}
	}

	TOptional<FPresetSaveAsResult> SInterchangeImportPresetSaveAsDialog::ShowModal(const TSharedRef<const SWidget>& ParentWidget, const FString& OriginalDisplayName, TSet<FString> InUsedDisplayNames)
	{
		const bool bSaveToPresetCache = IsPresetAssetInternalOnly();

		TSharedRef<SInterchangeImportPresetSaveAsDialog> Dialog = SNew(SInterchangeImportPresetSaveAsDialog, OriginalDisplayName, MoveTemp(InUsedDisplayNames))
			.AllowPathSelection(!bSaveToPresetCache)
			.ContentPath(bSaveToPresetCache ? FPresetAssetUtilities::GetPresetCacheDir() : FString(TEXT("/Game")));

		TSharedRef<SWindow> Window = SNew(SWindow)
			.Title(NSLOCTEXT("ImportDialogPresetSection", "PresetSaveDialog", "Save Preset As"))
			.SizingRule(bSaveToPresetCache ? ESizingRule::Autosized : ESizingRule::UserSized)
			.ClientSize(bSaveToPresetCache ? FVector2f::ZeroVector : FVector2f(1152.0f, 648.0f))
			.SupportsMinimize(false)
			.SupportsMaximize(false)
			[
				Dialog
			];

		FSlateApplication::Get().AddModalWindow(Window, ParentWidget);

		if (!Dialog->bSaveConfirmed || Dialog->AssetName.IsEmpty() || Dialog->DisplayName.IsEmpty())
		{
			return {};
		}

		FPresetSaveAsResult Result;
		Result.PackageName = FPaths::Combine(Dialog->ContentPath, Dialog->AssetName);
		Result.AssetName = MoveTemp(Dialog->AssetName);
		Result.DisplayName = MoveTemp(Dialog->DisplayName);
		return Result;
	}

	void SInterchangeImportPresetSaveAsDialog::Construct(const FArguments& InArgs, const FString& InOriginalDisplayName, TSet<FString> InUsedDisplayNames)
	{
		ContentPath = InArgs._ContentPath;
		OriginalDisplayName = InOriginalDisplayName;
		UsedDisplayNames = MoveTemp(InUsedDisplayNames);
		DisplayName = OriginalDisplayName + TEXT("_New");
		AssetName = TEXT("NewPresetAsset");

		TSharedRef<SVerticalBox> MainVerticalBox = SNew(SVerticalBox);

		if (InArgs._AllowPathSelection)
		{
			IContentBrowserSingleton& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();

			FPathPickerConfig PathPickerConfig;
			PathPickerConfig.DefaultPath = ContentPath;
			PathPickerConfig.bFocusSearchBoxWhenOpened = false;
			PathPickerConfig.bAllowContextMenu = true;
			PathPickerConfig.bAllowReadOnlyFolders = false;
			PathPickerConfig.OnPathSelected = FOnPathSelected::CreateSP(this, &SInterchangeImportPresetSaveAsDialog::OnPathSelected);
			PathPickerConfig.SetPathsDelegates.Add(&SetPathPickerPathsDelegate);

			FAssetPickerConfig AssetPickerConfig;
			AssetPickerConfig.Filter = MakeAssetPickerFilter();
			AssetPickerConfig.InitialAssetViewType = EAssetViewType::Tile;
			AssetPickerConfig.SelectionMode = ESelectionMode::Single;
			AssetPickerConfig.bAllowDragging = false;
			AssetPickerConfig.bCanShowFolders = true;
			AssetPickerConfig.bCanShowDevelopersFolder = true;
			AssetPickerConfig.bCanShowReadOnlyFolders = false;
			AssetPickerConfig.bFocusSearchBoxWhenOpened = false;
			AssetPickerConfig.OnFolderEntered = FOnPathSelected::CreateSP(this, &SInterchangeImportPresetSaveAsDialog::OnFolderEntered);
			AssetPickerConfig.OnGetFolderContextMenu = FOnGetFolderContextMenu::CreateSP(this, &SInterchangeImportPresetSaveAsDialog::OnGetFolderContextMenu);
			AssetPickerConfig.OnGetAssetContextMenu = FOnGetAssetContextMenu::CreateSP(this, &SInterchangeImportPresetSaveAsDialog::OnGetAssetContextMenu);
			AssetPickerConfig.SetFilterDelegates.Add(&SetAssetPickerFilterDelegate);

			AssetPickerWidget = ContentBrowser.CreateAssetPicker(AssetPickerConfig);

			MainVerticalBox->AddSlot()
			.FillHeight(1.0f)
			.Padding(0.0f, 0.0f, 0.0f, 4.0f)
			[
				SNew(SSplitter)
				+ SSplitter::Slot()
				.Value(0.25f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					[
						ContentBrowser.CreatePathPicker(PathPickerConfig)
					]
				]
				+ SSplitter::Slot()
				.Value(0.75f)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
					[
						AssetPickerWidget.ToSharedRef()
					]
				]
			];
		}

		TSharedRef<SGridPanel> NamesGrid = SNew(SGridPanel).FillColumn(1, 1.0f);
		int32 GridRow = 0;

		if (InArgs._AllowPathSelection)
		{
			NamesGrid->AddSlot(0, GridRow)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 4.0f, 8.0f, 4.0f)
			[
				SNew(STextBlock).Text(NSLOCTEXT("ImportDialogPresetSection", "PathLabel", "Path:"))
			];
			NamesGrid->AddSlot(1, GridRow)
			.VAlign(VAlign_Center)
			.Padding(0.0f, 4.0f)
			[
				SNew(STextBlock).Text_Lambda([this]()
					{
						return FText::FromString(ContentPath);
					})
			];
			++GridRow;
		}

		NamesGrid->AddSlot(0, GridRow)
		.VAlign(VAlign_Center)
		.Padding(0.0f, 4.0f, 8.0f, 4.0f)
		[
			SNew(STextBlock).Text(NSLOCTEXT("ImportDialogPresetSection", "AssetNameLabel", "Preset Asset Name:"))
		];
		NamesGrid->AddSlot(1, GridRow)
		.VAlign(VAlign_Center)
		.Padding(0.0f, 4.0f)
		[
			SAssignNew(AssetNameWidget, SEditableTextBox)
			.MinDesiredWidth(250.0f)
			.MaximumLength(64)
			.Text(FText::FromString(AssetName))
			.SelectAllTextWhenFocused(true)
			.OnTextChanged_Lambda([this](const FText& /*NewText*/)
				{
					AssetName.Reset();
				})
			.OnVerifyTextChanged(this, &SInterchangeImportPresetSaveAsDialog::ValidateAssetName)
		];
		++GridRow;

		NamesGrid->AddSlot(0, GridRow)
		.VAlign(VAlign_Center)
		.Padding(0.0f, 4.0f, 8.0f, 4.0f)
		[
			SNew(STextBlock).Text(NSLOCTEXT("ImportDialogPresetSection", "PresetDisplayNameLabel", "Preset Display Name:"))
		];
		NamesGrid->AddSlot(1, GridRow)
		.VAlign(VAlign_Center)
		.Padding(0.0f, 4.0f)
		[
			SAssignNew(DisplayNameWidget, SEditableTextBox)
			.MinDesiredWidth(250.0f)
			.MaximumLength(64)
			.Text(FText::FromString(DisplayName))
			.HintText(NSLOCTEXT("ImportDialogPresetSection", "DisplayNameHint", "Put a name not already used"))
			.OnTextChanged_Lambda([this](const FText& /*NewText*/)
				{
					DisplayName.Reset();
				})
			.OnVerifyTextChanged(this, &SInterchangeImportPresetSaveAsDialog::ValidateDisplayName)
		];

		MainVerticalBox->AddSlot()
		.AutoHeight()
		.Padding(8.0f, 4.0f, 8.0f, 8.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Bottom)
			[
				NamesGrid
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Bottom)
			.Padding(8.0f, 0.0f, 4.0f, 4.0f)
			[
				SNew(SPrimaryButton)
				.Text(NSLOCTEXT("ImportDialogPresetSection", "PresetSaveDialog_Save", "Save"))
				.IsEnabled_Lambda([this]()
					{
						return !AssetName.IsEmpty() && !DisplayName.IsEmpty();
					})
				.OnClicked(this, &SInterchangeImportPresetSaveAsDialog::OnSaveClicked)
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Bottom)
			.Padding(4.0f, 0.0f, 0.0f, 4.0f)
			[
				SNew(SButton)
				.TextStyle(FAppStyle::Get(), "DialogButtonText")
				.Text(NSLOCTEXT("ImportDialogPresetSection", "PresetSaveDialog_Cancel", "Cancel"))
				.OnClicked(this, &SInterchangeImportPresetSaveAsDialog::OnCancelClicked)
			]
		];

		ChildSlot
		[
			MainVerticalBox
		];

		FText ErrorMessage;
		ValidateAssetName(FText::FromString(AssetName), ErrorMessage);
		AssetNameWidget->SetError(ErrorMessage);

		ErrorMessage = FText::GetEmpty();
		ValidateDisplayName(FText::FromString(DisplayName), ErrorMessage);
		DisplayNameWidget->SetError(ErrorMessage);
	}

	FReply SInterchangeImportPresetSaveAsDialog::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
	{
		if (InKeyEvent.GetKey() == EKeys::Escape)
		{
			return OnCancelClicked();
		}

		// Only for the asset view: the same keys must not act on its selection while the path tree has focus.
		// F2 is already handled by the asset picker itself.
		if (AssetPickerWidget.IsValid() && AssetPickerWidget->HasFocusedDescendants())
		{
			const FInputChord KeyChord(InKeyEvent.GetKey(), EModifierKey::FromBools(InKeyEvent.IsControlDown(), InKeyEvent.IsAltDown(), InKeyEvent.IsShiftDown(), InKeyEvent.IsCommandDown()));

			if (KeyChord == GetNewFolderChord())
			{
				CreateNewFolderInContentPath();
				return FReply::Handled();
			}

			if (FGenericCommands::Get().Delete->HasActiveChord(KeyChord))
			{
				if (TSharedPtr<SAssetView> AssetView = FindAssetView())
				{
					// The asset view only allows a single selection
					const TArray<FContentBrowserItem> SelectedFolders = AssetView->GetSelectedFolderItems();
					const FName FolderPackagePath = SelectedFolders.Num() == 1 ? SelectedFolders[0].GetInternalPath() : NAME_None;
					if (!FolderPackagePath.IsNone())
					{
						DeleteItem(FolderPackagePath.ToString(), FAssetData());
						return FReply::Handled();
					}

					const TArray<FAssetData> SelectedAssets = AssetView->GetSelectedAssets();
					if (SelectedAssets.Num() == 1)
					{
						DeleteItem(FString(), SelectedAssets[0]);
						return FReply::Handled();
					}
				}
			}
		}

		return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
	}

	FARFilter SInterchangeImportPresetSaveAsDialog::MakeAssetPickerFilter() const
	{
		FARFilter Filter;
		Filter.ClassPaths.Add(UInterchangeImportPresetAsset::StaticClass()->GetClassPathName());
		// The asset picker filters on virtual paths while the path picker reports package paths
		Filter.PackagePaths.Add(IContentBrowserDataModule::Get().GetSubsystem()->ConvertInternalPathToVirtual(FName(*ContentPath)));
		return Filter;
	}

	void SInterchangeImportPresetSaveAsDialog::OnPathSelected(const FString& NewPath)
	{
		ContentPath = NewPath;
		SetAssetPickerFilterDelegate.ExecuteIfBound(MakeAssetPickerFilter());

		// A name that was free in the previous folder may be taken in this one
		FText ErrorMessage;
		ValidateAssetName(AssetNameWidget->GetText(), ErrorMessage);
		AssetNameWidget->SetError(ErrorMessage);
	}

	void SInterchangeImportPresetSaveAsDialog::OnFolderEntered(const FString& VirtualPath)
	{
		FString PackagePath;
		if (IContentBrowserDataModule::Get().GetSubsystem()->TryConvertVirtualPath(VirtualPath, PackagePath) != EContentBrowserPathType::Internal)
		{
			// Purely virtual folders (e.g. /All) cannot hold a package
			return;
		}

		OnPathSelected(PackagePath);
		SetPathPickerPathsDelegate.ExecuteIfBound({ VirtualPath });
	}

	TSharedPtr<SWidget> SInterchangeImportPresetSaveAsDialog::OnGetFolderContextMenu(const TArray<FString>& SelectedPaths, FContentBrowserMenuExtender_SelectedPaths /*MenuExtender*/, FOnCreateNewFolder OnCreateNewFolder)
	{
		// The asset view only allows a single selection
		return MakeContextMenu(SelectedPaths.Num() == 1 ? SelectedPaths[0] : FString(), FAssetData(), OnCreateNewFolder);
	}

	TSharedPtr<SWidget> SInterchangeImportPresetSaveAsDialog::OnGetAssetContextMenu(const TArray<FAssetData>& SelectedAssets)
	{
		return MakeContextMenu(FString(), SelectedAssets.Num() == 1 ? SelectedAssets[0] : FAssetData(), FOnCreateNewFolder());
	}

	TSharedRef<SWidget> SInterchangeImportPresetSaveAsDialog::MakeContextMenu(const FString& FolderPackagePath, const FAssetData& AssetData, FOnCreateNewFolder OnCreateNewFolder)
	{
		// Same entries, icons and shortcuts as the Content Browser's own Save Asset dialog
		const FName ContentBrowserStyleSetName("ContentBrowser");
		const bool bHasSelectedItem = !FolderPackagePath.IsEmpty() || AssetData.IsValid();
		FCanExecuteAction CanExecuteOnSelectedItem = FCanExecuteAction::CreateLambda([bHasSelectedItem]()
			{
				return bHasSelectedItem;
			});

		FMenuBuilder MenuBuilder(true /*bInShouldCloseWindowAfterMenuSelection*/, nullptr);
		MenuBuilder.BeginSection("AssetDialogOptions", NSLOCTEXT("ImportDialogPresetSection", "ContextMenuOptionsHeading", "Options"));
		{
			// A right-clicked folder can be named in place, otherwise the folder goes in ContentPath
			const FString NewFolderParentPath = FolderPackagePath.IsEmpty() ? ContentPath : FolderPackagePath;
			FExecuteAction NewFolderAction = FolderPackagePath.IsEmpty()
				? FExecuteAction::CreateSP(this, &SInterchangeImportPresetSaveAsDialog::CreateNewFolderInContentPath)
				: FExecuteAction::CreateSP(this, &SInterchangeImportPresetSaveAsDialog::CreateNewFolderInPlace, FName(*FolderPackagePath), OnCreateNewFolder);

			MenuBuilder.AddMenuEntry(
				GetNewFolderLabel(),
				FText::Format(NSLOCTEXT("ImportDialogPresetSection", "NewFolderTooltip_CreateIn", "Create a new folder in {0}."), FText::FromString(NewFolderParentPath)),
				FSlateIcon(ContentBrowserStyleSetName, "ContentBrowser.NewFolderIcon"),
				FUIAction(
					NewFolderAction,
					FCanExecuteAction::CreateLambda([NewFolderParentPath]()
						{
							UContentBrowserDataSubsystem* ContentBrowserData = IContentBrowserDataModule::Get().GetSubsystem();
							return ContentBrowserData->CanCreateFolder(ContentBrowserData->ConvertInternalPathToVirtual(FName(*NewFolderParentPath)), nullptr);
						})),
				NAME_None,
				EUserInterfaceActionType::Button,
				NAME_None,
				GetNewFolderChord().GetInputText());

			MenuBuilder.AddMenuEntry(
				NSLOCTEXT("ImportDialogPresetSection", "Rename", "Rename"),
				NSLOCTEXT("ImportDialogPresetSection", "RenameTooltip", "Rename the selected item."),
				FSlateIcon(ContentBrowserStyleSetName, "ContentBrowser.AssetActions.Rename"),
				FUIAction(FExecuteAction::CreateSP(this, &SInterchangeImportPresetSaveAsDialog::RenameSelectedItem), CanExecuteOnSelectedItem),
				NAME_None,
				EUserInterfaceActionType::Button,
				NAME_None,
				FGenericCommands::Get().Rename->GetInputText());

			MenuBuilder.AddMenuEntry(
				NSLOCTEXT("ImportDialogPresetSection", "Delete", "Delete"),
				NSLOCTEXT("ImportDialogPresetSection", "DeleteTooltip", "Delete the selected item, and all assets it contains for a folder."),
				FGenericCommands::Get().Delete->GetIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &SInterchangeImportPresetSaveAsDialog::DeleteItem, FolderPackagePath, AssetData), CanExecuteOnSelectedItem),
				NAME_None,
				EUserInterfaceActionType::Button,
				NAME_None,
				FGenericCommands::Get().Delete->GetInputText());
		}
		MenuBuilder.EndSection();

		FString ItemPhysicalPath;
		if (TryGetItemPhysicalPath(FolderPackagePath, AssetData, ItemPhysicalPath))
		{
			FFormatNamedArguments Args;
			Args.Add(TEXT("FileManagerName"), FPlatformMisc::GetFileManagerName());

			MenuBuilder.BeginSection("AssetDialogExplore", NSLOCTEXT("ImportDialogPresetSection", "ContextMenuExploreHeading", "Explore"));
			MenuBuilder.AddMenuEntry(
				FText::Format(NSLOCTEXT("GenericPlatform", "ShowInFileManager", "Show in {FileManagerName}"), Args),
				NSLOCTEXT("ImportDialogPresetSection", "ExploreTooltip", "Finds this item on disk."),
				FSlateIcon(ContentBrowserStyleSetName, "SystemWideCommands.FindInContentBrowser"),
				FUIAction(FExecuteAction::CreateLambda([ItemPhysicalPath]()
					{
						FPlatformProcess::ExploreFolder(*ItemPhysicalPath);
					})));
			MenuBuilder.EndSection();
		}

		return MenuBuilder.MakeWidget();
	}

	TSharedPtr<SAssetView> SInterchangeImportPresetSaveAsDialog::FindAssetView()
	{
		if (TSharedPtr<SAssetView> AssetView = AssetViewWeakPtr.Pin())
		{
			return AssetView;
		}

		if (!AssetPickerWidget.IsValid())
		{
			return nullptr;
		}

		// SAssetPicker is private but its SAssetView child is exported, so it is found by type name like
		// FContentBrowserSingleton::ExecuteRename recognizes the picker itself
		static const FName AssetViewTypeName("SAssetView");
		TArray<TSharedRef<SWidget>> WidgetsToVisit = { AssetPickerWidget.ToSharedRef() };
		while (!WidgetsToVisit.IsEmpty())
		{
			const TSharedRef<SWidget> Widget = WidgetsToVisit.Pop(EAllowShrinking::No);
			if (Widget->GetType() == AssetViewTypeName)
			{
				TSharedRef<SAssetView> AssetView = StaticCastSharedRef<SAssetView>(Widget);
				AssetViewWeakPtr = AssetView;
				return AssetView;
			}

			FChildren* Children = Widget->GetChildren();
			for (int32 ChildIndex = 0; ChildIndex < Children->Num(); ++ChildIndex)
			{
				WidgetsToVisit.Add(Children->GetChildAt(ChildIndex));
			}
		}

		return nullptr;
	}

	void SInterchangeImportPresetSaveAsDialog::RenameSelectedItem()
	{
		// Renames in place the item selected in the asset view, which right-clicking it selects
		FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().ExecuteRename(AssetPickerWidget);
	}

	void SInterchangeImportPresetSaveAsDialog::DeleteItem(FString FolderPackagePath, FAssetData AssetData)
	{
		// Both ask for confirmation when assets would be deleted
		if (!FolderPackagePath.IsEmpty())
		{
			AssetViewUtils::DeleteFolders(TArray<FString>{ MoveTemp(FolderPackagePath) });
		}
		else if (AssetData.IsValid())
		{
			ObjectTools::DeleteAssets(TArray<FAssetData>{ MoveTemp(AssetData) });
		}

		// The deleted asset may have held the name being typed
		FText ErrorMessage;
		ValidateAssetName(AssetNameWidget->GetText(), ErrorMessage);
		AssetNameWidget->SetError(ErrorMessage);
	}

	void SInterchangeImportPresetSaveAsDialog::CreateNewFolderInPlace(FName ParentPackagePath, FOnCreateNewFolder OnCreateNewFolder)
	{
		const FName ParentVirtualPath = IContentBrowserDataModule::Get().GetSubsystem()->ConvertInternalPathToVirtual(ParentPackagePath);
		const FContentBrowserItemTemporaryContext NewFolderContext = BeginCreateFolder(ParentVirtualPath);
		if (NewFolderContext.IsValid())
		{
			// The asset view shows the temporary folder in edit mode, then validates and finalizes it
			OnCreateNewFolder.ExecuteIfBound(NewFolderContext);
		}
	}

	void SInterchangeImportPresetSaveAsDialog::CreateNewFolderInContentPath()
	{
		const FName ParentVirtualPath = IContentBrowserDataModule::Get().GetSubsystem()->ConvertInternalPathToVirtual(FName(*ContentPath));
		const FContentBrowserItemTemporaryContext NewFolderContext = BeginCreateFolder(ParentVirtualPath);
		if (!NewFolderContext.IsValid())
		{
			return;
		}

		// BeginCreateFolder already picked a free name, so the folder is created right away
		const FString FolderName = NewFolderContext.GetItem().GetItemName().ToString();
		FText ErrorMessage;
		if (!NewFolderContext.FinalizeItem(FolderName, &ErrorMessage).IsValid())
		{
			FNotificationInfo Info(FText::Format(NSLOCTEXT("ImportDialogPresetSection", "NewFolderFailed", "Could not create folder {0}: {1}"), FText::FromString(FolderName), ErrorMessage));
			Info.ExpireDuration = 5.0f;
			FSlateNotificationManager::Get().AddNotification(Info);
		}
	}

	FReply SInterchangeImportPresetSaveAsDialog::OnSaveClicked()
	{
		bSaveConfirmed = true;
		CloseWindow();
		return FReply::Handled();
	}

	FReply SInterchangeImportPresetSaveAsDialog::OnCancelClicked()
	{
		bSaveConfirmed = false;
		CloseWindow();
		return FReply::Handled();
	}

	void SInterchangeImportPresetSaveAsDialog::CloseWindow()
	{
		if (TSharedPtr<SWindow> Window = FSlateApplication::Get().FindWidgetWindow(AsShared()))
		{
			Window->RequestDestroyWindow();
		}
	}

	bool SInterchangeImportPresetSaveAsDialog::ValidateAssetName(const FText& NewAssetNameText, FText& OutErrorMessage)
	{
		FString NewAssetName = NewAssetNameText.ToString().TrimStartAndEnd();

		if (NewAssetName.IsEmpty())
		{
			OutErrorMessage = NSLOCTEXT("ImportDialogPresetSection", "AssetNameEmpty", "The asset name cannot be empty");
			AssetName.Reset();
			return false;
		}

		static const FString InvalidCharacters = INVALID_OBJECTNAME_CHARACTERS;
		FString FoundInvalidCharacters;
		for (const TCHAR InvalidCharacter : InvalidCharacters)
		{
			int32 FoundIndex = INDEX_NONE;
			if (NewAssetName.FindChar(InvalidCharacter, FoundIndex))
			{
				FoundInvalidCharacters.AppendChar(InvalidCharacter);
			}
		}

		if (!FoundInvalidCharacters.IsEmpty())
		{
			static const FText ErrorFormat = NSLOCTEXT("ImportDialogPresetSection", "NameContainsInvalidCharacters", "The object name may not contain the following characters:  {0}");
			OutErrorMessage = FText::Format(ErrorFormat, FText::FromString(FoundInvalidCharacters));
			AssetName.Reset();
			return false;
		}

		// Whatever its class is: 'Save As' always creates the preset, so a name already taken would have it built over an existing asset
		const FSoftObjectPath AssetPath(FTopLevelAssetPath(*FPaths::Combine(ContentPath, NewAssetName), *NewAssetName));
		if (IAssetRegistry::GetChecked().GetAssetByObjectPath(AssetPath).IsValid())
		{
			static const FText ErrorFormat = NSLOCTEXT("ImportDialogPresetSection", "AssetAlreadyExist", "An asset {0} already exists");
			OutErrorMessage = FText::Format(ErrorFormat, FText::FromString(AssetPath.ToString()));
			AssetName.Reset();
			return false;
		}

		AssetName = MoveTemp(NewAssetName);
		return true;
	}

	bool SInterchangeImportPresetSaveAsDialog::ValidateDisplayName(const FText& NewDisplayNameText, FText& OutErrorMessage)
	{
		// #import_ui : We may want to restrict what a DisplayName should be
		FString NewDisplayName = NewDisplayNameText.ToString().TrimStartAndEnd();

		if (NewDisplayName.IsEmpty())
		{
			OutErrorMessage = NSLOCTEXT("ImportDialogPresetSection", "DisplayNameEmpty", "The display name cannot be empty");
			DisplayName.Reset();
			return false;
		}

		static const FString InvalidCharacters = FString(INVALID_OBJECTNAME_CHARACTERS).Replace(TEXT(" "), TEXT(""));
		FString FoundInvalidCharacters;
		for (const TCHAR InvalidCharacter : InvalidCharacters)
		{
			int32 FoundIndex = INDEX_NONE;
			if (NewDisplayName.FindChar(InvalidCharacter, FoundIndex))
			{
				FoundInvalidCharacters.AppendChar(InvalidCharacter);
			}
		}

		if (!FoundInvalidCharacters.IsEmpty())
		{
			static const FText ErrorFormat = NSLOCTEXT("ImportDialogPresetSection", "DisplayNameContainsInvalidCharacters", "The display name may not contain the following characters:  {0}");
			OutErrorMessage = FText::Format(ErrorFormat, FText::FromString(FoundInvalidCharacters));
			DisplayName.Reset();
			return false;
		}

		if (UsedDisplayNames.Contains(NewDisplayName))
		{
			static const FText ErrorFormat = NSLOCTEXT("ImportDialogPresetSection", "DisplayNameAlreadyUsed", "A preset named {0} already exists");
			OutErrorMessage = FText::Format(ErrorFormat, FText::FromString(NewDisplayName));
			DisplayName.Reset();
			return false;
		}

		DisplayName = MoveTemp(NewDisplayName);
		return true;
	}
}
