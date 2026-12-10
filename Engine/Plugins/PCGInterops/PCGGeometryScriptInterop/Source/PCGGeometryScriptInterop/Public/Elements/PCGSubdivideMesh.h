// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/PCGDynamicMeshBaseElement.h"

#include "GeometryScript/MeshSubdivideFunctions.h"

#include "PCGSubdivideMesh.generated.h"

UENUM(BlueprintType)
enum class EPCGSubdivideMeshMode : uint8
{
	Uniform UMETA(Tooltip = "Split every triangle without moving the existing surface."),
	Smooth UMETA(Tooltip = "Split every triangle and round the surface to follow the vertex normals, using PN (point-normal) triangles like Geometry Script's Apply PN Tessellation.")
};

/**
* Subdivide every triangle of dynamic meshes.
*/
UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGSubdivideMeshSettings : public UPCGDynamicMeshBaseSettings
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
	EPCGSubdivideMeshMode Mode = EPCGSubdivideMeshMode::Uniform;

	/** Number of vertices inserted along each edge. Each triangle becomes (Level + 1)^2 triangles. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0", ClampMax = "8"))
	int32 TessellationLevel = 1;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "Settings", meta = (PCG_Overridable, EditCondition = "Mode == EPCGSubdivideMeshMode::Smooth", EditConditionHides))
	FGeometryScriptPNTessellateOptions SmoothOptions;
};

class FPCGSubdivideMeshElement : public IPCGDynamicMeshBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
