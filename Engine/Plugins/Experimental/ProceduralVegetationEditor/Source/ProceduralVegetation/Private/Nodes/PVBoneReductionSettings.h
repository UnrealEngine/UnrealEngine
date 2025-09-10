// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Nodes/PVBaseSettings.h"
#include "DataTypes/PVData.h"
#include "PVBoneReductionSettings.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVBoneReductionSettings : public UPVBaseSettings
{
	GENERATED_BODY()

	friend class FPVBoneReductionElement;

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationBoneReduction")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVBoneReductionSettings", "NodeTitle", "Bone Reduction"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVBoneReductionSettings", "NodeTooltip", "Controls the number of bones created for skeletal mesh"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FColor::Cyan; }

	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{EPVRenderType::Bones, EPVRenderType::Mesh}; }
#endif

protected:
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;

	virtual FPCGElementPtr CreateElement() const override;

private:
	UPROPERTY(EditAnywhere, Category = "Bone Reduction", meta = (ShowOnlyInnerProperties, ClampMin ="0", ClampMax = "1", UIMin = "0", UIMax = "1"))
	float Strength;
};

class FPVBoneReductionElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
