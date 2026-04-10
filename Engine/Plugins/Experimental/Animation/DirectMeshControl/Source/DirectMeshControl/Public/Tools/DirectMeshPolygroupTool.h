// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BaseTools/SingleTargetWithSelectionTool.h"
#include "PreviewMesh.h"
#include "ModelingOperators.h"
#include "MeshOpPreviewHelpers.h"
#include "PropertySets/PolygroupLayersProperties.h"
#include "DynamicMesh/MeshSharingUtil.h"
#include "DirectMeshPolygroupTool.generated.h"

// predeclaration
class UDirectMeshPolygroupTool;
class FDirectMeshPolygroupOp;
class UPreviewGeometry;
namespace UE::Geometry
{
	class FDynamicMesh3;
	struct FDynamicSubmesh3;
}

/**
 *
 */
UCLASS()
class DIRECTMESHCONTROL_API UDirectMeshPolygroupToolBuilder : public USingleTargetWithSelectionToolBuilder
{
	GENERATED_BODY()
public:
	virtual USingleTargetWithSelectionTool* CreateNewTool(const FToolBuilderState & SceneState) const override;
	virtual bool RequiresInputSelection() const override { return false; }
	virtual bool CanBuildTool(const FToolBuilderState& SceneState) const override;
};

UCLASS()
class DIRECTMESHCONTROL_API UDirectMeshPolygroupToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	/** Bias for Quads that are adjacent to already-discovered Quads. Set to 0 to disable.  */
	UPROPERTY(EditAnywhere, Category = Quads, meta = (UIMin = 0, UIMax = 5, EditCondition = "bTryUsingQuads == true"))
	float QuadAdjacencyWeight = 1.0;

	/** Set to values below 1 to ignore less-likely triangle pairings */
	UPROPERTY(EditAnywhere, Category = Quads, meta = (AdvancedDisplay, UIMin = 0, UIMax = 1, EditCondition = "bTryUsingQuads == true"))
	float QuadMetricClamp = 1.0;

	/** Iteratively repeat quad-searching in uncertain areas, to try to slightly improve results */
	UPROPERTY(EditAnywhere, Category = Quads, meta = (AdvancedDisplay, UIMin = 1, UIMax = 5, EditCondition = "bTryUsingQuads == true"))
	int QuadSearchRounds = 1;

	/** If true, polygroup borders will not cross existing UV seams */
	UPROPERTY(EditAnywhere, Category = Quads, meta = (EditCondition = "bTryUsingQuads == true"))
	bool bRespectUVSeams = false;

	/** If true, polygroup borders will not cross existing hard normal seams */
	UPROPERTY(EditAnywhere, Category = Quads, meta = (EditCondition = "bTryUsingQuads == true"))
	bool bRespectHardNormals = false;

	/** Minimum number of triangles to include in a group. Any group containing fewer triangles will be merged with an adjacent group (if possible). */
	UPROPERTY(EditAnywhere, Category = Filtering, meta = (UIMin = "1", UIMax = "100", ClampMin = "1", ClampMax = "10000"))
	int32 MinGroupSize = 2;
	
	/** Display each group with a different auto-generated color */
	UPROPERTY(EditAnywhere, Category = Display)
	bool bShowGroupColors = true;

	/** If true, quads are used to defined skinned areas first */
	UPROPERTY(EditAnywhere, Category = Options)
	bool bTryUsingQuads = true;

	/** Bones to remove from the polygroup computation */
	UPROPERTY(EditAnywhere, Category = Options)
	TArray<FName> BonesToRemove;
	
	/** Name of the output layer */
	UPROPERTY(EditAnywhere, Category = Output)
	FName LayerName = "dmc-polygroup";
};




UCLASS()
class DIRECTMESHCONTROL_API UDirectMeshPolygroupOperatorFactory : public UObject, public UE::Geometry::IDynamicMeshOperatorFactory
{
	GENERATED_BODY()

public:
	// IDynamicMeshOperatorFactory API
	virtual TUniquePtr<UE::Geometry::FDynamicMeshOperator> MakeNewOperator() override;

	UPROPERTY()
	TObjectPtr<UDirectMeshPolygroupTool> DirectMeshPolygroupTool;  // back pointer
};

/**
 *
 */
UCLASS()
class DIRECTMESHCONTROL_API UDirectMeshPolygroupTool : public USingleTargetWithSelectionTool
{
	GENERATED_BODY()

public:
	UDirectMeshPolygroupTool();

	virtual void Setup() override;
	virtual void OnShutdown(EToolShutdownType ShutdownType) override;

	virtual void OnTick(float DeltaTime) override;

	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override;

	// update parameters in DirectMeshPolygroupOp based on current Settings
	void UpdateOpParameters(FDirectMeshPolygroupOp& DirectMeshPolygroupOp) const;

protected:
	
	void OnSettingsModified();

protected:
	UPROPERTY()
	TObjectPtr<UDirectMeshPolygroupToolProperties> Properties;

	UPROPERTY()
	TObjectPtr<UMeshOpPreviewWithBackgroundCompute> PreviewCompute = nullptr;

	UPROPERTY()
	TObjectPtr<UPreviewGeometry> PreviewGeometry = nullptr;

	// If a selection was provided (bUsingSelection = true), UnmodifiedAreaPreviewMesh is used to render the unmodified (non-selected) part of the input mesh,
	// as the PreviewCompute input mesh will be limited to the input selected area
	UPROPERTY()
	TObjectPtr<UPreviewMesh> UnmodifiedAreaPreviewMesh = nullptr;

protected:
	// copy of the input mesh (possibly does not need to be SharedPtr anymore now that FSharedConstDynamicMesh3 is used below, but then needs PimplPtr...)
	TSharedPtr<UE::Geometry::FDynamicMesh3, ESPMode::ThreadSafe> OriginalDynamicMesh;

	// If there is an active selection, bUsingSelection will be true and the ROI and Submesh will be initialized
	bool bUsingSelection = false;
	TSharedPtr<TSet<int32>> SelectionTriangleROI;
	TSharedPtr<UE::Geometry::FDynamicSubmesh3, ESPMode::ThreadSafe> OriginalSubmesh;

	// The mesh passed to the Compute operator to base result on, will either be OriginalDynamicMesh or the submesh from OriginalSubmesh if using a selection
	TSharedPtr<UE::Geometry::FSharedConstDynamicMesh3> ComputeOperatorSharedMesh;

	// current set of detected polygroup edges, relative to ComputeOperatorSharedMesh
	TArray<int> PolygonEdges;
	
	void UpdateVisualization();

};
