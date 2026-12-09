// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/UnrealMathUtility.h"

#include "Nodes/PVBaseSettings.h"

#include "PVManualEditSettings.generated.h"

namespace PV::ManualEdit
{
	/** Lower bound a manual scale edit will leave a point's pscale at. */
	constexpr float MinEditedPointScale = 0.01f;

	/**
	 * Applies a manual pscale multiplier. A multiplier of exactly 1 returns InPointScale untouched, so points the user
	 * never scaled keep their authored value bit-for-bit. A point already at zero stays there, since no multiplier can
	 * grow it.
	 */
	inline float ApplyRelativeScale(const float InPointScale, const float InRelativeScale)
	{
		if (InRelativeScale == 1.0f || InPointScale <= 0.0f)
		{
			return InPointScale;
		}

		return FMath::Max(InPointScale * InRelativeScale, MinEditedPointScale);
	}
}

UENUM()
enum class EPointSelectionSmoothnessMethod: uint8
{
	Linear,
	Smooth,
	Sphere,
	Root,
	Sharp,
	Sine,
	Constant,
};

UENUM()
enum class ESkeletonSelectionMode: uint8
{
	SelectByTreeDistance,
	SelectByNeighbours,
	SelectByEuclideanDistance,
};

UENUM()
enum class ESkeletonSelectionGrowMode: uint8
{
	Ascendants,
	Descendants,
	Both,
};

UENUM()
enum class EBranchRemovalMode: uint8
{
	RemoveBranch,
	TrimBranch,
};

UENUM()
enum class EManualEditMode: uint8
{
	TRS,
	BranchRemoval,
};

UENUM()
enum class ETransformEditMode: uint8
{
	Translate,
	Rotate,
	Scale,
};

USTRUCT()
struct FPVSkeletonSelectionParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Selection", meta=(Tooltip="How selection weight falls off from the picked point.\n\nDetermines how strongly nearby points are co-selected. Linear / Smooth / Sphere / Root / Sharp / Sine / Constant."))
	EPointSelectionSmoothnessMethod SelectionFalloff = EPointSelectionSmoothnessMethod::Smooth;

	UPROPERTY(EditAnywhere, Category = "Selection", meta=(Tooltip="How to measure distance for selection: tree-distance, neighbours, or 3D distance.\n\nSelectByTreeDistance: walks along branch graph from the picked point. SelectByNeighbours: N hops along skeleton connections. SelectByEuclideanDistance: standard radial selection."))
	ESkeletonSelectionMode SkeletonSelectionMode = ESkeletonSelectionMode::SelectByNeighbours;

	UPROPERTY(EditAnywhere, Category = "Selection",
		meta = (EditCondition="SkeletonSelectionMode != ESkeletonSelectionMode::SelectByEuclideanDistance", EditConditionHides, Tooltip="Which way the selection grows along the skeleton hierarchy.\n\nAscendants: only toward the root, following parent branches. Descendants: only toward the tips, following child branches. Both: grows in both directions. Not used by SelectByEuclideanDistance, which is purely radial."))
	ESkeletonSelectionGrowMode SkeletonSelectionGrowMode = ESkeletonSelectionGrowMode::Both;

	UPROPERTY(EditAnywhere, Category = "Selection",
		meta = (Tooltip="Keep the selection on the picked point's own branch.\n\nBlocks the selection from crossing into the parent branch or into any child branch, so it stops at the branch's own two ends. Applies to every selection mode."))
	bool bRestrictToPrimaryBranch = false;

	UPROPERTY(EditAnywhere, Category = "Selection",
		meta = (UIMin=0, ClampMin=0, EditCondition="SkeletonSelectionMode == ESkeletonSelectionMode::SelectByNeighbours", EditConditionHides, Tooltip="Number of neighbouring points to include in the selection.\n\nWalks this many connections from the picked point. 0 = only the picked point itself. Higher = larger soft-selection."))
	int32 NumPointsSelection = 0;

	UPROPERTY(EditAnywhere, Category = "Selection",
		meta = (UIMin=0, ClampMin=0, EditCondition="SkeletonSelectionMode != ESkeletonSelectionMode::SelectByNeighbours", EditConditionHides, Tooltip="Selection radius (in skeleton or world units).\n\nFor SelectByTreeDistance: distance along the skeleton graph. For SelectByEuclideanDistance: straight-line 3D distance in cm. Higher = more points caught."))
	float SelectionDistance = 0.0f;
};

