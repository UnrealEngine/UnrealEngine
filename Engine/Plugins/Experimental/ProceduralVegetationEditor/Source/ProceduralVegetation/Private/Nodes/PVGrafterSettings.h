// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "DataTypes/PVDistributionParams.h"
#include "Nodes/PVBaseSettings.h"

#include "PVGrafterSettings.generated.h"

namespace PVGrafterInputPins
{
	static const FName Skeleton("Skeleton");
	static const FName Graft("Graft");
}

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrafterSettings : public UPVBaseSettings
{
	GENERATED_BODY()

	friend class FPVGrafterElement;

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("Grafter")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual FText GetCategoryOverride() const override { return NSLOCTEXT("PVNodeCategories", "CategoryGrowthLabel", "Growth"); }
	

	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{EPVRenderType::PointData}; }
#endif

protected:

#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* InProperty) const override;
#endif

	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetSkeletonPinTypeIdentifier() const;
	virtual FPCGDataTypeIdentifier GetGraftPinTypeIdentifier() const;
	virtual FPCGElementPtr CreateElement() const override;

private:
	UPROPERTY(EditAnywhere, Category="Distribution Settings Mode", meta=(PCG_Overridable))
	EPVDistributionSettingsMode Mode = EPVDistributionSettingsMode::ParametricSettings;

	UPROPERTY(EditAnywhere, Category="Parametric Settings",
		meta=(PCG_NotOverridable, EditCondition="Mode == EPVDistributionSettingsMode::ParametricSettings", EditConditionHides))
	FPVDistributionParametricParams ParametricSettings;

	UPROPERTY(EditAnywhere, Category="Hormone Based Settings",
		meta=(PCG_NotOverridable, EditCondition="Mode == EPVDistributionSettingsMode::HormoneBasedSettings", EditConditionHides))
	FPVDistributionHormoneBasedParams HormoneBasedSettings;

	UPROPERTY(EditAnywhere, Category="Vector Settings",
		meta=(PCG_NotOverridable, ShowOnlyInnerProperties))
	FPVDistributionVectorParams VectorSettings;

	UPROPERTY(EditAnywhere, Category="ConditionSettings",
		meta=(PCG_NotOverridable, ShowOnlyInnerProperties))
	FPVDistributionConditionParams ConditionSettings;

	UPROPERTY(EditAnywhere, Category = "Misc Settings", meta = (PCG_Overridable))
	int32 RandomSeed = 123456;

	UPROPERTY(EditAnywhere, Category = "Misc Settings", meta = (PCG_Overridable))
	bool bRecomputeLight = true;
};

class FPVGrafterElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
