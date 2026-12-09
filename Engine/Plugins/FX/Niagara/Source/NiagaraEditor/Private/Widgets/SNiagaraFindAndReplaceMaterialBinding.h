// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "NiagaraAssetSearchTask.h"
#include "NiagaraCommon.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FActiveTimerHandle;
class SSearchBox;
class UMaterialInterface;
class UNiagaraEmitter;
class UNiagaraRendererProperties;
class UNiagaraSystem;
struct FNiagaraRendererMaterialParameters;

/** A single discovered material-parameter binding inside a Niagara asset. */
struct FNiagaraMaterialBindingHit
{
	// Top-level asset to Modify()/dirty (a UNiagaraSystem or a standalone UNiagaraEmitter).
	TWeakObjectPtr<UObject> OwningAsset;

	TWeakObjectPtr<UNiagaraEmitter> Emitter;

	TWeakObjectPtr<UNiagaraRendererProperties> Renderer;

	// Index into the renderer's FNiagaraRendererMaterialParameters::Parameters.
	int32 BindingIndex = INDEX_NONE;

	FName MaterialParameterName;

	FNiagaraVariableBase NiagaraVariable;

	TWeakObjectPtr<UMaterialInterface> RendererMaterial;

	bool IsValid() const
	{
		return OwningAsset.IsValid() && Renderer.IsValid() && BindingIndex != INDEX_NONE;
	}
};

/** How OldParameterNamePattern is matched against a binding's material-parameter name. */
enum class ENiagaraMaterialBindingMatchMode : uint8
{
	// Whole name equals the pattern.
	Exact,
	// Name contains every whitespace-separated token in the pattern (any order).
	Substring,
	// Name matches the pattern with * and ? wildcards.
	Wildcard,
};

/** Inputs to a binding scan. */
struct FNiagaraMaterialBindingScanCriteria
{
	// If set, only hits whose renderer references this material (or a MIC chain to it) are returned.
	TWeakObjectPtr<UMaterialInterface> TargetMaterial;

	// Case-insensitive match on MaterialParameterName. Empty matches all.
	FString OldParameterNamePattern;

	ENiagaraMaterialBindingMatchMode MatchMode = ENiagaraMaterialBindingMatchMode::Exact;

	// Package-path roots to restrict the scan to (e.g. "/Game/FX"). Empty scans everything.
	TArray<FString> SearchPaths;

	bool bIncludeSystems = true;
	bool bIncludeEmitters = true;
};

/** Locates and bulk-renames stale Niagara renderer material-parameter bindings. */
class FNiagaraFindAndReplaceMaterialBinding
{
public:
	// Synchronous bulk scan. Loads every matching asset on the calling thread.
	static TArray<FNiagaraMaterialBindingHit> Scan(const FNiagaraMaterialBindingScanCriteria& Criteria);

	// Asset-registry-only query for candidate assets; no loading.
	static TArray<FSoftObjectPath> CollectAssetPathsToScan(const FNiagaraMaterialBindingScanCriteria& Criteria);

	static void ScanLoadedAsset(UObject* Asset, const FNiagaraMaterialBindingScanCriteria& Criteria, TArray<FNiagaraMaterialBindingHit>& OutHits);

	// Renames each hit's MaterialParameterName to NewName in one transaction. Returns the number renamed.
	static int32 ApplyRename(const TArray<FNiagaraMaterialBindingHit>& Hits, FName NewName);

	// Returns the renderer's FNiagaraRendererMaterialParameters, or nullptr. Pointer into renderer storage — don't retain across edits.
	static FNiagaraRendererMaterialParameters* FindMaterialParametersStruct(UNiagaraRendererProperties* Renderer);
};

/**
 * Tab that finds renderer material-parameter bindings matching a name across every Niagara
 * system/emitter and bulk-renames them. Fixes the silent disconnect when a material parameter
 * is renamed outside Niagara.
 */
class SNiagaraFindAndReplaceMaterialBinding : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraFindAndReplaceMaterialBinding) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UMaterialInterface>, InitialTargetMaterial)
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs);

	struct FHitRow
	{
		int32 HitIndex = INDEX_NONE;
		bool bChecked = true;
	};

	const FNiagaraMaterialBindingHit* GetHit(int32 HitIndex) const;
	void OpenAssetEditorFor(int32 HitIndex);
	void BrowseToAssetFor(int32 HitIndex);

private:

	FReply OnScanClicked();
	FReply OnCancelClicked();
	FReply OnApplyClicked();
	ECheckBoxState GetSelectAllState() const;
	void OnSelectAllChanged(ECheckBoxState NewState);

	void StartAsyncScan();
	void StopAsyncScan(bool bUserCancelled);
	EActiveTimerReturnType TickAsyncScan(double InCurrentTime, float InDeltaTime);
	void OnAssetReady(UObject* Asset);
	void OnScanComplete(int32 NumProcessed);

	EVisibility GetScanButtonVisibility() const;
	EVisibility GetCancelButtonVisibility() const;

	TSharedRef<SWidget> MakeTargetMaterialPicker();
	FString GetTargetMaterialObjectPath() const;
	void OnTargetMaterialSelected(const FAssetData& AssetData);

	FText GetStatusText() const;

	void OnOldNameCommitted(const FText& NewText, ETextCommit::Type CommitType);
	void OnNewNameCommitted(const FText& NewText, ETextCommit::Type CommitType);
	void OnOldNameChanged(const FText& NewText);
	void OnNewNameChanged(const FText& NewText);
	FText GetOldNameText() const;
	FText GetNewNameText() const;

	TSharedRef<SWidget> MakeMatchModeCombo();
	FText GetMatchModeLabelText() const;
	void OnMatchModeChanged(TSharedPtr<ENiagaraMaterialBindingMatchMode> NewMode, ESelectInfo::Type SelectInfo);

	void OnSearchPathsChanged(const FText& NewText);
	void OnSearchPathsCommitted(const FText& NewText, ETextCommit::Type CommitType);

	ECheckBoxState GetIncludeSystemsState() const;
	void OnIncludeSystemsChanged(ECheckBoxState NewState);
	ECheckBoxState GetIncludeEmittersState() const;
	void OnIncludeEmittersChanged(ECheckBoxState NewState);

	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FHitRow> Row, const TSharedRef<STableViewBase>& OwnerTable);

	bool IsScanReady() const;
	bool IsApplyReady() const;

	TWeakObjectPtr<UMaterialInterface> TargetMaterial;
	FString OldName;
	FName NewName;
	ENiagaraMaterialBindingMatchMode MatchMode = ENiagaraMaterialBindingMatchMode::Exact;
	FString SearchPaths;
	bool bIncludeSystems = true;
	bool bIncludeEmitters = true;

	TArray<FNiagaraMaterialBindingHit> Hits;
	TArray<TSharedPtr<FHitRow>> Rows;

	TSharedPtr<SListView<TSharedPtr<FHitRow>>> ListView;
	TSharedPtr<SSearchBox> OldNameBox;
	TSharedPtr<SSearchBox> NewNameBox;
	TArray<TSharedPtr<ENiagaraMaterialBindingMatchMode>> MatchModeOptions;

	TArray<FString> CachedMaterialParameterNames;

	void RebuildMaterialParameterCache();
	void OnShowingParameterSuggestions(const FString& Text, TArray<FString>& OutSuggestions);

	FText StatusText;

	FNiagaraMaterialBindingScanCriteria PendingCriteria;
	FNiagaraAssetSearchTask SearchTask;
	TWeakPtr<FActiveTimerHandle> ActiveTimerHandle;
};
