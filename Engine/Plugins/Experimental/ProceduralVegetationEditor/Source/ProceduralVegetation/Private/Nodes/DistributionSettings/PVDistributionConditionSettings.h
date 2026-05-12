// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVBaseSettings.h"
#include "DataTypes/PVDistributionParams.h"
#include "PVDistributionConditionSettings.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVDistributionConditionSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("DistributionConditionSettings")); }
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
	UPROPERTY(EditAnywhere, Category = "Condition Settings", meta = (ShowOnlyInnerProperties, PCG_Overridable))
	FPVDistributionConditionParams Params;
};

class FPVDistributionConditionElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
