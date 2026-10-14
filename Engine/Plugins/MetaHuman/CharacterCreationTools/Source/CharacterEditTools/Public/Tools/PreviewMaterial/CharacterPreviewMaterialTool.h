// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Text.h"
#include "Misc/NotNull.h"
#include "Math/Color.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

// CharacterEditState
#include "PreviewMaterials/CharacterPreviewMaterialState.h"

// CharacterEditTools
#include "Tools/CharacterEditToolBase.h"

#include "CharacterPreviewMaterialTool.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class USkeletalMesh;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UCharacterPreviewMaterialConfig;
class UCharacterPreviewMaterialsConfig;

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
 * A UObject so it scripts and its committed State rides the transaction buffer (only State is transactional).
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
	};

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

	/** Display name of the active appearance, or empty. */
	UE_API FText GetActiveDisplayName() const;

	/** The catalog's selectable appearances, for the picker. */
	UE_API TArray<FAppearanceEntry> GetAppearances() const;

	/** Current edit-state; the host persists it on OnCommitted. */
	UE_API const FCharacterPreviewMaterialState& GetState() const;

	/** Restores a host-held value (restore-on-open); re-applies without firing OnCommitted. */
	UE_API void SetState(const FCharacterPreviewMaterialState& InState);

	/** Applies the active appearance's per-slot materials onto the attached meshes (matched by slot name). */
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

	/** Committed edit-state; transactional so undo/redo snapshots it. */
	UPROPERTY(VisibleAnywhere, Category = "State")
	FCharacterPreviewMaterialState State;

	UPROPERTY(VisibleAnywhere, Category = "Preview", Transient, NonTransactional)
	FName PreviewAppearance;

	UPROPERTY(VisibleAnywhere, Category = "Preview", Transient, NonTransactional)
	TArray<FCharacterPreviewMaterialSlotBackup> PreviewMaterialBackups;

	UPROPERTY(VisibleAnywhere, Category = "Preview", Transient, NonTransactional)
	TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> PreviewMaterialInstances;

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
