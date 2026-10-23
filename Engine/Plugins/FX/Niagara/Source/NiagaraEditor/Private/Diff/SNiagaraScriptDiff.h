// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetDefinition.h"
#include "Containers/ArrayView.h"
#include "Diff/NiagaraDiffTypes.h"
#include "DiffResults.h"
#include "Styling/SlateTypes.h"
#include "UObject/GCObject.h"
#include "Widgets/SCompoundWidget.h"

class SNiagaraDiffTree;
class UNiagaraScript;

namespace SNiagaraScriptDiffPrivate
{
	class SGraphPane;
}

/** One version of each of two scripts side by side as read-only graphs, with the differences listed and highlighted; both sides may be the same script. */
class SNiagaraScriptDiff : public SCompoundWidget, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SNiagaraScriptDiff) {}
		SLATE_ARGUMENT(UNiagaraScript*, OldScript)
		SLATE_ARGUMENT(UNiagaraScript*, NewScript)
		/** Shown above each graph, e.g. "ScaleColor (CL 1234)". */
		SLATE_ARGUMENT(FText, OldLabel)
		SLATE_ARGUMENT(FText, NewLabel)
		/** Versions shown first; one the script doesn't have, or an invalid guid, means the exposed version. */
		SLATE_ARGUMENT(FGuid, OldVersion)
		SLATE_ARGUMENT(FGuid, NewVersion)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	static void OpenDiffWindow(UNiagaraScript& OldScript, UNiagaraScript& NewScript, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision);

	static bool CanDiffAgainstSaved(const UNiagaraScript& Script);

	/** Compares the script saved on disk with WorkingScript, e.g. the script editor's copy with unapplied edits, starting on Version. */
	static void OpenDiffAgainstSaved(UNiagaraScript& Script, UNiagaraScript& WorkingScript, const FGuid& Version);

	/** Compares two versions of the same script. */
	static void OpenVersionDiff(UNiagaraScript& Script, const FGuid& OldVersion, const FGuid& NewVersion);

	/** The highlights both graphs draw, one per changed node or pin; for tests. */
	const TArray<FDiffSingleResult>& GetDiffResults() const { return *DiffResults; }

	//~ Begin FGCObject Interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject Interface

private:
	static void OpenWindow(UNiagaraScript& OldScript, UNiagaraScript& NewScript, const FText& OldLabel, const FText& NewLabel, const FGuid& OldVersion, const FGuid& NewVersion);

	TSharedRef<SWidget> MakeToolbar();
	FReply CopyAsText() const;
	void RunDiff();
	void BuildDiffResults(const FNiagaraDiffEntry& Entry, const FNiagaraDiffEntry* NodeEntry);
	void OnDiffSelectionChanged(TConstArrayView<const FNiagaraDiffEntry*> Chain);
	int32 GetFocusedDiffResult() const { return FocusedDiffResult; }
	FString GetSideDescription(bool bIsOldSide) const;
	ECheckBoxState GetLinkGraphViewsState() const;
	void OnLinkGraphViewsChanged(ECheckBoxState NewState);
	void UpdateGraphViewLock();

	TObjectPtr<UNiagaraScript> OldScript;
	TObjectPtr<UNiagaraScript> NewScript;

	/** Copies shown and diffed so nothing done in the graphs reaches the assets; one copy when both sides are the same script. */
	TObjectPtr<UNiagaraScript> OldViewScript;
	TObjectPtr<UNiagaraScript> NewViewScript;

	FText OldLabel;
	FText NewLabel;
	TSharedPtr<SNiagaraDiffTree> DiffTree;
	TSharedPtr<SNiagaraScriptDiffPrivate::SGraphPane> OldPane;
	TSharedPtr<SNiagaraScriptDiffPrivate::SGraphPane> NewPane;
	TSharedPtr<FNiagaraDiffEntry> Root;
	TSharedPtr<TArray<FDiffSingleResult>> DiffResults;
	TMap<const FNiagaraDiffEntry*, int32> DiffResultByEntry;
	int32 FocusedDiffResult = INDEX_NONE;
	bool bLinkGraphViews = true;
};
