// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVBaseSettings.h"
#include "Utils/PVFloatRamp.h"
#include "PVRecomputePointScaleSettings.generated.h"

UENUM()
enum class EPVRecomputePointScaleMode
{
	// Scale is derived from a user-supplied absolute trunk radius value (TrunkRadius).
	UserTrunkRadius,
	// The largest scale component across all points is treated as the trunk radius.
	MaxScaleAsTrunkRadius,
	// Scale tapers smoothly from the base to the tip
	SmoothTaper
};

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVRecomputePointScaleSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
	UPVRecomputePointScaleSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("RecomputePointScale")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::FromHex(TEXT("FCFD58FF"))); }
	virtual FText GetCategoryOverride() const override { return NSLOCTEXT("PVNodeCategories", "CategoryPostGrowthModifiersLabel", "Post Growth Modifiers"); }

	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::PointData }; }
#endif

protected:
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;

	virtual FPCGElementPtr CreateElement() const override;

public:

	UPROPERTY(EditAnywhere, Category = "RecomputePointScale")
	EPVRecomputePointScaleMode Mode = EPVRecomputePointScaleMode::UserTrunkRadius;

	UPROPERTY(EditAnywhere, Category = "RecomputePointScale",
		meta=(EditCondition="Mode == EPVRecomputePointScaleMode::UserTrunkRadius", EditConditionHides))
	float TrunkRadius = 1.f;

	UPROPERTY(EditAnywhere, Category = "RecomputePointScale",
		meta = (EditCondition = "Mode == EPVRecomputePointScaleMode::MaxScaleAsTrunkRadius", EditConditionHides))
	float TrunkRadiusScale = 1.f;

	UPROPERTY(EditAnywhere, Category = "RecomputePointScale",
		meta = (EditCondition = "Mode == EPVRecomputePointScaleMode::SmoothTaper", EditConditionHides, ClampMin = "1.0"))
	float TaperTolerance = 3.0f;

	UPROPERTY(EditAnywhere, Category = "RecomputePointScale", 
		meta = (XAxisMin = 0.0f, XAxisMax = 1.0f, YAxisMin = -1.0f, YAxisMax = 1.0f,
				EditCondition = "Mode != EPVRecomputePointScaleMode::SmoothTaper", EditConditionHides))
	FPVFloatRamp TaperProfile;
};

class FPVRecomputePointScaleElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
