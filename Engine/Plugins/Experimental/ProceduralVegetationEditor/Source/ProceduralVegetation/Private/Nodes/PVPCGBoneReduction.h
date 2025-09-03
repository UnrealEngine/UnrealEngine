// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Nodes/PVPCGBaseSettings.h"
#include "PVPCGData.h"
#include "PVPCGBoneReduction.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVPCGBoneReductionSettings : public UPVPCGBaseSettings
{
	GENERATED_BODY()

	friend class FPVPCGBoneReductionElement;

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationBoneReduction")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVPCGReduction", "NodeTitle", "Bone Reduction"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVPCGReduction", "NodeTooltip", "Controls the number of bones created for skeletal mesh"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }

	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{EPVRenderType::Bones, EPVRenderType::Mesh}; }
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;

private:
	UPROPERTY(EditAnywhere, Category = "Bone Reduction", meta = (ShowOnlyInnerProperties, ClampMin ="0", ClampMax = "1", UIMin = "0", UIMax = "1"))
	float Strength;
};

class FPVPCGBoneReductionElement : public FPVPCGBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
