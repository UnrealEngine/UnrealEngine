// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Elements/PCGMeshSpawnerElementBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGObjectPropertyOverride.h"
#include "Engine/CollisionProfile.h"

#include "Containers/ArrayView.h"

#include "PCGSkinnedMeshSpawner.generated.h"

class AActor;
class UPCGBasePointData;
class UPCGSkinnedMeshInstanceDataPackerBase;
class UPCGSkinnedMeshSelector;
class UPCGSpatialData;
struct FPCGContext;
struct FPCGMeshInstanceList;
struct FPCGPackedCustomData;
struct FPCGSkinnedMeshInstanceList;
struct FPCGSkinnedMeshPackedCustomData;

class UAnimBank;

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural), meta = (PrioritizeCategories = "Settings"))
class UPCGSkinnedMeshSpawnerSettings : public UPCGMeshSpawnerSettingsBase
{
	GENERATED_BODY()

public:
	// ~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("SkinnedMeshSpawner")); }
	PCG_API virtual FText GetDefaultNodeTitle() const override;
	PCG_API virtual void ApplyDeprecation(UPCGNode* InOutNode) override;
#endif
	// ~End UPCGSettings interface

protected:
	// ~Begin UPCGMeshSpawnerSettingsBase interface
	virtual UScriptStruct* GetMeshDescriptorWrapperStruct() const override { return FPCGSkinnedMeshDescriptorWrapper::StaticStruct(); }
	PCG_API virtual AActor* GetTargetActor() const override;
	// ~End UPCGMeshSpawnerSettingsBase interface

public:
	// ~Begin UObject interface
	PCG_API virtual void PostLoad() override;
	// ~End UObject interface

protected:
#if WITH_EDITOR
	void MigrateLegacyInstancePacker();
	void MigrateLegacyMeshSelector();
#endif // WITH_EDITOR

public:
	/** Actor the spawned components attach to. The execution target is used when unset. */
	UPROPERTY(BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable))
	TSoftObjectPtr<AActor> TargetActor;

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

class UE_DEPRECATED(6.0, "Use FPCGMeshSpawnerElementBase instead.") FPCGSkinnedMeshSpawnerElement : public FPCGMeshSpawnerElementBase
{
protected:
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	/** Converts to the shared types and forwards to the per-input spawning form. */
	UE_DEPRECATED(6.0, "Use SpawnMeshInstances instead.")
	PCG_API void SpawnSkinnedMeshInstances(
		FPCGMeshSpawnerContextBase* Context,
		const FPCGSkinnedMeshInstanceList& InstanceList,
		AActor* TargetActor,
		const FPCGSkinnedMeshPackedCustomData* InPackedCustomData) const;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
};
