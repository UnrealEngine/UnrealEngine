// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PVLineBatchComponent.h"

#include "Facades/PVTreeFacade.h"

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

	const FManagedArrayCollection* GetCollection() const;
	void SetCollection(const FManagedArrayCollection* const InSkeletonCollection);

	ESkeletonVisualizationModes GetVisualizationMode() const;
	void SetVisualizationMode(ESkeletonVisualizationModes InMode);
	TArray<FLinearColor> GetVisualizationColors() const;

	void SetUseMeshPreview(bool bInUseMeshPreview);
	bool IsUsingMeshPreview() const;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> PointSphereISM;

	UPROPERTY()
	TObjectPtr<UDynamicMeshComponent> EdgeCylinderMeshComp;
	
private:
	ESkeletonVisualizationModes CurrentVisualizationMode = ESkeletonVisualizationModes::None;
	bool bUseMeshPreview = false;

	const FManagedArrayCollection* SkeletonCollection;
};
