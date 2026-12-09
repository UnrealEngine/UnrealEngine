// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "DataTypes/PVMeshBuilderParams.h"

#include "Implementations/PVBoneBuilder.h"
#include "Implementations/PVMeshBuilder.h"

#include "Nodes/PVBaseSettings.h"

#include "PVMeshBuilderSettings.generated.h"

class UMaterialInterface;
class UPCGPin;

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVMeshBuilderSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationMesher")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetCategoryOverride() const override;
	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::Mesh }; }
	virtual TArray<EPVRenderType> GetSupportedRenderTypes() const override
	{
		return TArray{ EPVRenderType::PointData, EPVRenderType::Mesh, EPVRenderType::Bones, EPVRenderType::FoliageAttachments,
			EPVRenderType::MeshImportedOnly, EPVRenderType::MeshGeneratedOnly, EPVRenderType::MeshBlendOnly, EPVRenderType::MeshPartsDebugColor };
	}

	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent) override;
	virtual void PostLoad() override;

	/** Renames the old MeshDetails input pin to LODs. */
	virtual void ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InInputPins,
		TArray<TObjectPtr<UPCGPin>>& InOutputPins) override;
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;
	
#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* InProperty) const override;
#endif

public:
	//~ Never fill LODs from a constructor: an empty array is what the load migration looks for.
	UPROPERTY(EditAnywhere, Category = "LODs", meta = (ShowOnlyInnerProperties, PCG_NotOverridable))
	FPVMeshBuilderLODChainParams LODSettings;

	UPROPERTY(EditAnywhere, Category = "Mesh", meta = (ShowOnlyInnerProperties, PCG_Overridable))
	FPVMeshBuilderParams MesherSettings;

	UPROPERTY(EditAnywhere, Category = "Bones", meta = (Tooltip=
		"Build the bone hierarchy and skin every LOD after meshing.\n\nTurn off when a later node builds its own."))
	bool bCreateBones = true;

	UPROPERTY(EditAnywhere, Category = "Bones", meta = (ShowOnlyInnerProperties))
	FPVBoneBuilderParams BoneParams;

	UPROPERTY()
	FString DisplacementWarnings;
};

class FPVMeshBuilderElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
