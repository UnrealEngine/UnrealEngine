// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "Misc/NotNull.h"
#include "PreviewMaterials/CharacterPreviewMaterialState.h"
#include "Tools/CharacterEditToolBase.h"
#include "Tools/MaterialEditing/CharacterMaterialEditConfig.h"
#include "Tools/MaterialEditing/CharacterMaterialOverrideState.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

#include "CharacterPreviewMaterialTool.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class USkeletalMesh;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UCharacterPreviewMaterialConfig;
class UCharacterPreviewMaterialsConfig;
struct FCharacterMaterialEditOverride;

USTRUCT()
struct FCharacterPreviewMaterialSlotBackup
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TWeakObjectPtr<USkeletalMesh> Mesh;

	UPROPERTY(Transient)
	FName SlotName;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Material;
};

/**
 * Applies a selected appearance's per-slot materials onto the host's target meshes. Target-optional:
 * Initialize() seeds the catalog + state without applying; the host attaches meshes later via
 * SetTargetMeshes() (empty map detaches), so selection can be read/mutated/persisted with no targets.
 * A UObject so it scripts and its committed appearance and override states ride the transaction buffer.
 */
UCLASS(MinimalAPI, Transient)
class UCharacterPreviewMaterialTool : public UCharacterEditToolBase
{
	GENERATED_BODY()

public:
	/** A selectable appearance for the picker: its catalog key plus display name. */
	struct FAppearanceEntry
	{
		/** Key into the config set's Configs. */
		FName Key;

		/** Display name shown in the picker. */
		FText DisplayName;
	};

	/** Tool dependencies, supplied once via Initialize(). */
	struct FInitParams
	{
		/** Appearance catalog (and target meshes). Must outlive the tool. */
		TNotNull<const UCharacterPreviewMaterialsConfig*> ConfigSet;

		/** Initial edit-state (e.g. the asset's persisted value). */
		FCharacterPreviewMaterialState InitialState;

		/** Host-assigned identifier to disambiguate tool instances. */
		FName ToolName;

		/** Initial override state, if persisted by the host. */
		FCharacterMaterialOverrideState InitialMaterialOverrideState;
	};

	/** Fired when committed override state changes and should be persisted; separate from appearance commits. */
	FSimpleMulticastDelegate OnMaterialOverridesCommitted;

	/** Seeds the catalog + initial state. Call once; applies nothing until targets are attached. */
	UE_API void Initialize(const FInitParams& InParams);

	/**
	 * Attaches (empty map detaches) the target meshes, keyed by the config's reference-mesh name (MeshName).
	 * Held weakly (host owns them). Attaching applies the active appearance immediately.
	 */
	UE_API void SetTargetMeshes(const TMap<FName, TObjectPtr<USkeletalMesh>>& InMeshesByName);

	/** Selects the appearance by catalog key and applies it to the targets. */
	UE_API void SetActiveAppearance(FName InAppearanceName);

	/** Applies a catalog appearance without changing committed State, transactions, or OnCommitted. */
	UE_API bool SetPreviewAppearance(FName InAppearanceName);

	/** Removes the temporary override and reapplies the current committed appearance. */
	UE_API void ClearPreviewAppearance();

	/** Temporary override, or NAME_None when the committed appearance is rendered. */
	UE_API FName GetPreviewAppearance() const;

	/** Appearance currently rendered, including any temporary override. */
	UE_API FName GetEffectiveAppearance() const;

	/** Whether a catalog entry exists, including entries hidden from the picker. */
	UE_API bool HasAppearance(FName InAppearanceName) const;

	/** Parameters applied only to the temporary appearance's material instances. */
	UE_API void SetPreviewMaterialParameters(FName InAppearanceName, FLinearColor InColor, float InOpacity);

	UE_API virtual void Shutdown() override;

	/** Effective appearance: the persisted selection, else the config set's DefaultAppearance, else NAME_None. */
	UE_API FName GetActiveAppearance() const;

	/** For scripts: GetActiveAppearance, raising a script error when the tool no longer edits a character. */
	UFUNCTION(meta = (PythonCallable, ScriptName = "GetActiveAppearance"), Category = "Character Preview Material")
	UE_API FName ScriptGetActiveAppearance() const;

	/** For scripts: the keys of the appearances the picker offers, in its order. */
	UFUNCTION(meta = (PythonCallable), Category = "Character Preview Material")
	UE_API TArray<FName> GetAppearanceNames() const;

	/** For scripts: selects one of GetAppearanceNames as one undoable edit. Raises a script error for any other name. */
	UFUNCTION(meta = (PythonCallable), Category = "Character Preview Material")
	UE_API void SelectAppearance(FName AppearanceName);

	/** Display name of the active appearance, or empty. */
	UE_API FText GetActiveDisplayName() const;

	/** The catalog's selectable appearances, for the picker. */
	UE_API TArray<FAppearanceEntry> GetAppearances() const;

