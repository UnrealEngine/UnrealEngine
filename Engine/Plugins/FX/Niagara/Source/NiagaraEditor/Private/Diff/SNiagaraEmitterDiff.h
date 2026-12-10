// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetDefinition.h"
#include "UObject/GCObject.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SNiagaraDiffVersionPicker;
class SNiagaraSystemDiff;
class UNiagaraEmitter;
class UNiagaraSystem;

/** One version of each of two emitters side by side, shown through the system diff window on placeholder systems as the emitter editor shows them; both sides may be the same emitter. */
class SNiagaraEmitterDiff : public SCompoundWidget, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SNiagaraEmitterDiff) {}
		SLATE_ARGUMENT(UNiagaraEmitter*, OldEmitter)
		SLATE_ARGUMENT(UNiagaraEmitter*, NewEmitter)
		SLATE_ARGUMENT(FText, OldLabel)
		SLATE_ARGUMENT(FText, NewLabel)
		/** Versions shown first; one the emitter doesn't have, or an invalid guid, means the exposed version. */
		SLATE_ARGUMENT(FGuid, OldVersion)
		SLATE_ARGUMENT(FGuid, NewVersion)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	static void OpenDiffWindow(UNiagaraEmitter& OldEmitter, UNiagaraEmitter& NewEmitter, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision);

	static bool CanDiffAgainstSaved(const UNiagaraEmitter& Emitter);

	/** Compares the emitter saved on disk with WorkingEmitter, e.g. the emitter editor's copy with unapplied edits, starting on Version. */
	static void OpenDiffAgainstSaved(UNiagaraEmitter& Emitter, UNiagaraEmitter& WorkingEmitter, const FGuid& Version);

	/** Compares two versions of the same emitter. */
	static void OpenVersionDiff(UNiagaraEmitter& Emitter, const FGuid& OldVersion, const FGuid& NewVersion);

	/** The window for the current versions, replaced when a version changes; for tests. */
	TSharedPtr<SNiagaraSystemDiff> GetSystemDiff() const { return SystemDiff; }

	//~ Begin FGCObject Interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject Interface

private:
	static void OpenWindow(UNiagaraEmitter& OldEmitter, UNiagaraEmitter& NewEmitter, const FText& OldLabel, const FText& NewLabel, const FGuid& OldVersion, const FGuid& NewVersion);

	void Rebuild();
	void OnVersionPicked(const FGuid& Version);
	EVisibility GetVersionPickersVisibility() const;
	FText GetSideLabel(bool bIsOldSide) const;

	TObjectPtr<UNiagaraEmitter> OldEmitter;
	TObjectPtr<UNiagaraEmitter> NewEmitter;

	/** Each holds a copy of one version, so nothing done in the window reaches the emitters. */
	TObjectPtr<UNiagaraSystem> OldDiffSystem;
	TObjectPtr<UNiagaraSystem> NewDiffSystem;

	FText OldLabel;
	FText NewLabel;
	TSharedPtr<SNiagaraDiffVersionPicker> OldVersionPicker;
	TSharedPtr<SNiagaraDiffVersionPicker> NewVersionPicker;
	TSharedPtr<SBox> SystemDiffContainer;
	TSharedPtr<SNiagaraSystemDiff> SystemDiff;
};
