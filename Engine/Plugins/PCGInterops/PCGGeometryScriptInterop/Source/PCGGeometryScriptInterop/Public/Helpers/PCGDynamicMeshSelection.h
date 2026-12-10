// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "Math/Box.h"
#include "Math/Vector.h"

#include "PCGDynamicMeshSelection.generated.h"

class UDynamicMesh;

UENUM(BlueprintType)
enum class EPCGDynamicMeshSelectionMode : uint8
{
	All UMETA(Tooltip = "Every triangle of the mesh."),
	PolyGroupIDs UMETA(DisplayName = "PolyGroup IDs", Tooltip = "Triangles in any of the listed PolyGroups of the default PolyGroup layer."),
	MaterialIDs UMETA(DisplayName = "Material IDs", Tooltip = "Triangles using any of the listed material IDs."),
	NormalDirection UMETA(Tooltip = "Triangles whose normal is within an angle of a direction."),
	Box UMETA(Tooltip = "Triangles with all their vertices inside a box."),
	SharpEdges UMETA(Tooltip = "Edges where the normals of the two adjacent triangles differ by at least an angle.")
};

/** Picks the part of a dynamic mesh that a modeling node operates on. Positions and directions are in the space of the mesh. */
USTRUCT(BlueprintType)
struct FPCGDynamicMeshSelection
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	EPCGDynamicMeshSelectionMode Mode = EPCGDynamicMeshSelectionMode::All;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (DisplayName = "PolyGroup IDs", EditCondition = "Mode == EPCGDynamicMeshSelectionMode::PolyGroupIDs", EditConditionHides))
	TArray<int32> PolyGroupIDs;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (DisplayName = "Material IDs", EditCondition = "Mode == EPCGDynamicMeshSelectionMode::MaterialIDs", EditConditionHides))
	TArray<int32> MaterialIDs;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (EditCondition = "Mode == EPCGDynamicMeshSelectionMode::NormalDirection", EditConditionHides))
	FVector Normal = FVector::UpVector;

	/** Largest angle, in degrees, between a triangle normal and Normal for the triangle to be selected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ClampMin = "0", ClampMax = "180", EditCondition = "Mode == EPCGDynamicMeshSelectionMode::NormalDirection", EditConditionHides))
	double MaxAngle = 5.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (EditCondition = "Mode == EPCGDynamicMeshSelectionMode::Box", EditConditionHides))
	FBox Box = FBox(FVector(-50.0), FVector(50.0));

	/** Smallest angle, in degrees, between the normals of the two triangles adjacent to an edge for the edge to be selected. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (ClampMin = "0", ClampMax = "180", EditCondition = "Mode == EPCGDynamicMeshSelectionMode::SharpEdges", EditConditionHides))
	double SharpEdgeAngle = 20.0;

	/** Select the triangles that the other settings leave out. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (EditCondition = "Mode != EPCGDynamicMeshSelectionMode::All && Mode != EPCGDynamicMeshSelectionMode::SharpEdges", EditConditionHides))
	bool bInvert = false;

	/** Fills OutSelection with the triangles of Mesh picked by these settings, or with edges in Sharp Edges mode. Returns true if anything is selected. */
	PCGGEOMETRYSCRIPTINTEROP_API bool Select(UDynamicMesh* Mesh, FGeometryScriptMeshSelection& OutSelection) const;
};
