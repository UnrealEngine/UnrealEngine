// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PVLineBatchComponent.h"

#include "DynamicMesh/DynamicMeshAABBTree3.h"

#include "Facades/PVTreeFacade.h"

#include "Helpers/PVSkeletonVisualizerHelpers.h"

#include "PVSkeletonVisualizerComponent.generated.h"

struct FManagedArrayCollection;

class UInstancedStaticMeshComponent;
class UDynamicMeshComponent;

UCLASS(Blueprintable, BlueprintType, meta=(BlueprintSpawnableComponent), MinimalAPI)
class UPVSkeletonVisualizerComponent : public UPVLineBatchComponent
{
	GENERATED_BODY()

public:
	UPVSkeletonVisualizerComponent();

	const TSharedPtr<const FManagedArrayCollection>& GetCollection() const;

	/**
	 * Points the visualizer at a skeleton and rebuilds. Shared, because this component outlives the data the
	 * skeleton came from.
	 * @param InSkeletonCollection The skeleton to draw. Ignored when null.
	 */
	void SetCollection(const TSharedPtr<const FManagedArrayCollection>& InSkeletonCollection);

	void RebuildSkeleton();

	TObjectPtr<UDynamicMeshComponent> GetDynamicMeshComponent() const;
	const UE::Geometry::FDynamicMeshAABBTree3& GetDynamicMeshOctree() const;
	
	TObjectPtr<UInstancedStaticMeshComponent> GetPointMeshInstancerComponent() const;
	
	bool GetPointDataFromInstanceIndex(const int32 InstanceIndex, int32& BranchIndex, int32& BranchPointIndex);

	ESkeletonVisualizationModes GetVisualizationMode() const;
	void SetVisualizationMode(ESkeletonVisualizationModes InMode);

	void SetUseMeshPreview(bool bInUseMeshPreview);
	bool IsUsingMeshPreview() const;
	
	bool HasOctree() const;
	void SetBuildOctree(bool bInBuildOctree);

	TArray<FLinearColor> GetVisualizationColors() const;

	/** Lets a tool offset and rescale a point before it is drawn. Returning false skips the point and the rest of its branch. */
	DECLARE_DELEGATE_RetVal_ThreeParams(bool, FOnDrawPoint, const int32, FVector&, float&);
	FOnDrawPoint OnDrawPoint;
	
protected:
	UPROPERTY()
	TObjectPtr<UDynamicMeshComponent> PreviewMeshComponent;
	
	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> PointMeshInstancer;

	UE::Geometry::FDynamicMeshAABBTree3 EdgeMeshOctree;

	TUniquePtr<PV::Visualizations::FPVEdgeMeshGenerator> EdgeMeshGenerator;

private:
	TSharedPtr<const FManagedArrayCollection> SkeletonCollection;

	TArray<TPair<int32, int32>> InstanceToPointData;
	ESkeletonVisualizationModes CurrentVisualizationMode = ESkeletonVisualizationModes::None;
	bool bUseMeshPreview = false;
	bool bBuildOctree = false;
};
