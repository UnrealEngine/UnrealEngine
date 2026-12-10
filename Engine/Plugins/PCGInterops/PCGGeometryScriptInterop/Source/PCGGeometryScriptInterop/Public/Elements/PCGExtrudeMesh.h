// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/PCGDynamicMeshBaseElement.h"
#include "Helpers/PCGDynamicMeshSelection.h"

#include "GeometryScript/MeshModelingFunctions.h"

#include "PCGExtrudeMesh.generated.h"

UENUM(BlueprintType)
enum class EPCGExtrudeMeshMode : uint8
{
	Linear UMETA(Tooltip = "Move the selected faces along a single direction, either fixed or the average normal of the selection."),
	Offset UMETA(Tooltip = "Move each vertex of the selected faces along its own normal direction.")
};

/**
* Extrude the selected faces of dynamic meshes.
*/
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGExtrudeMeshSettings : public UPCGDynamicMeshBaseSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override;
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGChangeType GetChangeTypeForProperty(const FName& InPropertyName) const override;
#endif
	virtual FString GetAdditionalTitleInformation() const override;

protected:
	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable))
	EPCGExtrudeMeshMode Mode = EPCGExtrudeMeshMode::Linear;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "Mode == EPCGExtrudeMeshMode::Linear", EditConditionHides))
	FGeometryScriptMeshLinearExtrudeOptions LinearOptions;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "Mode == EPCGExtrudeMeshMode::Offset", EditConditionHides))
	FGeometryScriptMeshOffsetFacesOptions OffsetOptions;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable))
	FPCGDynamicMeshSelection Selection;
};

class FPCGExtrudeMeshElement : public IPCGDynamicMeshBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
