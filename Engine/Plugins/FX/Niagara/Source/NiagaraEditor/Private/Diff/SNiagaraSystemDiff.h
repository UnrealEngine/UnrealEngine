// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetDefinition.h"
#include "Containers/ArrayView.h"
#include "Diff/NiagaraDiffTypes.h"
#include "Misc/Optional.h"
#include "UObject/GCObject.h"
#include "Widgets/SCompoundWidget.h"

class FEditorViewportClient;
class SNiagaraDiffTree;
class SNiagaraScriptDiffGraphs;
class SNiagaraSystemDiffStackPane;
class SWidgetSwitcher;
class UNiagaraSystem;

/** Tree of the differences between two revisions of a Niagara system, beside the two stacks, or a scratch pad's two graphs when one is selected. */
class SNiagaraSystemDiff : public SCompoundWidget, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SNiagaraSystemDiff)
		: _AssetKind(TEXT("system"))
	{}
		SLATE_ARGUMENT(UNiagaraSystem*, OldSystem)
		SLATE_ARGUMENT(UNiagaraSystem*, NewSystem)
		SLATE_ARGUMENT(FRevisionInfo, OldRevision)
		SLATE_ARGUMENT(FRevisionInfo, NewRevision)
		/** Differences already worked out, e.g. by the emitter differ on placeholder systems; the systems are diffed when unset. */
		SLATE_ARGUMENT(TSharedPtr<FNiagaraDiffEntry>, Root)
		/** Shown in place of the system name and revision when set. */
		SLATE_ARGUMENT(FText, OldLabel)
		SLATE_ARGUMENT(FText, NewLabel)
		/** What the text report calls the diffed asset. */
		SLATE_ARGUMENT(FString, AssetKind)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	static void OpenDiffWindow(UNiagaraSystem& OldSystem, UNiagaraSystem& NewSystem, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision);

	/** The differences shown; for tests. */
	const TSharedPtr<FNiagaraDiffEntry>& GetRoot() const { return Root; }

	/** Shows what selecting the root-first chain of entries shows; for tests. */
	void SelectChain(TConstArrayView<const FNiagaraDiffEntry*> Chain) { OnDiffSelectionChanged(Chain); }

	/** Null unless a scratch pad's graphs are showing in place of the stacks; for tests. */
	TSharedPtr<SNiagaraScriptDiffGraphs> GetShownScratchPadGraphs() const;

	/** True when the system's package has been saved to disk, so its unsaved changes can be diffed. */
	static bool CanDiffAgainstSaved(const UNiagaraSystem& System);

	/** Opens a diff of the system's unsaved changes, comparing its package on disk with the system in memory. */
	static void OpenDiffAgainstSaved(UNiagaraSystem& System);

	//~ Begin FGCObject Interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject Interface

private:
	TSharedRef<SWidget> MakeToolbar();
	FReply CopyAsText() const;
	void OnDiffSelectionChanged(TConstArrayView<const FNiagaraDiffEntry*> Chain);
	/** Returns false, leaving the stacks showing, when a side the entry should have a scratch pad on doesn't. */
	bool ShowScratchPad(const FNiagaraDiffEntry& OwnerEntry, const FNiagaraDiffEntry& ScratchPadEntry);
	bool IsShowingScratchPad() const;
	EVisibility GetScratchPadControlsVisibility() const;

	TSharedRef<SWidget> MakePreviewBanner();
	ECheckBoxState GetPreviewState() const;
	void OnPreviewChanged(ECheckBoxState NewState);
	void ApplyPreviewEnabled();
	EVisibility GetPreviewControlsVisibility() const;
	ECheckBoxState GetIsolatePreviewSelectionState() const;
	void OnIsolatePreviewSelectionChanged(ECheckBoxState NewState);
	FText GetMissingPreviewAssetsText() const;
	EVisibility GetMissingPreviewAssetsVisibility() const;
	FText GetPausePreviewText() const;
	FReply TogglePreviewPaused();
	FReply RestartPreview();
	ECheckBoxState GetLinkPreviewCamerasState() const;
	void OnLinkPreviewCamerasChanged(ECheckBoxState NewState);
	void StartPreviewCameraSync();
	/** Compares against the camera both previews had at the last sync. */
	bool HasPreviewCameraMoved(const FEditorViewportClient& ViewportClient) const;
	EActiveTimerReturnType SyncPreviewCameras(double InCurrentTime, float InDeltaTime);

	TObjectPtr<UNiagaraSystem> OldSystem;
	TObjectPtr<UNiagaraSystem> NewSystem;

	/** Copies shown in the stack panes so nothing done there can reach the diffed assets. */
	TObjectPtr<UNiagaraSystem> OldViewSystem;
	TObjectPtr<UNiagaraSystem> NewViewSystem;

	TSharedPtr<SNiagaraSystemDiffStackPane> OldPane;
	TSharedPtr<SNiagaraSystemDiffStackPane> NewPane;
	TSharedPtr<SWidgetSwitcher> PaneSwitcher;
	TSharedPtr<SNiagaraScriptDiffGraphs> ScratchPadGraphs;
	/** The scratch pad entry ScratchPadGraphs was last set up for. */
	const FNiagaraDiffEntry* ScratchPadGraphsEntry = nullptr;
	FString OldDescription;
	FString NewDescription;
	FString AssetKind;
	TSharedPtr<FNiagaraDiffEntry> Root;
	TSharedPtr<SNiagaraDiffTree> DiffTree;
	/** Unset until the preview is first enabled. */
	TOptional<TArray<FString>> MissingPreviewAssets;
	TSharedPtr<FActiveTimerHandle> PreviewCameraSyncTimer;
	FVector LastPreviewCameraLocation = FVector::ZeroVector;
	FVector LastPreviewCameraLookAt = FVector::ZeroVector;
	FRotator LastPreviewCameraRotation = FRotator::ZeroRotator;
	bool bIsolatePreviewSelection = true;
	bool bLinkPreviewCameras = true;
	bool bPreviewEnabled = false;
	bool bPreviewPaused = false;
};
