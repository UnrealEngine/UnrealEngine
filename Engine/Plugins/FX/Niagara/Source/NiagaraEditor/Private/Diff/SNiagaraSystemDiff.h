// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetDefinition.h"
#include "Diff/NiagaraDiffTypes.h"
#include "Misc/Optional.h"
#include "UObject/GCObject.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/STreeView.h"

class FEditorViewportClient;
class SNiagaraSystemDiffStackPane;
class UNiagaraSystem;

/** Tree of the stack-level differences between two revisions of a Niagara system, beside the two stacks. */
class SNiagaraSystemDiff : public SCompoundWidget, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SNiagaraSystemDiff) {}
		SLATE_ARGUMENT(UNiagaraSystem*, OldSystem)
		SLATE_ARGUMENT(UNiagaraSystem*, NewSystem)
		SLATE_ARGUMENT(FRevisionInfo, OldRevision)
		SLATE_ARGUMENT(FRevisionInfo, NewRevision)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	static void OpenDiffWindow(UNiagaraSystem& OldSystem, UNiagaraSystem& NewSystem, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision);

	/** True when the system's package has been saved to disk, so its unsaved changes can be diffed. */
	static bool CanDiffAgainstSaved(const UNiagaraSystem& System);

	/** Opens a diff of the system's unsaved changes, comparing its package on disk with the system in memory. */
	static void OpenDiffAgainstSaved(UNiagaraSystem& System);

	//~ Begin FGCObject Interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject Interface

private:
	using FEntryRef = TSharedRef<FNiagaraDiffEntry>;

	TSharedRef<SWidget> MakeToolbar();
	FReply CopyAsText() const;
	TSharedRef<ITableRow> GenerateRow(FEntryRef Entry, const TSharedRef<STableViewBase>& OwnerTable);
	void OnTreeSelectionChanged(TSharedPtr<FNiagaraDiffEntry> SelectedEntry, ESelectInfo::Type SelectInfo);
	void GetEntryChildren(FEntryRef Entry, TArray<FEntryRef>& OutChildren) const;
	bool IsEntryVisible(const FNiagaraDiffEntry& Entry) const;

	void RefreshTree();
	FReply SetAllExpansion(bool bExpanded);
	void SetExpansionRecursive(const FEntryRef& Entry, bool bExpanded);
	void GatherVisibleEntries(const FEntryRef& Entry, TArray<FEntryRef>& OutEntries) const;
	FReply SelectAdjacentDifference(int32 Direction);

	FText GetSummaryText() const;
	ECheckBoxState GetShowCosmeticState() const;
	void OnShowCosmeticChanged(ECheckBoxState NewState);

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
	FString OldDescription;
	FString NewDescription;
	TSharedPtr<FNiagaraDiffEntry> Root;
	TArray<FEntryRef> RootItems;
	TMap<const FNiagaraDiffEntry*, TSharedPtr<FNiagaraDiffEntry>> ParentByEntry;
	TSharedPtr<STreeView<FEntryRef>> TreeView;
	int32 NumCosmeticDifferences = 0;
	int32 NumDifferences = 0;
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
	bool bShowCosmetic = false;
};
