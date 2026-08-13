// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorStruct.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "StructUtils/InstancedStruct.h"

#include "PCGMeshSelectorByAttributeStruct.generated.h"

class UPCGBasePointData;
class UPCGMeshSpawnerSettingsBase;
struct FPCGMeshInstanceList;
struct FPCGMeshSpawnerContextBase;

/** Spawns the mesh named by a per-point attribute, one instance list per distinct descriptor. */
USTRUCT(BlueprintType, DisplayName = "By Attribute")
struct FPCGMeshSelectorByAttributeStruct : public FPCGMeshSelectorStructBase
{
	GENERATED_BODY()

	// ~Begin FPCGMeshSelectorStructBase interface
	PCG_API virtual bool SelectMeshInstances(
		FPCGMeshSpawnerContextBase& Context,
		const UPCGMeshSpawnerSettingsBase* Settings,
		const UPCGBasePointData* InPointData,
		TArray<FPCGMeshInstanceList>& OutMeshInstances,
		UPCGBasePointData* OutPointData) const override;

	PCG_API virtual void PostLoadFixup(UObject* Owner) override;

	PCG_API virtual void SetDescriptorTypes(const UScriptStruct* InWrapperStruct) override;
	// ~End FPCGMeshSelectorStructBase interface

	/** Attribute holding the mesh to spawn at each point. Must be a String or SoftObjectPath attribute. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (PCG_DiscardPropertySelection, PCG_DiscardExtraSelection))
	FPCGAttributePropertyInputSelector MeshAttribute;

	/** Descriptor every spawned instance starts from. */
	UPROPERTY(EditAnywhere, Category = MeshSelector, meta = (HideStructType))
	TInstancedStruct<FPCGMeshDescriptorWrapperBase> TemplateDescriptor;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (InlineEditConditionToggle))
	bool bUseAttributeMaterialOverrides = false;

	/** Attributes holding per-point material overrides, in slot order. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, DisplayName = "By Attribute Material Overrides", Category = MeshSelector, meta = (EditCondition = "bUseAttributeMaterialOverrides"))
	TArray<FName> MaterialOverrideAttributes;

	/**
	 * Per-point attribute giving the animation sequence index for each instance. Indices wrap into the provider's
	 * sequence range via a modulo, so values beyond the sequence count are valid.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = MeshSelector, meta = (PCG_DiscardPropertySelection, PCG_DiscardExtraSelection))
	FPCGAttributePropertyInputSelector SequenceIndexAttribute = FPCGAttributePropertySelector::CreateAttributeSelector<FPCGAttributePropertyInputSelector>(TEXT("SequenceIndex"));
};
