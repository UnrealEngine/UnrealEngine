// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ComponentVisualizer.h"

#include "Tools/PVBaseInteractiveTool.h"

#include "BaseBehaviors/BehaviorTargetInterfaces.h"

#include "Nodes/PVSkeletonEditSettings.h"

#include "PVSkeletonEditTool.generated.h"

class UTransformProxy;
class UCombinedTransformGizmo;

struct HPVSkeletonPointProxy : HHitProxy
{
	DECLARE_HIT_PROXY();

	HPVSkeletonPointProxy(const int32 InBranchIndex, const int32 InBranchPointIndex)
		: HHitProxy(HPP_Wireframe)
		, BranchIndex(InBranchIndex)
		, BranchPointIndex(InBranchPointIndex)
	{}

	virtual EMouseCursor::Type GetMouseCursor() override
	{
		return EMouseCursor::Crosshairs;
	}

	int32 BranchIndex = INDEX_NONE;
	int32 BranchPointIndex = INDEX_NONE;
};


struct FSkeletonPointsSelection
{
	FSkeletonPointsSelection(const FManagedArrayCollection* const InCollection);

	void SelectPoint(int32 InBranchIndex, int32 InBranchPointIndex);
	void ExtendSelection(
		const ESkeletonSelectionMode SelectionMode,
		const float ExtensionLimit,
		const TArray<FVector3f>& Offsets,
		const EPointSelectionSmoothnessMethod SmoothnessMethod = EPointSelectionSmoothnessMethod::Linear
	);
	void ApplySelectionWeights(
		const ESkeletonSelectionMode SelectionMode,
		const float ExtensionLimit,
		const EPointSelectionSmoothnessMethod SmoothnessMethod
	);
	void ClearSelection();

	bool HasSelection();

	float GetWeightBySelectedSmoothness(
		float Weight,
		const EPointSelectionSmoothnessMethod SmoothnessMethod = EPointSelectionSmoothnessMethod::Linear
	);

	int32 GetSelectedBranchIndex()
	{
		return PrimarySelectedPoint.BranchIndex;
	}

	int32 GetSelectedBranchPointIndex()
	{
		return PrimarySelectedPoint.BranchPointIndex;
	}

	struct FSelectedPoint
	{
		int32 BranchIndex = INDEX_NONE;
		int32 BranchPointIndex = INDEX_NONE;
		float Weight = 0.0f;

		int32 NeighbourIndex = INDEX_NONE;

		bool operator==(const FSelectedPoint& Other) const
		{
			return BranchIndex == Other.BranchIndex && BranchPointIndex == Other.BranchPointIndex;
		}
	};

	const FManagedArrayCollection* const Collection = nullptr;

	FSelectedPoint PrimarySelectedPoint;
	TArray<FSelectedPoint> SelectedPoints;
};

UCLASS()
class UPVSkeletonEditTool
	: public UPVBaseInteractiveTool,
	  public IClickBehaviorTarget
{
	GENERATED_BODY()

	PCG_DECLARE_SUPPORTED_NODES(UPVSkeletonEditSettings)

public:
	UPVSkeletonEditTool();

	virtual void Setup() override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;

	virtual void OnNodeSettingsUpdated() override;

	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& ClickPos) override;
	virtual void OnClicked(const FInputDeviceRay& ClickPos) override;

	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;

private:
	void OnGizmoTransformBegin(UTransformProxy* TransformProxy);
	void OnGizmoTransformChanged(UTransformProxy* TransformProxy, FTransform Transform);
	void OnGizmoTransformEnd(UTransformProxy* TransformProxy);

protected:
	UPROPERTY(Transient)
	TObjectPtr<UTransformProxy> TransformProxy = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UCombinedTransformGizmo> CombinedGizmo = nullptr;

private:
	TUniquePtr<FSkeletonPointsSelection> Selection;

	FQuat4f PreviousRotation = FQuat4f::Identity;
};
