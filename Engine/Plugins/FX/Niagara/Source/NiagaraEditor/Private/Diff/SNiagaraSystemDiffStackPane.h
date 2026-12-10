// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Diff/NiagaraDiffStackFocus.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/SCompoundWidget.h"

class FActiveTimerHandle;
class FDetailTreeNode;
class FEditorViewportClient;
class FNiagaraSystemViewModel;
class IDetailsView;
class SBox;
class SNiagaraSimCacheViewport;
class SWidgetSwitcher;
class UNiagaraComponent;
class UNiagaraStackEntry;
class UNiagaraSystem;

/** One side of a system diff: the system's stack, read only and isolated from the asset it was built from. */
class SNiagaraSystemDiffStackPane : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraSystemDiffStackPane)
		: _IsCopyOfEditedAsset(false)
	{}
		SLATE_ARGUMENT(UNiagaraSystem*, System)
		SLATE_ARGUMENT(FText, Title)
		SLATE_ARGUMENT(FText, TitleToolTip)
		/** A copy of an asset being edited can hold out of date compiled scripts while claiming to be ready, so the preview always compiles it; anything else, e.g. a loaded revision, is only compiled when it can't run. */
		SLATE_ARGUMENT(bool, IsCopyOfEditedAsset)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SNiagaraSystemDiffStackPane() override;

	/** Shows the emitter or system the focus belongs to and scrolls to the closest matching row; an empty focus shows everything, and a focus on an emitter this side doesn't have shows nothing. */
	void Focus(const FNiagaraDiffStackFocus& InFocus);

	/** Colours the rows of every difference that exists on this side, and marks their parents more faintly. */
	void MarkChanges(const FNiagaraDiffEntry& Root, bool bIsOldSide);

	TOptional<FLinearColor> GetChangeColor(const UNiagaraStackEntry& StackEntry) const;
	UNiagaraStackEntry* FindRowForFocus(const FNiagaraDiffStackFocus& InFocus) const;

	/** Simulates this side's copy of the system in a viewport above the stack; nothing is built or run until enabled. */
	void SetPreviewEnabled(bool bEnabled);
	void SetPreviewPaused(bool bPaused);
	void RestartPreview();
	/** An emitter only the other side has renders nothing. */
	void SetPreviewIsolatesFocus(bool bIsolate);
	/** Null while the preview is off. */
	TSharedPtr<FEditorViewportClient> GetPreviewViewportClient() const;

private:
	/** The stack widget only rebuilds its tree on tick, so a row in a newly selected emitter can't be scrolled to until then. */
	EActiveTimerReturnType SelectPendingRow(double InCurrentTime, float InDeltaTime);

	/** Advanced rows are filtered out until their item shows advanced; returns true if any item had to be switched. */
	bool RevealAdvancedAncestors(UNiagaraStackEntry& Row);
	void SelectAll();
	void UpdatePreviewIsolation();

	TSharedRef<SWidget> MakeUserParametersView(UNiagaraSystem& System);

	/** Keeps the focused user parameter's details row highlighted, finding it again when the details view rebuilds its rows. */
	EActiveTimerReturnType UpdateUserParameterHighlight(double InCurrentTime, float InDeltaTime);
	void ClearUserParameterHighlight();

	TSharedPtr<FNiagaraSystemViewModel> SystemViewModel;
	TMap<TObjectKey<UNiagaraStackEntry>, FLinearColor> ChangeColors;
	TSharedPtr<SWidgetSwitcher> ContentSwitcher;
	TSharedPtr<SBox> PreviewContainer;
	TSharedPtr<SNiagaraSimCacheViewport> PreviewViewport;
	TWeakObjectPtr<UNiagaraComponent> PreviewComponent;
	/** Invalid when only the other side has the emitter. */
	FGuid FocusedEmitterHandleId;
	bool bFocusTargetsEmitter = false;
	bool bIsCopyOfEditedAsset = false;
	bool bPreviewIsolatesFocus = false;
	TSharedPtr<IDetailsView> UserParametersDetailsView;
	FName HighlightedUserParameter;
	TWeakPtr<FDetailTreeNode> HighlightedUserParameterNode;
	TSharedPtr<FActiveTimerHandle> UserParameterHighlightTimer;
	int32 UserParameterSearchesLeft = 0;
	bool bFoundUserParameterNode = false;
	TWeakObjectPtr<UNiagaraStackEntry> CurrentOwnerRoot;
	TWeakObjectPtr<UNiagaraStackEntry> PendingRow;
	int32 PendingRowFrameDelay = 0;
	TSharedPtr<FActiveTimerHandle> PendingRowTimer;
};
