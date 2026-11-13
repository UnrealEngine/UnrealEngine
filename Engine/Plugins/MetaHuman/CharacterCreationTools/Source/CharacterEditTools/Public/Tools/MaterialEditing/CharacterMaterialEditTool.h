// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"

// CoreUObject
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

// CharacterEditTools
#include "Tools/CharacterEditToolBase.h"
#include "Tools/MaterialEditing/CharacterMaterialOverrideState.h"
#include "Tools/MaterialEditing/Mappings/CharacterMaterialEditMapping.h"

#include "CharacterMaterialEditTool.generated.h"

#define UE_API CHARACTEREDITTOOLS_API

class UCharacterMaterialEditConfig;
class USkeletalMesh;

/** One field of a material tool's state, as scripts read and set it. */
USTRUCT(BlueprintType)
struct FCharacterMaterialEditField
{
	GENERATED_BODY()

	/** The field's name in the tool's state, as get_values and set_field_values name it. */
	UPROPERTY(BlueprintReadOnly, Category = "Character Material Edit")
	FName Name;

	/** The property bag value type, with its struct, enum or class and any container: "Float", "Struct:LinearColor", "Array of Float". */
	UPROPERTY(BlueprintReadOnly, Category = "Character Material Edit")
	FString Type;

	/** The committed value as text, in the form SetFieldValues accepts. GetValues gives the values typed. */
	UPROPERTY(BlueprintReadOnly, Category = "Character Material Edit")
	FString Value;

	/** The config's default for the field, as text. Empty when the config has none. */
	UPROPERTY(BlueprintReadOnly, Category = "Character Material Edit")
	FString DefaultValue;

	/** The range a numeric field accepts, as authored in the config; unset when it has none. Values outside it are refused. */
	UPROPERTY(BlueprintReadOnly, Category = "Character Material Edit")
	TOptional<double> ClampMin;

	UPROPERTY(BlueprintReadOnly, Category = "Character Material Edit")
	TOptional<double> ClampMax;

	/** The range the editor's slider offers, as authored in the config; unset when it has none. */
	UPROPERTY(BlueprintReadOnly, Category = "Character Material Edit")
	TOptional<double> UIMin;

	UPROPERTY(BlueprintReadOnly, Category = "Character Material Edit")
	TOptional<double> UIMax;

	/** The field's unit, such as "Degrees", its tooltip and its category, as authored in the config; empty when it has none. */
	UPROPERTY(BlueprintReadOnly, Category = "Character Material Edit")
	FString Units;

	UPROPERTY(BlueprintReadOnly, Category = "Character Material Edit")
	FString ToolTip;

	UPROPERTY(BlueprintReadOnly, Category = "Character Material Edit")
	FString Category;
};

/**
 * Host-agnostic, data-driven material-edit tool: keeps a working copy of a host-supplied struct and applies
 * it to materials per a UCharacterMaterialEditConfig schema.
 *
 * State (UCharacterEditToolBase contract): edits touch only WorkingState; Commit() snapshots State via
 * Modify() and publishes WorkingState into it; undo restores State and ReconcileAfterUndo() re-syncs.
 *
 * Self-applying: OnChanged is bound to ApplyToTargets(), so edits reach materials with no host wiring.
 * Hosts bind concrete material targets; SetTargetMeshes snapshots the current mesh-slot MIDs for preview hosts.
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

	/** The last committed edit-state, without any live preview. */
	UE_API const FInstancedStruct& GetCommittedState() const;

	/** Broadcasts OnChanged for a live edit; does NOT persist. Pair with Commit(). */
	UE_API void NotifyEdited();

	/** Commits WorkingState into State under a transaction, fires OnCommitted. No-op if unchanged. */
	UE_API void Commit();

	/**
	 * For scripts: every field of the committed state, with its type, its value as text, its default and the ranges,
	 * unit and tooltip authored in the config. Raises a script error for a state that isn't property-bag backed. A float
	 * field reads back exactly; floats inside a struct or container are printed with six decimals, as property text
	 * prints them.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Character Material Edit")
	UE_API TArray<FCharacterMaterialEditField> GetFields() const;

	/**
	 * For scripts: the committed values, typed. From Python, values.get_property_value(name) gives a float, bool,
	 * LinearColor and so on; set changed values with set_property_value and pass the bag to SetValues.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Character Material Edit")
	UE_API FInstancedPropertyBag GetValues() const;

	/** For scripts: the config's default values, typed as GetValues gives them. */
	UFUNCTION(meta = (PythonCallable), Category = "Character Material Edit")
	UE_API FInstancedPropertyBag GetDefaultValues() const;

	/**
	 * For scripts: sets the fields Values holds, typed, and commits them, with any edit still being previewed, as one
	 * undoable edit. Values may hold only the fields to set, or a whole bag from GetValues: a field whose value equals the
	 * committed one is left as it is. Returns the committed values. Raises a script error and changes nothing when a
	 * field is unknown, has another type, or is outside its ClampMin and ClampMax.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Character Material Edit")
	UE_API FInstancedPropertyBag SetValues(const FInstancedPropertyBag& Values);

	/**
	 * For scripts: sets fields from text, in the form GetFields reports, and commits them, with any edit still being
	 * previewed, as one undoable edit. Returns the fields it set as they are stored. Raises a script error and changes
	 * nothing when a field is unknown, a value doesn't parse in full as the field's type, or a number is outside the
	 * field's ClampMin and ClampMax.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "Character Material Edit")
	UE_API TArray<FCharacterMaterialEditField> SetFieldValues(const TMap<FName, FString>& Values);

	/**
	 * Snapshots the meshes' current slot MIDs; rebind after material swaps. Applies through SetTargetMaterials.
	 * InRestrictions limits what edits may write to slots that hold an applied override.
	 */
	UE_API void SetTargetMeshes(const TMap<FName, TObjectPtr<USkeletalMesh>>& InMeshesByName,
		const TArray<FCharacterMaterialSlotRestriction>& InRestrictions = {});

	/** Replaces concrete material targets (empty = detach); held weakly. Applies immediately. */
	UE_API void SetTargetMaterials(TConstArrayView<FCharacterMaterialEditTarget> InTargets);

	UE_API virtual void Shutdown() override;

	/** Applies working state through the stored config mappings onto target MIDs. No-op without both. */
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

	/** Concrete material targets, owned by the host and excluded from undo state. */
	UPROPERTY(Transient, NonTransactional)
	TArray<FCharacterMaterialEditTarget> TargetMaterials;
};

#undef UE_API
