// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVPCGBaseSettings.h"
#include "PVPCGScale.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVPCGScaleSettings : public UPVPCGBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationScale")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVPCGScale", "NodeTitle", "Scale"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVPCGScale", "NodeTooltip", "Scale the tree based on the settings"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }

	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{ EPVRenderType::Skeleton }; }
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;
public:
	UPROPERTY(EditAnywhere, Category = Settings, meta=(ClampMin = 0.01f, ClampMax = 100.0f, UIMin = 0.01f, UIMax = 10.0f))
	float Scale = 1;
};

class FPVPCGScaleElement : public FPVPCGBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
