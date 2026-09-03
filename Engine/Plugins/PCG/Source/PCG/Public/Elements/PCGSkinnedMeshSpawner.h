// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGObjectPropertyOverride.h"
#include "Engine/CollisionProfile.h"

#include "Containers/ArrayView.h"

#include "PCGSkinnedMeshSpawner.generated.h"

#define UE_API PCG_API

class UPCGBasePointData;
class UPCGSkinnedMeshInstanceDataPackerBase;
class UPCGSkinnedMeshSelector;
class UPCGSpatialData;
struct FPCGContext;
struct FPCGMeshInstanceList;
struct FPCGPackedCustomData;
struct FPCGSkinnedMeshInstanceList;
struct FPCGSkinnedMeshPackedCustomData;
struct FPCGSkinnedMeshSpawnerContext;

class UAnimBank;

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural), meta = (PrioritizeCategories = "Settings"))
class UPCGSkinnedMeshSpawnerSettings : public UPCGMeshSpawnerSettingsBase
{
	GENERATED_BODY()

public:
	UE_API UPCGSkinnedMeshSpawnerSettings(const FObjectInitializer& ObjectInitializer);

	// ~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual void CreateKernels(FPCGGPUCompilationContext& InOutContext, UObject* InObjectOuter, const UPCGNode* InNode, TArray<UPCGComputeKernel*>& OutKernels, TArray<FPCGKernelEdge>& OutEdges) const override;
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("SkinnedMeshSpawner")); }
	UE_API virtual FText GetDefaultNodeTitle() const override;
	UE_API virtual void ApplyDeprecation(UPCGNode* InOutNode) override;
	UE_API virtual EPCGChangeType GetChangeTypeForProperty(FPropertyChangedEvent& InPropertyChangedEvent) const override;
#endif

protected:
	UE_API virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	UE_API virtual FPCGElementPtr CreateElement() const override;
	// ~End UPCGSettings interface

	// ~Begin UPCGMeshSpawnerSettingsBase interface
	virtual UScriptStruct* GetMeshDescriptorWrapperStruct() const override { return FPCGSkinnedMeshDescriptorWrapper::StaticStruct(); }
	// ~End UPCGMeshSpawnerSettingsBase interface

public:
	// ~Begin UObject interface
	UE_API virtual void PostLoad() override;
#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual bool CanEditChange(const FProperty* InProperty) const override;
	// ~End UObject interface
#endif

protected:
#if WITH_EDITOR
	void MigrateLegacyInstancePacker();
	void MigrateLegacyMeshSelector();
#endif // WITH_EDITOR

public:
	/** Per-point attribute giving the animation sequence index for each instance. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable, PCG_DiscardPropertySelection, PCG_DiscardExtraSelection))
	FPCGAttributePropertyInputSelector SequenceIndexAttribute = FPCGAttributePropertySelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>(TEXT("SequenceIndex"));

	// Deprecated section

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(6.0, "Use MeshSelector instead.")
	UPROPERTY(BlueprintReadOnly, Instanced, Category = MeshSelector, meta = (DeprecatedProperty, DeprecationMessage = "Use MeshSelector instead."))
	TObjectPtr<UPCGSkinnedMeshSelector> MeshSelectorParameters;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	UE_DEPRECATED(6.0, "SkinnedMeshComponentPropertyOverrides has been deprecated. Use ComponentPropertyOverrides instead.")
	UPROPERTY(BlueprintReadWrite, Category = Settings, meta = (DeprecatedProperty, DeprecationMessage = "SkinnedMeshComponentPropertyOverrides has been deprecated. Use ComponentPropertyOverrides instead."))
	TArray<FPCGObjectPropertyOverrideDescription> SkinnedMeshComponentPropertyOverrides;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(6.0, "Use InstancePackerType instead.")
	UPROPERTY(meta = (DeprecatedProperty, DeprecationMessage = "Use InstancePackerType instead."))
	TSubclassOf<UPCGSkinnedMeshInstanceDataPackerBase> InstanceDataPackerType;

	UE_DEPRECATED(6.0, "Use InstancePackerParameters instead.")
	UPROPERTY(Instanced, meta = (DeprecatedProperty, DeprecationMessage = "Use InstancePackerParameters instead."))
	TObjectPtr<UPCGSkinnedMeshInstanceDataPackerBase> InstanceDataPackerParameters;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
};

class FPCGSkinnedMeshSpawnerElement : public IPCGElement
{
public:
	UE_API virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override;
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }

protected:
	UE_API virtual FPCGContext* CreateContext() override;
	UE_API virtual bool PrepareDataInternal(FPCGContext* Context) const override;
	UE_API virtual bool ExecuteInternal(FPCGContext* Context) const override;
	UE_API virtual void AbortInternal(FPCGContext* Context) const override;
	virtual bool SupportsBasePointDataInputs(FPCGContext* InContext) const override { return true; }

	UE_API void ExtractAnimationSequenceIndices(
		FPCGContext* InContext,
		const FPCGAttributePropertyInputSelector& InSequenceIndexAttribute,
		const UPCGBasePointData* InPointData,
		TArrayView<FPCGMeshInstanceList> InOutMeshInstances) const;

	UE_API void SpawnSkinnedMeshInstances(
		FPCGSkinnedMeshSpawnerContext* Context,
		const FPCGMeshInstanceList& InstanceList,
		AActor* TargetActor,
		const FPCGPackedCustomData* InPackedCustomData) const;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	/** Converts to the shared types and forwards to the FPCGMeshInstanceList form. */
	UE_DEPRECATED(6.0, "Call SpawnSkinnedMeshInstances with FPCGMeshInstanceList and FPCGPackedCustomData")
	UE_API void SpawnSkinnedMeshInstances(
		FPCGSkinnedMeshSpawnerContext* Context,
		const FPCGSkinnedMeshInstanceList& InstanceList,
		AActor* TargetActor,
		const FPCGSkinnedMeshPackedCustomData* InPackedCustomData) const;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
};

#undef UE_API
