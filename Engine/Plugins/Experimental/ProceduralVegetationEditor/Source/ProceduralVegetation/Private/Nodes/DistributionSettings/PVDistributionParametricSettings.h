// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVBaseSettings.h"
#include "DataTypes/PVDistributionParams.h"
#include "PVDistributionParametricSettings.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVDistributionParametricSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("DistributionParametricSettings")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Blue; }
	virtual FText GetCategoryOverride() const override { return NSLOCTEXT("PVNodeCategories", "CategoryDistributionSettingsLabel", "Distribution Settings"); }
	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::None }; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override { return TArray<FPCGPinProperties>(); }
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;
	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(EditAnywhere, Category = "Parametric Settings", meta = (ShowOnlyInnerProperties, PCG_Overridable))
	FPVDistributionParametricParams Params;
};

class FPVDistributionParametricElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
