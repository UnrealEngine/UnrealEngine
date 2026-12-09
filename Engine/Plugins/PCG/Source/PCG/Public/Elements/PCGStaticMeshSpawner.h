// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/PCGMeshSpawnerElementBase.h"
#include "Elements/PCGMeshSpawnerSettingsBase.h"
#include "Elements/PCGMeshSpawnerContextBase.h"
#include "Metadata/PCGObjectPropertyOverride.h"

#include "Engine/CollisionProfile.h"

#include "PCGStaticMeshSpawner.generated.h"

class AActor;
class UPCGInstanceDataPackerBase;
class UPCGMeshSelectorBase;
class UPCGSpatialData;
struct FPCGContext;
class UStaticMesh;

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural), hidecategories = (Animation), meta = (PrioritizeCategories = "Settings"))
class UPCGStaticMeshSpawnerSettings : public UPCGMeshSpawnerSettingsBase
{
	GENERATED_BODY()

public:
	// ~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("StaticMeshSpawner")); }
	PCG_API virtual FText GetDefaultNodeTitle() const override;
	PCG_API virtual void ApplyDeprecation(UPCGNode* InOutNode) override;
	PCG_API virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif // WITH_EDITOR
	// ~End UPCGSettings interface

protected:
	// ~Begin UPCGMeshSpawnerSettingsBase interface
	virtual UScriptStruct* GetMeshDescriptorWrapperStruct() const override { return FPCGStaticMeshDescriptorWrapper::StaticStruct(); }
	PCG_API virtual AActor* GetTargetActor() const override;
	PCG_API virtual void RefreshMeshSelectorState() override;
	// ~End UPCGMeshSpawnerSettingsBase interface

public:
	// ~Begin UObject interface
	PCG_API virtual void PostLoad() override;
	// ~End UObject interface

#if WITH_EDITOR
protected:
	void MigrateLegacyMeshSelector();
#endif

public:
	/** Allows PCG to make some changes on the descriptors as situation arises (using ISM instead of HISM for nanite meshes, etc.) */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = MeshSelector)
	bool bAllowDescriptorChanges = true;

	/** Actor the spawned components attach to. The execution target is used when unset. */
	UPROPERTY(BlueprintReadWrite, Category = Settings, meta = (PCG_Overridable))
	TSoftObjectPtr<AActor> TargetActor;

	// Deprecated section

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_DEPRECATED(6.0, "Use SetMeshSelector instead.")
	UFUNCTION(BlueprintCallable, Category = Settings, meta = (DeprecatedFunction, DeprecationMessage = "Use SetMeshSelector instead."))
	PCG_API void SetMeshSelectorType(TSubclassOf<UPCGMeshSelectorBase> InMeshSelectorType);

	UE_DEPRECATED(6.0, "Use MeshSelector instead.")
	UPROPERTY(BlueprintReadOnly, Category = MeshSelector, meta = (DeprecatedProperty, DeprecationMessage = "Use MeshSelector instead."))
	TSubclassOf<UPCGMeshSelectorBase> MeshSelectorType;

	UE_DEPRECATED(6.0, "Use MeshSelector instead.")
	UPROPERTY(BlueprintReadOnly, Instanced, Category = MeshSelector, meta = (DeprecatedProperty, DeprecationMessage = "Use MeshSelector instead."))
	TObjectPtr<UPCGMeshSelectorBase> MeshSelectorParameters;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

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

class UE_DEPRECATED(6.0, "Use FPCGMeshSpawnerElementBase instead.") FPCGStaticMeshSpawnerElement : public FPCGMeshSpawnerElementBase {};
