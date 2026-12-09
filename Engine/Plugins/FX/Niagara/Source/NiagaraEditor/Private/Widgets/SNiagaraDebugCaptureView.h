// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "NiagaraSimCacheCapture.h"
#include "ViewModels/NiagaraSimCacheViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"

class FNiagaraSimCacheCapture;
class UNiagaraComponent;
class UNiagaraSimCache;
template <typename OptionType> class SComboBox;

enum class ENiagaraDebugCaptureFrameMode : uint8
{
	// Capture a single frame and display the results in the Niagara editor.
	SingleFrame,
	// Capture a user defined number of frames, and open the results in a standalone editor.
	MultiFrame
};

class SNiagaraDebugCaptureView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraDebugCaptureView)
	{}

	SLATE_END_ARGS();

	DECLARE_DELEGATE(FOnRequestSpreadsheetTab)
	DECLARE_DELEGATE_OneParam(FOnSelectionPanelVisibilityChanged, bool /*bVisible*/)

	void OnNumFramesChanged(int32 InNumFrames);
	void GetComponentNameAndTooltip(const UNiagaraComponent* InComponent, FText& OutName, FText& OutTooltip) const;
	TSharedRef<SWidget> GenerateCaptureMenuContent();

	/** Rebuilds the list of capturable components backing the target picker; called on construction and when the picker opens. */
	void RefreshComponentItems();
	TSharedRef<SWidget> GenerateComponentComboItem(TWeakObjectPtr<UNiagaraComponent> Item) const;
	void OnComponentSelectionChanged(TWeakObjectPtr<UNiagaraComponent> NewSelection, ESelectInfo::Type SelectInfo);

	FText GetCaptureLabel();
	FText GetCaptureTooltip();
	FSlateIcon GetCaptureIcon();
	void Construct(const FArguments& InArgs, const TSharedRef<FNiagaraSystemViewModel> SystemViewModel, const TSharedRef<FNiagaraSimCacheViewModel> SimCacheViewModel);
	SNiagaraDebugCaptureView();
	virtual ~SNiagaraDebugCaptureView() override;
	FOnRequestSpreadsheetTab& OnRequestSpreadsheetTab() {return RequestSpreadsheetTab; }

	/** Effective rail visibility: the user wants it shown AND there is captured frame data to interact with. */
	bool IsSelectionPanelVisible() const { return bSelectionPanelVisible && HasFrameData(); }

	/** Whether the cache currently holds frame data; gates the rail and its toggle (nothing to pick/filter before a capture). */
	bool HasFrameData() const { return SimCacheViewModel.IsValid() && SimCacheViewModel->IsCacheValid(); }

	/** Fires when the panel is toggled, so the owning tab can add or remove the resizable rail slot. */
	FOnSelectionPanelVisibilityChanged& OnSelectionPanelVisibilityChanged() { return SelectionPanelVisibilityChangedDelegate; }

	/** Persisted width fraction of the selection rail, so toggling it off and back on restores the user's size. */
	float GetSelectionPanelWidthFraction() const { return SelectionPanelWidthFraction; }
	void SetSelectionPanelWidthFraction(float InFraction) { SelectionPanelWidthFraction = InFraction; }

protected:
	/** Returns the chosen capture target, or the preview component when the chosen target is no longer valid. */
	UNiagaraComponent* ResolveTargetComponent() const;

	/** Restarts an inactive target so capture begins from the first frame, routing the editor preview component through the view model's ResetSystem. */
	void EnsureTargetActiveForCapture(UNiagaraComponent* TargetComponent);

	/** Sets the capture mode and persists it as a global preference in UNiagaraEditorConfig. */
	void SetCaptureFrameMode(ENiagaraDebugCaptureFrameMode InFrameMode);

	/** Compact label and full tooltip for the resolved capture target, for inline display in the toolbar. */
	FText GetTargetComponentLabel() const;
	FText GetTargetComponentTooltip() const;

	void ToggleSelectionPanel();

	/** Re-evaluates effective rail visibility and notifies the tab only when it actually changes (e.g. a capture creates frame data). */
	void RefreshSelectionPanelVisibility();
	void OnViewDataChanged(const bool bFullRefresh);

	void OnCaptureSelected();
	void OnSingleFrameSelected();
	void OnMultiFrameSelected();
	void OnCaptureComplete(UNiagaraSimCache* CapturedSimCache);

	ENiagaraDebugCaptureFrameMode FrameMode = ENiagaraDebugCaptureFrameMode::SingleFrame;
	
	FNiagaraSimCacheCapture SimCacheCapture;

	TWeakObjectPtr<UNiagaraComponent> WeakTargetComponent;
	TArray<TWeakObjectPtr<UNiagaraComponent>> ComponentItems;
	TSharedPtr<SComboBox<TWeakObjectPtr<UNiagaraComponent>>> ComponentComboBox;
	int32 NumFrames = 1;
	bool bIsCaptureActive = false;
	TSharedPtr<FNiagaraSimCacheViewModel> SimCacheViewModel;
	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel;
	FOnRequestSpreadsheetTab RequestSpreadsheetTab;
	bool bSelectionPanelVisible = true;
	bool bLastBroadcastSelectionPanelVisible = false;
	float SelectionPanelWidthFraction = 0.25f;
	FOnSelectionPanelVisibilityChanged SelectionPanelVisibilityChangedDelegate;
};