USTRUCT()
struct FPVBranchRemovalParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Branch Removal", meta=(Tooltip="Remove the entire branch or just trim at the click point.\n\nRemoveBranch: deletes the branch and all its children. TrimBranch: cuts at the picked point."))
	EBranchRemovalMode BranchRemovalMode = EBranchRemovalMode::TrimBranch;
};

USTRUCT()
struct FPVManualEditParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Transient, Category = "Tool", meta=(Tooltip="Active editing mode: TRS (transform) or Branch Removal.\n\nTRS: shows a translate/rotate/uniform-scale gizmo on the selected points. BranchRemoval: click branches to remove or trim them."))
	EManualEditMode ManualEditMode = EManualEditMode::TRS;

	UPROPERTY(EditAnywhere, Transient, Category = "Tool",
		meta=(EditCondition="ManualEditMode == EManualEditMode::TRS", EditConditionHides, Tooltip="Which transform the gizmo exposes: Translate (W), Rotate (E), Scale (R).\n\nRotate bends a point's descendants away from the root and overrides Skeleton Selection Grow Mode to Descendants to do so. SelectByEuclideanDistance is radial and ignores that override, so it can select points that rotation leaves untouched."))
	ETransformEditMode TransformEditMode = ETransformEditMode::Translate;

	UPROPERTY(EditAnywhere, Transient, Category = "Selection",
		meta=(ShowOnlyInnerProperties, EditCondition="ManualEditMode == EManualEditMode::TRS", EditConditionHides))
	FPVSkeletonSelectionParams SkeletonSelectionParams;

	UPROPERTY(EditAnywhere, Transient, Category = "Selection",
		meta=(ShowOnlyInnerProperties, EditCondition="ManualEditMode == EManualEditMode::BranchRemoval", EditConditionHides))
	FPVBranchRemovalParams BranchRemovalParams;

	// The edits themselves, unlike everything above, which is tool state the element never reads. Kept serialized so a
	// saved plant keeps the work that produced it.
	UPROPERTY()
	TArray<FVector3f> RelativeOffsets;

	UPROPERTY()
	TArray<float> RelativeScales;

	UPROPERTY()
	TArray<bool> RemovedPoints;
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVManualEditSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetCategoryOverride() const override;

	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::BoundingBoxOnly }; }
#endif

protected:
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;

	// Input accepts the skeleton family (Growth / ImportedMesh / ImportedMeshLOD); output type mirrors the input.
	virtual bool HasDynamicPins() const override { return true; }

	virtual FPCGElementPtr CreateElement() const override;

public:
#if WITH_EDITOR
	UFUNCTION(CallInEditor, Category = "Edits", DisplayName="Clear Transformations", meta=(Tooltip="Reset all manual transforms.\n\nRemoves every manual translate/rotate/scale edit, restoring the skeleton to its source state. Does not affect branch removals."))
	void ClearTranformations();

	UFUNCTION(CallInEditor, Category = "Edits", DisplayName="Clear Removals", meta=(Tooltip="Restore all removed branches.\n\nUndoes every branch removal, restoring all branches to the source state. Does not affect transforms."))
	void ClearRemovals();
#endif // WITH_EDITOR

	UPROPERTY(EditAnywhere, Category = "Manual Edit", meta = (ShowOnlyInnerProperties))
	FPVManualEditParams ManualEditSettings;
};

class FPVManualEditElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
