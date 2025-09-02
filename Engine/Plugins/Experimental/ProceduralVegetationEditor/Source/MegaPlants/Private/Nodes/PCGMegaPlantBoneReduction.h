// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Nodes/PCGMegaPlantBaseSettings.h"
#include "PCGMegaPlantData.h"
#include "PCGMegaPlantBoneReduction.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGMegaPlantBoneReductionSettings : public UPCGMegaPlantBaseSettings
{
	GENERATED_BODY()

	friend class FPCGMegaPlantBoneReductionElement;

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MegaPlantBoneReduction")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMegaBoneReduction", "NodeTitle", "Bone Reduction"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGMegaBoneReduction", "NodeTooltip", "Controls the number of bones created for skeletal mesh"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }

	virtual TArray<EMegaPlantRenderType> GetRenderType() const override { return TArray{EMegaPlantRenderType::Bones, EMegaPlantRenderType::Mesh}; }
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;

private:
	UPROPERTY(EditAnywhere, Category = "Bone Reduction", meta = (ShowOnlyInnerProperties, ClampMin ="0", ClampMax = "1", UIMin = "0", UIMax = "1"))
	float Strength;
};

class FPCGMegaPlantBoneReductionElement : public FPCGMegaPlantBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
