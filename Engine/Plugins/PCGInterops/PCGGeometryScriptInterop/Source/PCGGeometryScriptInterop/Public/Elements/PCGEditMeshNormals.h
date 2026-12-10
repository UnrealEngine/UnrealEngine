// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/PCGDynamicMeshBaseElement.h"
#include "Helpers/PCGDynamicMeshSelection.h"

#include "GeometryScript/MeshNormalsFunctions.h"

#include "PCGEditMeshNormals.generated.h"

UENUM(BlueprintType)
enum class EPCGEditMeshNormalsOperation : uint8
{
	Recompute UMETA(Tooltip = "Recompute the normals of the selected triangles, keeping the existing hard edges."),
	SplitByAngle UMETA(Tooltip = "Rebuild the normals of the whole mesh, with hard edges where faces meet at a sharp angle or along PolyGroup boundaries."),
	Smooth UMETA(Tooltip = "Rebuild the normals of the whole mesh with no hard edges."),
	Facet UMETA(Tooltip = "Rebuild the normals of the whole mesh with a hard edge at every edge."),
	HardenSelectedEdges UMETA(Tooltip = "Add hard edges along the selected edges."),
	SoftenSelectedEdges UMETA(Tooltip = "Remove hard edges along the selected edges."),
	Flip UMETA(Tooltip = "Reverse the orientation and normals of the selected triangles.")
};

/**
* Edit the normals of dynamic meshes.
*/
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGEditMeshNormalsSettings : public UPCGDynamicMeshBaseSettings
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
	EPCGEditMeshNormalsOperation Operation = EPCGEditMeshNormalsOperation::SplitByAngle;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "Operation == EPCGEditMeshNormalsOperation::SplitByAngle", EditConditionHides))
	FGeometryScriptSplitNormalsOptions SplitOptions;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "Operation != EPCGEditMeshNormalsOperation::Facet && Operation != EPCGEditMeshNormalsOperation::Flip", EditConditionHides))
	FGeometryScriptCalculateNormalsOptions CalculateOptions;

	/** Tangents depend on the normals, so recompute them when the mesh will be rendered with them. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable))
	bool bComputeTangents = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "bComputeTangents", EditConditionHides))
	FGeometryScriptTangentsOptions TangentsOptions;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "Operation == EPCGEditMeshNormalsOperation::Recompute || Operation == EPCGEditMeshNormalsOperation::HardenSelectedEdges || Operation == EPCGEditMeshNormalsOperation::SoftenSelectedEdges || Operation == EPCGEditMeshNormalsOperation::Flip", EditConditionHides))
	FPCGDynamicMeshSelection Selection;
};

class FPCGEditMeshNormalsElement : public IPCGDynamicMeshBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
