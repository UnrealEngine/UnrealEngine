// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "SceneView.h"
#include "Components/PrimitiveComponent.h"
#include "MegaPlantBoneComponent.generated.h"

struct FManagedArrayCollection;
class UMegaPlantBoneComponent;

class FMegaPlantBoneSceneProxy final : public FPrimitiveSceneProxy
{
public:
	FMegaPlantBoneSceneProxy(const UMegaPlantBoneComponent* InComponent);

	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;
	virtual void GetDynamicMeshElements(
		const TArray<const FSceneView*>& Views,
		const FSceneViewFamily& ViewFamily,
		uint32 VisibilityMap,
		FMeshElementCollector& Collector
	) const override;

	virtual SIZE_T GetTypeHash() const override;
	virtual uint32 GetMemoryFootprint(void) const override;

	virtual bool CanBeOccluded() const override;
private:
	const TObjectPtr<const UMegaPlantBoneComponent> BoneComponent;
};

USTRUCT()
struct FMegaPlantBoneInfo
{
	GENERATED_BODY()

	FVector StartPos;
	FVector EndPos;
	FLinearColor Color;
};

UCLASS(Blueprintable, BlueprintType, meta=(BlueprintSpawnableComponent), MinimalAPI)
class UMegaPlantBoneComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UMegaPlantBoneComponent();

	void InitBounds();
	void AddBone(const FVector& InStartPos, const FVector& InEndPos, const FLinearColor& InColor = FLinearColor::White);

	void Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI) const;

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

	void SetCollection(const FManagedArrayCollection* const InSkeletonCollection);
	int GetBoneCount();

protected:
	FBox BBox;
	TArray<FMegaPlantBoneInfo> Bones;
	const FManagedArrayCollection* SkeletonCollection;
};
