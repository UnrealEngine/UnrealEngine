// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "NiagaraAssetSearchTask.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FActiveTimerHandle;
class SSearchBox;
class UEdGraphNode;
class UNiagaraEmitter;
class UNiagaraScript;
class UNiagaraSystem;

/**
 * Global text search across every Niagara System / Emitter / Script in the project. Tokenises the
 * query (all space-separated words must match, case-insensitive substring) and walks node graphs:
 * node titles, comments, pin display names, pin names, pin defaults. Streams results in via the
 * shared FNiagaraAssetSearchTask.
 */
class SNiagaraFindInNiagara : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraFindInNiagara) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	struct FFindHit
	{
		TWeakObjectPtr<UObject> OwningAsset;
		TWeakObjectPtr<UNiagaraScript> InnerScript;
		TWeakObjectPtr<UEdGraphNode> Node;
		FString NodeTitle;
		FString MatchedText;
		FString LocationLabel;
	};

	struct FHitRow { int32 HitIndex = INDEX_NONE; };

	const FFindHit* GetHit(int32 HitIndex) const;
	void OpenAssetEditorFor(int32 HitIndex);
	void BrowseToAssetFor(int32 HitIndex);

private:
	FReply OnSearchClicked();
	FReply OnCancelClicked();
	void StartAsyncScan();
	void StopAsyncScan(bool bUserCancelled);
	EActiveTimerReturnType TickAsyncScan(double, float);
	void OnAssetReady(UObject* Asset);
	void OnScanComplete(int32 NumProcessed);

	void OnQueryCommitted(const FText& NewText, ETextCommit::Type CommitType);
	void OnQueryChanged(const FText& NewText);
	void OnAssetFilterChanged(const FText& NewText);
	bool AssetNameMatchesFilter(const FString& AssetName) const;

	ECheckBoxState GetIncludeSystemsState() const;
	void OnIncludeSystemsChanged(ECheckBoxState NewState);
	ECheckBoxState GetIncludeEmittersState() const;
	void OnIncludeEmittersChanged(ECheckBoxState NewState);
	ECheckBoxState GetIncludeScriptsState() const;
	void OnIncludeScriptsChanged(ECheckBoxState NewState);

	EVisibility GetSearchButtonVisibility() const;
	EVisibility GetCancelButtonVisibility() const;
	bool IsSearchReady() const;

	FText GetStatusText() const;

	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FHitRow> Row, const TSharedRef<STableViewBase>& OwnerTable);

	void WalkSystem(UNiagaraSystem* System);
	void WalkEmitterScripts(UObject* OwningAsset, UNiagaraEmitter* Emitter, const FString& EmitterPrefix);
	void WalkScriptGraph(UObject* OwningAsset, UNiagaraScript* Script, const FString& LocationLabel);
	void ProcessNode(UObject* OwningAsset, UEdGraphNode* Node, const FString& LocationLabel);
	bool MatchesAllTokens(const FString& Text) const;
	void RebuildRows();

	FString Query;
	FString AssetNameFilter;
	TArray<FString> Tokens;
	bool bIncludeSystems = true;
	bool bIncludeEmitters = true;
	bool bIncludeScripts = true;

	TArray<FFindHit> Hits;
	TArray<TSharedPtr<FHitRow>> Rows;
	TSharedPtr<SListView<TSharedPtr<FHitRow>>> ListView;
	TSharedPtr<SSearchBox> QueryBox;
	FText StatusText;

	FNiagaraAssetSearchTask SearchTask;
	TWeakPtr<FActiveTimerHandle> ActiveTimerHandle;
};
