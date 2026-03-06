// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ContentBrowserDelegates.h"
#include "IContentBrowserSingleton.h"
#include "Editor/ControlRigShowSchematicViewportOverride.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SWindow.h"


class IControlRigBaseEditor;

class SRigModuleAssetBrowser : public SBox
{
	using FControlRigShowSchematicViewportOverride = UE::ControlRigEditor::FControlRigShowSchematicViewportOverride;

public:
	SLATE_BEGIN_ARGS(SRigModuleAssetBrowser)
		: _bAllowDragging(true), _AssetViewType(EAssetViewType::Tile)
		{}
		SLATE_ARGUMENT(bool, bAllowDragging)
		SLATE_ARGUMENT(EAssetViewType::Type, AssetViewType)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	TArray<FAssetData> GetSelectedAssets() const;
	
private:
	void RefreshView();

	//~ Begin SWidget
	virtual FReply OnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent) override;
	//~ End SWidget

	void ExecuteFindInContentBrowserAction();
	bool CanExecuteFindInContentBrowserAction();
	
	bool OnShouldFilterAsset(const struct FAssetData& AssetData);
	TSharedPtr<SWidget> OnGetAssetContextMenu(const TArray<FAssetData>& SelectedAssets) const;
	void OnAssetDoubleClicked(const FAssetData& AssetData);
	
	/** Called when assets where dragged */
	void OnAssetsDragged(const TArray<FAssetData>& Assets);
	
	TSharedRef<SToolTip> CreateCustomAssetToolTip(FAssetData& AssetData);
	TSharedRef<SToolTip> CreateCustomAssetToolTipNewStyle(FAssetData& AssetData);
	

	/** Used to get the currently selected assets */
	FGetCurrentSelectionDelegate GetCurrentSelectionDelegate;
		

	/** the animation asset browser */
	TSharedPtr<SBox> AssetBrowserBox;

	/** Overrides the per project per user schematic viewport visibility */
	FControlRigShowSchematicViewportOverride ShowSchematicViewportOverride;
	
	bool bAllowDragging;
	EAssetViewType::Type AssetViewType;

	/** Commands to execute */
	TSharedPtr<FUICommandList> CommandList;

	friend class FControlRigBaseEditor;
};