	/** Current appearance edit-state; the host persists it on OnCommitted. */
	UE_API const FCharacterPreviewMaterialState& GetState() const;

	/** Restores a host-held value (restore-on-open); re-applies without firing OnCommitted. */
	UE_API void SetState(const FCharacterPreviewMaterialState& InState);

	/** Slots the config allows overriding, with labels, in authored order. Independent of the active appearance. */
	UE_API TArray<FCharacterMaterialOverrideSlotInfo> GetMaterialOverrideSlots() const;

	/** Current working material-override state. */
	UE_API const FCharacterMaterialOverrideState& GetMaterialOverrideState() const;

	/** The last committed material-override state, without any live preview. */
	UE_API const FCharacterMaterialOverrideState& GetCommittedMaterialOverrideState() const;

	/** What the Material Edit tools may write to the slots currently holding an override; pass to their SetTargetMeshes(). */
	UE_API const TArray<FCharacterMaterialSlotRestriction>& GetOverrideRestrictions() const;

	/** Whether applicable overrides loaded and created their instances during the last application. */
	UE_API bool DidMaterialOverridesApplySuccessfully() const;

	/** Live edit of overrides; broadcasts OnChanged only and opens no transaction. */
	UE_API void PreviewMaterialOverrides(const FCharacterMaterialOverrideState& InState);

	/** Commits the working override state under a transaction and fires OnMaterialOverridesCommitted. */
	UE_API void CommitMaterialOverrides();

	/** Restores committed and working override state; broadcasts OnChanged without committing. */
	UE_API void SetMaterialOverrideState(const FCharacterMaterialOverrideState& InState);

	/** Applies the active appearance's per-slot materials, then the working material overrides, onto the attached meshes (matched by slot name). */
	UE_API void ApplyToTargets();

protected:
	//~Begin UCharacterEditToolBase interface
	/** Undo restored State; re-apply to targets and repaint. */
	UE_API virtual void ReconcileAfterUndo() override;
	//~End UCharacterEditToolBase interface

private:
	/** Active appearance config from the catalog, or null. */
	const UCharacterPreviewMaterialConfig* GetActiveConfig() const;
	bool RestorePreviewMaterials();
	void ApplyPreviewParameters(UMaterialInstanceDynamic* InMaterial);

	/** Config entry for a slot, or null when the config does not list it. */
	const FCharacterMaterialEditOverride* FindMaterialOverrideConfig(const FCharacterMaterialMeshSlot& InSlot) const;

	/** Writes the working overrides that the config allows in the effective appearance onto the targets. */
	void ApplyMaterialOverrides();

	/** Committed appearance edit-state; transactional so undo/redo snapshots it. */
	UPROPERTY(VisibleAnywhere, Category = "State")
	FCharacterPreviewMaterialState State;

	/** Committed material overrides; transactional so undo/redo snapshots them. */
	UPROPERTY(VisibleAnywhere, Category = "State")
	FCharacterMaterialOverrideState MaterialOverrideState;

	/** Live override edit-state. NonTransactional; reconcile restores it from MaterialOverrideState. */
	UPROPERTY(VisibleAnywhere, Category = "State", Transient, NonTransactional)
	FCharacterMaterialOverrideState WorkingMaterialOverrideState;

	UPROPERTY(VisibleAnywhere, Category = "Preview", Transient, NonTransactional)
	FName PreviewAppearance;

	UPROPERTY(VisibleAnywhere, Category = "Preview", Transient, NonTransactional)
	TArray<FCharacterPreviewMaterialSlotBackup> PreviewMaterialBackups;

	UPROPERTY(VisibleAnywhere, Category = "Preview", Transient, NonTransactional)
	TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> PreviewMaterialInstances;

	/** Restrictions for the overrides applied by the last ApplyToTargets(). */
	UPROPERTY(VisibleAnywhere, Category = "Preview", Transient, NonTransactional)
	TArray<FCharacterMaterialSlotRestriction> OverrideRestrictions;

	UPROPERTY(Transient, NonTransactional)
	bool bMaterialOverridesAppliedSuccessfully = true;

	FName ParameterAppearance;
	FLinearColor PreviewColor = FLinearColor::White;
	float PreviewOpacity = 1.0f;

	/** Host-supplied appearance catalog; held strongly to keep it alive. */
	UPROPERTY(VisibleAnywhere, Category = "Config", Transient, NonTransactional)
	TObjectPtr<const UCharacterPreviewMaterialsConfig> ConfigSet;

	/** Target meshes, keyed by the config's reference-mesh name (MeshName). Held weakly. */
	UPROPERTY(VisibleAnywhere, Category = "Targets", Transient, NonTransactional)
	TMap<FName, TWeakObjectPtr<USkeletalMesh>> TargetMeshesByName;
};

#undef UE_API
