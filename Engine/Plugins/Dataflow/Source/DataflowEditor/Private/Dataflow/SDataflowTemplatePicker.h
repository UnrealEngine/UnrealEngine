// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AssetRegistry/AssetData.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SComboButton.h"
#include "Dataflow/DataflowTemplateRegistry.h"

#define UE_API DATAFLOWEDITOR_API

///////////////////////////////////////////////////////////////////////////////////////////////////

/** Discriminator for FDataflowPickerResult::Type. */
enum class EDataflowPickerResult : uint8
{
	/** User selected a template tile. TemplateIndex and TemplateId are valid. */
	Template,
	/** User picked an existing asset from the content browser. SelectedAsset is valid. */
	ExistingAsset,
	/** User clicked "No Dataflow". */
	None,
	/** User cancelled or closed the window. */
	Cancelled,
};

///////////////////////////////////////////////////////////////////////////////////////////////////

struct FDataflowPickerResult
{
	EDataflowPickerResult Type          = EDataflowPickerResult::Cancelled;
	int32                 TemplateIndex = INDEX_NONE;
	FName                 TemplateId;
	FAssetData            SelectedAsset;
};

///////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Modal dialog that lets the user:
 *   • choose one of several Dataflow templates (name + icon tiles),
 *   • pick an existing Dataflow asset from the content browser, or
 *   • opt out ("No Dataflow").
 *
 * Typical usage:
 *   FDataflowPickerResult Result = SDataflowTemplatePicker::ShowModal(Templates, ParentWindow);
 */
class SDataflowTemplatePicker : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SDataflowTemplatePicker)
		: _ParentWindow()
	{}
		SLATE_ARGUMENT(TArray<FDataflowTemplateOption>, Templates)
		SLATE_ARGUMENT(TWeakPtr<SWindow>,               ParentWindow)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs);

	/**
	 * Creates a modal window, blocks until dismissed, then returns the result.
	 * Pass a valid ParentWindow to centre the dialog; nullptr uses the main window.
	 */
	static UE_API FDataflowPickerResult ShowModal(
		const TArray<FDataflowTemplateOption>& Templates,
		TSharedPtr<SWindow>                    ParentWindow = nullptr);

	const FDataflowPickerResult& GetResult() const { return Result; }

private:
	// Build helpers
	UE_API TSharedRef<SWidget> BuildTemplateGrid();
	UE_API TSharedRef<SWidget> MakeTemplateTile(const FDataflowTemplateOption& Option, int32 Index);
	UE_API TSharedRef<SWidget> BuildAssetPickerSection();
	UE_API TSharedRef<SWidget> MakeAssetPickerMenu();
	UE_API TSharedRef<SWidget> BuildBottomBar();

	// Interaction
	UE_API void    OnTemplateTileChecked(ECheckBoxState NewState, int32 Index);
	UE_API void    OnAssetSelected(const FAssetData& AssetData);
	UE_API void    OnAssetDoubleClicked(const FAssetData& AssetData);
	UE_API void    OnClearAssetSelection();
	UE_API FReply  OnNoDataflowClicked();
	UE_API FReply  OnOKClicked();
	UE_API FReply  OnCancelClicked();
	UE_API void    CloseOwnerWindow();

	// Attribute getters (used by Slate attribute bindings)
	UE_API ECheckBoxState GetTileCheckState(int32 Index) const;
	UE_API bool           IsOKEnabled() const;
	UE_API FText          GetSelectedAssetLabel() const;
	UE_API bool           HasAssetSelected() const;

	// State
	TArray<FDataflowTemplateOption> Templates;
	TWeakPtr<SWindow>               OwnerWindow;
	TWeakPtr<SComboButton>          AssetComboButton;
	FDataflowPickerResult           CandidateResult;
	FDataflowPickerResult           Result;
};

#undef UE_API
