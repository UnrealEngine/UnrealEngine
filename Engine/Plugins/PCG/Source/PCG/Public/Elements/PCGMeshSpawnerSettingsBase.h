// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGSettings.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorStruct.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGObjectPropertyOverride.h"

#include "StructUtils/InstancedStruct.h"

#include "PCGMeshSpawnerSettingsBase.generated.h"

class AActor;
struct FAssetData;
class UPCGInstanceDataPackerBase;
class UPCGNode;
struct FPCGGPUCompilationContext;

namespace PCGMeshSpawner
{
	static constexpr FLazyName PrimitiveTablePinLabel = "PrimitiveTable";
}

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
	PCG_API virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& InPropertyChangedEvent) const override;
	PCG_API virtual void CreateKernels(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, const UPCGNode* InNode, TArray<UPCGComputeKernel*>& OutKernels, TArray<FPCGKernelEdge>& OutEdges) const override;
#endif // WITH_EDITOR
	virtual bool UseSeed() const override { return true; }
	virtual EPCGNodeCapabilities GetNodeCapabilities() const override { return EPCGNodeCapabilities::GeneratesArtifacts | EPCGNodeCapabilities::AccessesActors; }

protected:
	PCG_API virtual FPCGElementPtr CreateElement() const override;
	PCG_API virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override { return Super::DefaultPointOutputPinProperties(); }
	// ~End UPCGSettings interface

public:
	// ~Begin UObject interface
	PCG_API virtual void PostInitProperties() override;
#if WITH_EDITOR
	PCG_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	PCG_API virtual bool CanEditChange(const FProperty* InProperty) const override;
#endif // WITH_EDITOR
	// ~End UObject interface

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

#if WITH_EDITOR
	/** Asset classes the mesh selectors may pick from for this spawner. Filters their mesh asset pickers. */
	UFUNCTION()
	PCG_API TArray<UClass*> GetAllowedMeshClasses() const;

	/** Hides from the mesh asset pickers the meshes the descriptor of this spawner cannot spawn. */
	UFUNCTION()
	PCG_API bool ShouldFilterMeshAsset(const FAssetData& InAssetData) const;
#endif // WITH_EDITOR

	/** Culling cell edge length in cm, or 0 when instances are not divided into cells. */
	PCG_API int32 GetCullingCellSize() const;

	/** The descriptor wrapper this spawner turns into components. */
	virtual UScriptStruct* GetMeshDescriptorWrapperStruct() const PURE_VIRTUAL(UPCGMeshSpawnerSettingsBase::GetMeshDescriptorWrapperStruct, return nullptr;);

	/** Actor set on the settings for the spawned components to attach to, or nullptr to use the execution target. Only the spawners that create components on an actor have one. */
	virtual AActor* GetTargetActor() const { return nullptr; }

protected:
	PCG_API void PostLoadMeshSelector();
	PCG_API virtual void RefreshMeshSelectorState();

#if WITH_EDITOR
	/** Whether the spawner kernel should produce points on its default output pin. */
	PCG_API bool ShouldProduceOutputPoints(FPCGGPUCompilationContext& InCompilationContext, const UPCGNode* InNode) const;
#endif // WITH_EDITOR

	/** Recreates InstancePackerParameters to match InstancePackerType, discarding any previous instance. */
	PCG_API void RefreshInstancePacker();

public:
	UFUNCTION(BlueprintCallable, Category = Settings)
	PCG_API void SetInstancePackerType(TSubclassOf<UPCGInstanceDataPackerBase> InInstancePackerType);

	/** Defines the method of mesh selection per input data. */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, NoClear, Category = MeshSelector, meta = (ExcludeBaseStruct, NoResetToDefault))
	TInstancedStruct<FPCGMeshSelectorStructBase> MeshSelector;

	/** Per-point attribute giving the animation sequence index for each instance. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Animation, meta = (PCG_Overridable, PCG_DiscardPropertySelection, PCG_DiscardExtraSelection))
	FPCGAttributePropertyInputSelector SequenceIndexAttribute = FPCGAttributePropertySelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>("SequenceIndex");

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

	/** Specify a list of functions to be called on the target actor after instances are spawned. Functions need to be parameter-less and with "CallInEditor" flag enabled. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	TArray<FName> PostProcessFunctionNames;

	/** Meshes/Materials will be synchronously loaded before spawning instead of asynchronously. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings|Debug")
	bool bSynchronousLoad = false;

	/** Opt-in option to silence errors when the property override attributes are not found. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, AdvancedDisplay)
	bool bSilenceOverrideAttributeNotFoundErrors = false;

	/** Allows different inputs to share instanced mesh components. Disabling this can increase component count and preserve per-input reuse. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, AdvancedDisplay, meta = (PCG_Overridable))
	bool bAllowMergeDifferentDataInSameInstancedComponents = true;

	/** Adds a warning to the node on repeated spawning with identical conditions (ie. same mesh descriptor at same spawn location, etc). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, AdvancedDisplay)
	bool bWarnOnIdenticalSpawn = true;

protected:
	/** Experimental: Divide instances into cells to allow renderer to cull subranges of instances early on the CPU. */
	UPROPERTY(EditAnywhere, Category = GPU, AdvancedDisplay, meta = (EditCondition = "bExecuteOnGPU", EditConditionHides))
	bool bSetupCullingCells = false;

	UPROPERTY(EditAnywhere, Category = GPU, AdvancedDisplay, meta = (EditCondition = "bExecuteOnGPU && bSetupCullingCells", EditConditionHides, ClampMin = "64", UIMin = "64", UIMax = "65536"))
	int32 CullingCellSize = 2048;

private:
#if WITH_EDITOR
	/** A default descriptor of this spawner, to answer the mesh asset pickers, which ask about every asset they list. */
	const FPCGMeshDescriptorWrapperBase* GetDefaultMeshDescriptorWrapper() const;
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
	mutable TInstancedStruct<FPCGMeshDescriptorWrapperBase> DefaultMeshDescriptorWrapper;
#endif // WITH_EDITORONLY_DATA
};
