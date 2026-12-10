// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "ContentBrowserDelegates.h"
#include "Misc/Optional.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SAssetView;
class SEditableTextBox;

namespace UE::Interchange::ImportDialog
{
	struct FPresetSaveAsResult
	{
		FString PackageName;
		FString AssetName;
		FString DisplayName;
	};

	/**
	 * Asks where to save a new preset and under which asset and display names.
	 * In the editor, the folder is picked from a Content Browser-style path tree and asset view.
	 * When Interchange.FeatureFlags.PresetAsset.InternalOnly is set (UEFN), only the names are asked
	 * and the preset goes to FPresetAssetUtilities::GetPresetCacheDir().
	 */
	class SInterchangeImportPresetSaveAsDialog : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SInterchangeImportPresetSaveAsDialog)
			: _AllowPathSelection(true)
		{}
			/** When false, only the name rows are shown and the preset is saved in ContentPath. */
			SLATE_ARGUMENT(bool, AllowPathSelection)
			/** Package path the preset is saved in, or the initial one when AllowPathSelection is true. */
			SLATE_ARGUMENT(FString, ContentPath)
		SLATE_END_ARGS()

		/**
		 * Opens the dialog modally over the window of ParentWidget.
		 * @param InUsedDisplayNames Display names of the existing presets, which the new one may not reuse.
		 * @return The chosen package and names, unset if the user cancelled.
		 */
		[[nodiscard]] static TOptional<FPresetSaveAsResult> ShowModal(const TSharedRef<const SWidget>& ParentWidget, const FString& OriginalDisplayName, TSet<FString> InUsedDisplayNames);

		/** @param InUsedDisplayNames Display names of the existing presets, which the new one may not reuse. */
		void Construct(const FArguments& InArgs, const FString& InOriginalDisplayName, TSet<FString> InUsedDisplayNames);

		virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;

	private:
		FARFilter MakeAssetPickerFilter() const;
		void OnPathSelected(const FString& NewPath);
		void OnFolderEntered(const FString& VirtualPath);

		TSharedPtr<SWidget> OnGetFolderContextMenu(const TArray<FString>& SelectedPaths, FContentBrowserMenuExtender_SelectedPaths MenuExtender, FOnCreateNewFolder OnCreateNewFolder);
		/** Also called for a right-click on empty space, with no asset. */
		TSharedPtr<SWidget> OnGetAssetContextMenu(const TArray<FAssetData>& SelectedAssets);
		/**
		 * Context menu of the asset view, for the right-clicked folder or asset (both empty on empty space).
		 * @param OnCreateNewFolder Names a new folder in place; only provided by the asset view for a right-clicked folder.
		 */
		TSharedRef<SWidget> MakeContextMenu(const FString& FolderPackagePath, const FAssetData& AssetData, FOnCreateNewFolder OnCreateNewFolder);
		/** The view inside the asset picker, which exposes the selected folders the picker does not report. */
		TSharedPtr<SAssetView> FindAssetView();
		void RenameSelectedItem();
		/** Deletes the folder if FolderPackagePath is set, the asset otherwise. */
		void DeleteItem(FString FolderPackagePath, FAssetData AssetData);
		void CreateNewFolderInPlace(FName ParentPackagePath, FOnCreateNewFolder OnCreateNewFolder);
		/** Creates NewFolder, or NewFolder1, NewFolder2... if taken, in ContentPath. */
		void CreateNewFolderInContentPath();

		FReply OnSaveClicked();
		FReply OnCancelClicked();
		void CloseWindow();

		bool ValidateAssetName(const FText& NewAssetName, FText& OutErrorMessage);
		bool ValidateDisplayName(const FText& NewDisplayName, FText& OutErrorMessage);

		FString ContentPath;
		/** Empty while the text in its box is invalid. */
		FString AssetName;
		/** Empty while the text in its box is invalid. */
		FString DisplayName;
		FString OriginalDisplayName;
		TSet<FString> UsedDisplayNames;
		bool bSaveConfirmed = false;

		FSetARFilterDelegate SetAssetPickerFilterDelegate;
		FSetPathPickerPathsDelegate SetPathPickerPathsDelegate;
		TSharedPtr<SWidget> AssetPickerWidget;
		/** Cached by FindAssetView. */
		TWeakPtr<SAssetView> AssetViewWeakPtr;
		TSharedPtr<SEditableTextBox> AssetNameWidget;
		TSharedPtr<SEditableTextBox> DisplayNameWidget;
	};
}
