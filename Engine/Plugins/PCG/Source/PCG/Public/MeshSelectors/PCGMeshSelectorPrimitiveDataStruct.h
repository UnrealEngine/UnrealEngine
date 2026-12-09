// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorStruct.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "Metadata/PCGObjectPropertyOverride.h"

#include "StructUtils/InstancedStruct.h"

#include "PCGMeshSelectorPrimitiveDataStruct.generated.h"

class UPCGBasePointData;
class UPCGData;
class UPCGMeshSpawnerSettingsBase;
struct FPCGContext;
struct FPCGMeshInstanceList;
struct FPCGMeshSpawnerContextBase;
struct FPCGPackedCustomData;

/** Spawns from a table of primitives, one row per primitive, using a per-point row index. */
USTRUCT(BlueprintType, DisplayName = "Primitive Data")
struct FPCGMeshSelectorPrimitiveDataStruct : public FPCGMeshSelectorStructBase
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

	PCG_API virtual void AddInputPins(TArray<FPCGPinProperties>& InOutPinProperties) const override;
	// ~End FPCGMeshSelectorStructBase interface

	PCG_API void PackCustomPrimitiveData(const UPCGData* InputData, int32 NumInstances, FPCGPackedCustomData& OutCustomPrimitiveData, FPCGContext* OptionalContext = nullptr) const;

	/** Base/default settings for the spawned primitive before the table's own values and overrides are applied. */
	UPROPERTY(EditAnywhere, Category = "Primitive Setup", meta = (HideStructType))
	TInstancedStruct<FPCGMeshDescriptorWrapperBase> TemplateDescriptor;

	/** Attribute on input source data that serves as a row index into the primitive table. */
	UPROPERTY(EditAnywhere, Category = "Primitive Setup")
	FName PrimitiveIndexAttribute;

	/** Attribute in primitive data that provides the mesh for the spawned primitives. */
	UPROPERTY(EditAnywhere, Category = "Primitive Setup")
	FName MeshAttribute = TEXT("Mesh");

	/** Per-material-slot list of attributes in primitive data that specify materials to override on the spawned primitives. */
	UPROPERTY(EditAnywhere, Category = "Primitive Setup")
	TArray<FName> MaterialOverrideAttributes;

	/** Array of attributes in primitive data that drive properties on the spawned primitives. */
	UPROPERTY(EditAnywhere, Category = "Primitive Setup")
	TArray<FPCGObjectPropertyOverrideDescription> PrimitiveOverrideAttributes;

	UPROPERTY(EditAnywhere, Category = "Primitive Setup")
	TArray<FPCGAttributePropertyInputSelector> CustomPrimitiveDataAttributes;
};
