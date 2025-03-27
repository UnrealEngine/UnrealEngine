// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Debug/DebugDrawComponent.h"
#include "DataflowDebugDrawComponent.generated.h"

UCLASS(MinimalAPI)
class UDataflowDebugDrawComponent : public UDebugDrawComponent
{
	GENERATED_BODY()

private:
	virtual FDebugRenderSceneProxy* CreateDebugSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
};


class FDataflowDebugRenderSceneProxy final : public FDebugRenderSceneProxy
{
public:

	FDataflowDebugRenderSceneProxy(const UPrimitiveComponent* InComponent);

	/** Remove all primitives stored on this proxy */
	void ClearAll();

	struct FDebugPoint
	{
		FVector Position;
		float	Size = 0;
		FLinearColor Color = FLinearColor::White;
	};

	void ReservePoints(int32 NumAdditionalPoints);
	void AddPoint(const FDebugPoint& Point);

private:
	friend class UDataflowDebugDrawComponent;
	TArray<FDebugPoint> Points;

private:
	virtual void GetDynamicMeshElementsForView(const FSceneView* View, const int32 ViewIndex, const FSceneViewFamily& ViewFamily, const uint32 VisibilityMap, FMeshElementCollector& Collector, FMaterialCache& DefaultMaterialCache, FMaterialCache& SolidMeshMaterialCache) const override;
	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;
};
