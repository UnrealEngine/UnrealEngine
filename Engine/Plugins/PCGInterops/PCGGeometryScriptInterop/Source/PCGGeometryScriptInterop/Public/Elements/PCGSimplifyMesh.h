// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/PCGDynamicMeshBaseElement.h"

#include "GeometryScript/GeometryScriptTypes.h"
#include "GeometryScript/MeshSimplifyFunctions.h"

#include "PCGSimplifyMesh.generated.h"

UENUM(BlueprintType)
enum class EPCGSimplifyMeshMode : uint8
{
	TriangleCount UMETA(Tooltip = "Collapse edges until the mesh has at most a number of triangles."),
	TrianglePercentage UMETA(Tooltip = "Collapse edges until the mesh has at most a percentage of its triangles."),
	VertexCount UMETA(Tooltip = "Collapse edges until the mesh has at most a number of vertices."),
	Tolerance UMETA(Tooltip = "Collapse edges as long as the surface stays within a distance of the original."),
	EdgeLength UMETA(Tooltip = "Collapse edges shorter than a length."),
	ClusterEdgeLength UMETA(Tooltip = "Merge vertices into clusters about a length apart. Much faster than the error-based targets, but less faithful to the original shape."),
	Planar UMETA(Tooltip = "Remove the extra triangles of flat areas, without changing the shape."),
	PolyGroupTopology UMETA(DisplayName = "PolyGroup Topology", Tooltip = "Reduce each PolyGroup to the fewest triangles that cover its boundary.")
};

/**
* Reduce the number of triangles of dynamic meshes.
*/
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGSimplifyMeshSettings : public UPCGDynamicMeshBaseSettings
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
	EPCGSimplifyMeshMode Mode = EPCGSimplifyMeshMode::TrianglePercentage;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, ClampMin = "1", EditCondition = "Mode == EPCGSimplifyMeshMode::TriangleCount", EditConditionHides))
	int32 TriangleCount = 1000;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0", ClampMax = "100", Units = "Percent", EditCondition = "Mode == EPCGSimplifyMeshMode::TrianglePercentage", EditConditionHides))
	double TrianglePercentage = 50.0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, ClampMin = "3", EditCondition = "Mode == EPCGSimplifyMeshMode::VertexCount", EditConditionHides))
	int32 VertexCount = 500;

	/** Largest distance, in mesh units, between the simplified surface and the original one. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0", EditCondition = "Mode == EPCGSimplifyMeshMode::Tolerance", EditConditionHides))
	float Tolerance = 1.0f;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0", EditCondition = "Mode == EPCGSimplifyMeshMode::EdgeLength || Mode == EPCGSimplifyMeshMode::ClusterEdgeLength", EditConditionHides))
	double EdgeLength = 10.0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "Mode != EPCGSimplifyMeshMode::Planar && Mode != EPCGSimplifyMeshMode::PolyGroupTopology && Mode != EPCGSimplifyMeshMode::ClusterEdgeLength", EditConditionHides))
	FGeometryScriptSimplifyMeshOptions SimplifyOptions;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "Mode == EPCGSimplifyMeshMode::ClusterEdgeLength", EditConditionHides))
	FGeometryScriptClusterSimplifyMeshOptions ClusterOptions;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "Mode == EPCGSimplifyMeshMode::Planar", EditConditionHides))
	FGeometryScriptPlanarSimplifyOptions PlanarOptions;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "Mode == EPCGSimplifyMeshMode::PolyGroupTopology", EditConditionHides))
	FGeometryScriptPolygroupSimplifyOptions PolyGroupOptions;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "Mode == EPCGSimplifyMeshMode::PolyGroupTopology", EditConditionHides))
	FGeometryScriptGroupLayer GroupLayer;
};

class FPCGSimplifyMeshElement : public IPCGDynamicMeshBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
