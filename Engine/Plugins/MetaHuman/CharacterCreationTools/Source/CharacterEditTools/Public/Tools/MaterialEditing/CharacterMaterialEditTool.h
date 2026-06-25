// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Map.h"
#include "Internationalization/Text.h"

// CoreUObject
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

// CharacterEditTools
#include "Tools/CharacterEditToolBase.h"

#include "CharacterMaterialEditTool.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class UCharacterMaterialEditConfig;
class USkeletalMesh;

/**
 * Host-agnostic, data-driven material-edit tool: keeps a working copy of a host-supplied struct and applies
 * it to materials per a UCharacterMaterialEditConfig schema.
 *
 * State (UCharacterEditToolBase contract): edits touch only WorkingState; Commit() snapshots State via
 * Modify() and publishes WorkingState into it; undo restores State and ReconcileAfterUndo() re-syncs.
 *
 * Self-applying: OnChanged is bound to ApplyToTargets(), so edits reach materials with no host wiring.
 * Target meshes attach later via SetTargetMeshes() (keyed by config name); apply is a no-op until then.
 */
UCLASS(MinimalAPI, Transient)
class UCharacterMaterialEditTool : public UCharacterEditToolBase
{
	GENERATED_BODY()

public:
	/** Init payload, supplied once via Initialize(). */
	struct FInitParams
	{
		/** Initial edit-state seeded into the working copy. */
		FInstancedStruct InitialState;

		/** Label for undo transactions. */
		FText TransactionSessionName;

		/** Registry id used by tool builders. */
		FName ToolName;

		/** Field-to-parameter schema to apply from. */
		const UCharacterMaterialEditConfig* Config = nullptr;
	};

	/** Seeds state/label/name/config. Call once; does not broadcast. */
	UE_API void Initialize(const FInitParams& InParams);

	/** Config to apply from; may be null. */
	UE_API const UCharacterMaterialEditConfig* GetConfig() const;

	/** Live preview: writes WorkingState and broadcasts OnChanged. No transaction. */
	UE_API void PreviewState(const FInstancedStruct& InState);

	/** Replaces committed + working state and broadcasts OnChanged. For restore/cancel. */
	UE_API void SetState(const FInstancedStruct& InState);

	/** Current working edit-state. */
	UE_API const FInstancedStruct& GetState() const;

	/** Broadcasts OnChanged for a live edit; does NOT persist. Pair with Commit(). */
	UE_API void NotifyEdited();

	/** Commits WorkingState into State under a transaction, fires OnCommitted. No-op if unchanged. */
	UE_API void Commit();

	/** Attaches target meshes (empty = detach), keyed by config name. Held weakly; applies immediately. */
	UE_API void SetTargetMeshes(const TMap<FName, TObjectPtr<USkeletalMesh>>& InMeshesByName);

	/** Applies working state through the config mappings onto the meshes' MIDs. No-op without both. */
	UE_API void ApplyToTargets();

	//~Begin UObject interface
	/** Binds self-apply (OnChanged -> ApplyToTargets) on real instances. */
	UE_API virtual void PostInitProperties() override;
	//~End UObject interface

protected:
	//~Begin UCharacterEditToolBase interface
	/** Re-sync the working copy to the undo-restored State and repaint. */
	UE_API virtual void ReconcileAfterUndo() override;
	//~End UCharacterEditToolBase interface

private:
	/** Committed edit-state on the transaction buffer; only Commit() writes it. */
	UPROPERTY(VisibleAnywhere, Category = "State")
	FInstancedStruct State;

	/** Live working state / preview source. NonTransactional; ReconcileAfterUndo() re-syncs it. */
	UPROPERTY(VisibleAnywhere, Category = "State", Transient, NonTransactional)
	FInstancedStruct WorkingState;

	/** Schema to apply from. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Material Edit")
	TObjectPtr<const UCharacterMaterialEditConfig> Config;

	/** Target meshes keyed by config name; held weakly, re-attached per session. */
	UPROPERTY(VisibleAnywhere, NonTransactional, Category = "Material Edit")
	TMap<FName, TWeakObjectPtr<USkeletalMesh>> TargetMeshes;
};

#undef UE_API
