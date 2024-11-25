// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "InteractiveTool.h"
#include "InteractiveToolBuilder.h"
#include "InteractiveToolChange.h"
#include "ToolContextInterfaces.h" // FViewCameraState
#include "TransactionUtil.h"
#include "Mechanics/ConstructionPlaneMechanic.h"
#include "MeshOpPreviewHelpers.h"

#include "BaseTools/SingleSelectionMeshEditingTool.h"

#include "ExtractSplineTool.generated.h"

class UGenerateCrossSectionOpFactory;
class UPreviewGeometry;
class UPolygonSelectionMechanic;

namespace UE {
	namespace Geometry {
		class FGroupTopology;
	}
}

UENUM()
enum class EExtractSplineMode : uint8
{
	// Extract splines as cross sections where a specified plane intersects the target mesh
	PlaneCut = 1,

	// Extract open boundary edges on target mesh as splines
	OpenBoundary = 2,

	// Extract splines from selected polygroup loop boundaries
	PolygroupLoops = 3
};

UCLASS()
class MESHMODELINGTOOLSEXP_API UExtractSplineToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, Category = "Extract Splines")
	EExtractSplineMode ExtractionMode = EExtractSplineMode::PlaneCut;
};


/*
 * A tool to create splines from mesh cross sections or open mesh boundary edges.
 */
UCLASS()
class MESHMODELINGTOOLSEXP_API UExtractSplineTool : public USingleSelectionMeshEditingTool
{
	GENERATED_BODY()

public:

	// UInteractiveTool
	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	virtual void OnTick(float DeltaTime) override;
	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	virtual void OnPropertyModified(UObject* PropertySet, FProperty* Property) override;


private:

	UPROPERTY()
	TObjectPtr<UExtractSplineToolProperties> Settings = nullptr;

	UPROPERTY()
	TObjectPtr<UConstructionPlaneMechanic> PlaneMechanic = nullptr;

	UPROPERTY()
	TObjectPtr<UPolygonSelectionMechanic> SelectionMechanic = nullptr;

	TSharedPtr<UE::Geometry::FGroupTopology> Topology;
	UE::Geometry::FDynamicMeshAABBTree3& GetSpatial();
	TUniquePtr<UE::Geometry::FDynamicMeshAABBTree3> MeshSpatial;

	UPROPERTY()
	TObjectPtr<UMeshOpPreviewWithBackgroundCompute> Preview;

	TSharedPtr<UE::Geometry::FDynamicMesh3> OriginalMesh;
	
	UPROPERTY()
	TObjectPtr<UGenerateCrossSectionOpFactory> Factory;

	// Cutting plane
	UE::Geometry::FFrame3d CutPlaneWorld;

	UPROPERTY()
	TObjectPtr<UPreviewGeometry> CutlineGeometry;

	typedef TArray<FVector3d> FPolygonVertices;
	TArray<FPolygonVertices> CutLoops;
	TArray<FPolygonVertices> CutSpans;

	void SetupPreviews();
	void InvalidatePreviews();
	void UpdateVisibility();
	void GetCutPlane(FVector& Origin, FVector& Normal);
	void GenerateAsset();
	void RegeneratePreviewSplines();
	void GatherSplineDataFromMeshBoundaries();
	void GatherSplineDataFromPolygroupSelection();
	void SetInteractionMode();

};

UCLASS(Transient)
class MESHMODELINGTOOLSEXP_API UExtractSplineToolBuilder : public USingleSelectionMeshEditingToolBuilder
{
	GENERATED_BODY()

public:
	virtual UExtractSplineTool* CreateNewTool(const FToolBuilderState& SceneState) const override;
};