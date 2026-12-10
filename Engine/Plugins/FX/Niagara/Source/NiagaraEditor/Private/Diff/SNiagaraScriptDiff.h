// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

/** One version of each of two scripts side by side as read-only graphs, highlighting the graph changes of a diff. */
class SNiagaraScriptDiffGraphs : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraScriptDiffGraphs)
		: _AllowVersionChange(true)
	{}
		/** Off when the owner's diff is fixed to the versions first shown. */
		SLATE_ARGUMENT(bool, AllowVersionChange)
		/** Either side's version picker changed; the owner should diff the new versions and call SetDiff. */
		SLATE_EVENT(FSimpleDelegate, OnVersionChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** The scripts must be kept alive by the owner; a null script is one the side doesn't have, and a version the script doesn't have, or an invalid guid, means the exposed version. */
	void SetScripts(UNiagaraScript* OldScript, UNiagaraScript* NewScript, const FText& OldTitle, const FText& NewTitle, const FGuid& OldVersion, const FGuid& NewVersion);

	FGuid GetOldVersion() const;
	FGuid GetNewVersion() const;

	/** Highlights the graph changes below Root, which must outlive this widget's use of it. */
	void SetDiff(const FNiagaraDiffEntry& Root);

	/** Highlights every node as added or removed, for a script only one side has. */
	void SetWholeScriptDiff();

	/** Jumps both graphs to the deepest highlighted entry in the root-first chain. */
	void Focus(TConstArrayView<const FNiagaraDiffEntry*> Chain);

	const TArray<FDiffSingleResult>& GetDiffResults() const { return *DiffResults; }

	TSharedRef<SWidget> MakeLinkViewsToggle();

private:
	void BuildDiffResults(const FNiagaraDiffEntry& Entry, const FNiagaraDiffEntry* NodeEntry);
	/** Highlights the Map Get and Map Set pins that use the parameter. */
	void AddParameterResults(const FNiagaraDiffEntry& ParameterEntry);
	int32 GetFocusedDiffResult() const { return FocusedDiffResult; }
	ECheckBoxState GetLinkGraphViewsState() const;
	void OnLinkGraphViewsChanged(ECheckBoxState NewState);
	void UpdateGraphViewLock();

	FSimpleDelegate OnVersionChanged;
	TSharedPtr<SNiagaraScriptDiffPrivate::SGraphPane> OldPane;
	TSharedPtr<SNiagaraScriptDiffPrivate::SGraphPane> NewPane;
	TSharedPtr<TArray<FDiffSingleResult>> DiffResults;
	TMap<const FNiagaraDiffEntry*, int32> DiffResultByEntry;
	int32 FocusedDiffResult = INDEX_NONE;
	bool bAllowVersionChange = true;
	bool bLinkGraphViews = true;
};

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
	const TArray<FDiffSingleResult>& GetDiffResults() const { return Graphs->GetDiffResults(); }

	//~ Begin FGCObject Interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject Interface

private:
	static void OpenWindow(UNiagaraScript& OldScript, UNiagaraScript& NewScript, const FText& OldLabel, const FText& NewLabel, const FGuid& OldVersion, const FGuid& NewVersion);

	TSharedRef<SWidget> MakeToolbar();
	FReply CopyAsText() const;
	void RunDiff();
	void OnDiffSelectionChanged(TConstArrayView<const FNiagaraDiffEntry*> Chain);
	FString GetSideDescription(bool bIsOldSide) const;

	TObjectPtr<UNiagaraScript> OldScript;
	TObjectPtr<UNiagaraScript> NewScript;

	/** Copies shown and diffed so nothing done in the graphs reaches the assets; one copy when both sides are the same script. */
	TObjectPtr<UNiagaraScript> OldViewScript;
	TObjectPtr<UNiagaraScript> NewViewScript;

	FText OldLabel;
	FText NewLabel;
	TSharedPtr<SNiagaraDiffTree> DiffTree;
	TSharedPtr<SNiagaraScriptDiffGraphs> Graphs;
	TSharedPtr<FNiagaraDiffEntry> Root;
};
