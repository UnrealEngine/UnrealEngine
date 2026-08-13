// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Elements/PCGStaticMeshSpawnerContext.h"
#include "Metadata/PCGObjectPropertyOverride.h"

#include "Engine/CollisionProfile.h"

#include "PCGStaticMeshSpawner.generated.h"

#define UE_API PCG_API

class UPCGInstanceDataPackerBase;
class UPCGMeshSelectorBase;
class UPCGSpatialData;
struct FPCGContext;
class UStaticMesh;

namespace PCGStaticMeshSpawner
{
	static constexpr FLazyName PrimitiveTablePinLabel = "PrimitiveTable";
}

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural), meta = (PrioritizeCategories = "Settings"))
class UPCGStaticMeshSpawnerSettings : public UPCGMeshSpawnerSettingsBase
{
	GENERATED_BODY()

public:
	UE_API UPCGStaticMeshSpawnerSettings(const FObjectInitializer &ObjectInitializer);

	// ~Begin UPCGSettings interface
#if WITH_EDITOR
	UE_API virtual void CreateKernels(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, const UPCGNode* InNode, TArray<UPCGComputeKernel*>& OutKernels, TArray<FPCGKernelEdge>& OutEdges) const override;
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("StaticMeshSpawner")); }
	UE_API virtual FText GetDefaultNodeTitle() const override;
	UE_API virtual void ApplyDeprecation(UPCGNode* InOutNode) override;
#endif // WITH_EDITOR

	int32 GetCullingCellSize() const;

protected:
	// ~Begin UPCGMeshSpawnerSettingsBase interface
	virtual UScriptStruct* GetMeshDescriptorWrapperStruct() const override { return FPCGStaticMeshDescriptorWrapper::StaticStruct(); }

#if WITH_EDITOR
	// @todo_pcg: Migrate to the new mesh selector struct.
	virtual bool DisplayMeshSelector() const override { return false; }
#endif // WITH_EDITOR
	// ~End UPCGMeshSpawnerSettingsBase interface

	UE_API virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	UE_API virtual FPCGElementPtr CreateElement() const override;
#if WITH_EDITOR
	UE_API virtual EPCGChangeType GetChangeTypeForProperty(const FName& InPropertyName) const override;
#endif
	// ~End UPCGSettings interface

public:
	// ~Begin UObject interface
	UE_API virtual void PostLoad() override;
#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual bool CanEditChange(const FProperty* InProperty) const override;
	// ~End UObject interface
#endif

	UFUNCTION(BlueprintCallable, Category = Settings)
	UE_API void SetMeshSelectorType(TSubclassOf<UPCGMeshSelectorBase> InMeshSelectorType);

public:
	/** Defines the method of mesh selection per input data */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, NoClear, Category = MeshSelector)
	TSubclassOf<UPCGMeshSelectorBase> MeshSelectorType;

	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Instanced, Category = MeshSelector)
	TObjectPtr<UPCGMeshSelectorBase> MeshSelectorParameters;

	/** Allows PCG to make some changes on the descriptors as situation arises (using ISM instead of HISM for nanite meshes, etc.) */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = MeshSelector)
	bool bAllowDescriptorChanges = true;

	/** Controls whether instances stemming from different data can end up in the same ISM. Performance warning if set to false. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, AdvancedDisplay, meta = (PCG_Overridable))
	bool bAllowMergeDifferentDataInSameInstancedComponents = true;

protected:
	/** Experimental: Divide instances into cells to allow renderer to cull subranges of instances early on the CPU. */
	UPROPERTY(EditAnywhere, Category = GPU, AdvancedDisplay, meta = (EditCondition = "bExecuteOnGPU", EditConditionHides))
	bool bSetupCullingCells = false;

	UPROPERTY(EditAnywhere, Category = GPU, AdvancedDisplay, meta = (EditCondition = "bExecuteOnGPU && bSetupCullingCells", EditConditionHides, ClampMin = "64", UIMin = "64", UIMax = "65536"))
	int32 CullingCellSize = 2048;

	UE_API void RefreshMeshSelector();

public:
	// Deprecated section

	UE_DEPRECATED(6.0, "StaticMeshComponentPropertyOverrides has been deprecated. Use ComponentPropertyOverrides instead.")
	UPROPERTY(BlueprintReadWrite, Category = Settings, meta = (DeprecatedProperty, DeprecationMessage = "StaticMeshComponentPropertyOverrides has been deprecated. Use ComponentPropertyOverrides instead."))
	TArray<FPCGObjectPropertyOverrideDescription> StaticMeshComponentPropertyOverrides;

	UE_DEPRECATED(6.0, "Use InstancePackerType instead.")
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use InstancePackerType instead."))
	TSubclassOf<UPCGInstanceDataPackerBase> InstanceDataPackerType;

	UE_DEPRECATED(6.0, "Use InstancePackerParameters instead.")
	UPROPERTY(Instanced, meta = (DeprecatedProperty, DeprecationMessage = "Use InstancePackerParameters instead."))
	TObjectPtr<UPCGInstanceDataPackerBase> InstanceDataPackerParameters;
};

class FPCGStaticMeshSpawnerElement : public IPCGElement
{
public:
	UE_API virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override;
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	UE_API virtual FPCGContext* CreateContext() override;
	UE_API virtual bool PrepareDataInternal(FPCGContext* Context) const override;
	UE_API virtual bool ExecuteInternal(FPCGContext* Context) const override;
	UE_API virtual void AbortInternal(FPCGContext* Context) const override;
	UE_API void SpawnStaticMeshInstances(FPCGStaticMeshSpawnerContext* Context, const FPCGMeshSpawnerContextBase::FPackedInstanceListData& InstanceListData, const FPCGMeshInstanceList& InstanceList, const FPCGPackedCustomData* InPackedCustomData) const;
	virtual bool SupportsBasePointDataInputs(FPCGContext* InContext) const { return true; }
	UE_API virtual EPCGDataOverridePhase GetDataOverridePhase() const override;
};

#undef UE_API
