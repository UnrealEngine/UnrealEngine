// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGSettings.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorStruct.h"
#include "Metadata/PCGObjectPropertyOverride.h"

#include "StructUtils/InstancedStruct.h"

#include "PCGMeshSpawnerSettingsBase.generated.h"

class AActor;
class UPCGInstanceDataPackerBase;

/** Shared base for mesh spawner settings. */
UCLASS(MinimalAPI, Abstract, BlueprintType, ClassGroup = (Procedural))
class UPCGMeshSpawnerSettingsBase : public UPCGSettings
{
	GENERATED_BODY()

public:
	// ~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual bool DisplayExecuteOnGPUSetting() const override { return true; }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spawner; }
#endif // WITH_EDITOR
	virtual bool UseSeed() const override { return true; }
	virtual EPCGNodeCapabilities GetNodeCapabilities() const override { return EPCGNodeCapabilities::GeneratesArtifacts | EPCGNodeCapabilities::AccessesActors; }

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override { return Super::DefaultPointOutputPinProperties(); }
	// ~End UPCGSettings interface

public:
	/** Replaces the mesh selector with a default-constructed TSelector and returns it for further configuration. */
	template <typename TSelector>
	TSelector& SetMeshSelector()
	{
		MeshSelector.InitializeAs<TSelector>();
		RefreshMeshSelectorState();

		return MeshSelector.GetMutable<TSelector>();
	}

	/** The current mesh selector, or nullptr when none is set. */
	PCG_API const FPCGMeshSelectorStructBase* GetMeshSelector() const;

protected:
	/** The descriptor wrapper this spawner turns into components. */
	virtual UScriptStruct* GetMeshDescriptorWrapperStruct() const PURE_VIRTUAL(UPCGMeshSpawnerSettingsBase::GetMeshDescriptorWrapperStruct, return nullptr;);

#if WITH_EDITOR
	// @todo_pcg: Remove DisplayMeshSelector when all spawners have been migrated to the struct selectors.
	/** Override to false in spawners that still select meshes some other way, so the unused selector stays out of their details panel. */
	UFUNCTION()
	virtual bool DisplayMeshSelector() const { return true; }
#endif // WITH_EDITOR

	PCG_API void PostLoadMeshSelector();
	PCG_API void RefreshMeshSelectorState();

	/** Recreates InstancePackerParameters to match InstancePackerType, discarding any previous instance. */
	PCG_API void RefreshInstancePacker();

public:
	UFUNCTION(BlueprintCallable, Category = Settings)
	PCG_API void SetInstancePackerType(TSubclassOf<UPCGInstanceDataPackerBase> InInstancePackerType);

	/** Defines the method of mesh selection per input data. */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, NoClear, Category = MeshSelector, meta = (EditCondition = "DisplayMeshSelector()", EditConditionHides, HideEditConditionToggle, ExcludeBaseStruct, NoResetToDefault))
	TInstancedStruct<FPCGMeshSelectorStructBase> MeshSelector;

	// @todo_pcg: Migrate instance packer to a struct instead of UObject.
	/**
	 * Defines the method of custom data packing for the spawned instances. Note, Rotators are treated as 3 floats, while Quaternions are
	 * treated as 4 floats. You can see an attribute's type in the 'Attribute List View' window, and use an 'Attribute Cast' node to cast to the desired type.
	 */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = InstanceDataPacker)
	TSubclassOf<UPCGInstanceDataPackerBase> InstancePackerType;

	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Instanced, Category = InstanceDataPacker)
	TObjectPtr<UPCGInstanceDataPackerBase> InstancePackerParameters = nullptr;

	/**
	 * Map an attribute directly to a component descriptor property, the value of which will be overriden when generated.
	 * Note: Currently only enabled using SelectByAttribute mesh selection.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TArray<FPCGObjectPropertyOverrideDescription> ComponentPropertyOverrides;

	/** Attribute name to store mesh SoftObjectPaths inside if the output pin is connected. Note: Will overwrite existing data if the attribute name already exists. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	FName OutAttributeName = NAME_None;

	/** Sets the BoundsMin and BoundsMax attributes of each point to reflect the mesh spawned at its location. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	bool bApplyMeshBoundsToPoints = true;

	UPROPERTY(BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable))
	TSoftObjectPtr<AActor> TargetActor;

	/** Specify a list of functions to be called on the target actor after instances are spawned. Functions need to be parameter-less and with "CallInEditor" flag enabled. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TArray<FName> PostProcessFunctionNames;

	/** Meshes/Materials will be synchronously loaded before spawning instead of asynchronously. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Debug")
	bool bSynchronousLoad = false;

	/** Opt-in option to silence errors when the property override attributes are not found. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, AdvancedDisplay)
	bool bSilenceOverrideAttributeNotFoundErrors = false;

	/** Adds a warning to the node on repeated spawning with identical conditions (ie. same mesh descriptor at same spawn location, etc). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, AdvancedDisplay)
	bool bWarnOnIdenticalSpawn = true;
};
