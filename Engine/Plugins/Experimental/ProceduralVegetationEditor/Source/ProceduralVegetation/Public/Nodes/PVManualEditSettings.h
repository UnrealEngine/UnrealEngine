// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Nodes/PVBaseSettings.h"

#include "PVManualEditSettings.generated.h"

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

USTRUCT()
struct FPVSkeletonSelectionParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Selection")
	EPointSelectionSmoothnessMethod SelectionFalloff = EPointSelectionSmoothnessMethod::Smooth;

	UPROPERTY(EditAnywhere, Category = "Selection")
	ESkeletonSelectionMode SkeletonSelectionMode = ESkeletonSelectionMode::SelectByNeighbours;

	UPROPERTY(EditAnywhere, Category = "Selection",
		meta = (UIMin=0, ClampMin=0, EditCondition="SkeletonSelectionMode == ESkeletonSelectionMode::SelectByNeighbours", EditConditionHides))
	int32 NumPointsSelection = 0;

	UPROPERTY(EditAnywhere, Category = "Selection",
		meta = (UIMin=0, ClampMin=0, EditCondition="SkeletonSelectionMode != ESkeletonSelectionMode::SelectByNeighbours", EditConditionHides))
	float SelectionDistance = 0.0f;
};

USTRUCT()
struct FPVBranchRemovalParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Branch Removal")
	EBranchRemovalMode BranchRemovalMode = EBranchRemovalMode::TrimBranch;
};

USTRUCT()
struct FPVManualEditParams
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Transient, Category = "Tool")
	EManualEditMode ManualEditMode = EManualEditMode::TRS;

	UPROPERTY(EditAnywhere, Category = "Selection",
		meta=(ShowOnlyInnerProperties, EditCondition="ManualEditMode == EManualEditMode::TRS", EditConditionHides))
	FPVSkeletonSelectionParams SkeletonSelectionParams;

	UPROPERTY(EditAnywhere, Category = "Selection",
		meta=(ShowOnlyInnerProperties, EditCondition="ManualEditMode == EManualEditMode::BranchRemoval", EditConditionHides))
	FPVBranchRemovalParams BranchRemovalParams;

	UPROPERTY()
	TArray<FVector3f> RelativeOffsets;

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
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::FromHex(TEXT("FCFD58FF"))); }
	virtual FText GetCategoryOverride() const override { return NSLOCTEXT("PVNodeCategories", "CategoryPostGrowthModifiersLabel", "Post Growth Modifiers"); }

	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::BoundingBoxOnly }; }
#endif

protected:
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;

	virtual FPCGElementPtr CreateElement() const override;

public:
#if WITH_EDITOR
	UFUNCTION(CallInEditor, Category = "Edits", DisplayName="Clear Transformations", meta=(ToolTip="Clear all transformations on the skeleton"))
	void ClearTranformations();

	UFUNCTION(CallInEditor, Category = "Edits", DisplayName="Clear Removals", meta=(ToolTip="Clear all branch removals from the skeleton"))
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
