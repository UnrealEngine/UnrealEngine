// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PCGMegaPlantBaseSettings.h"
#include "PCGMegaPlantScale.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGMegaPlantScaleSettings : public UPCGMegaPlantBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MegaPlantScale")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMegaPlantScale", "NodeTitle", "Scale"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGMegaPlantScale", "NodeTooltip", "Scale the tree based on the settings"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }

	virtual TArray<EMegaPlantRenderType> GetRenderType() const override { return TArray{ EMegaPlantRenderType::Skeleton }; }
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;
public:
	UPROPERTY(EditAnywhere, Category = Settings, meta=(ClampMin = 0.01f, ClampMax = 100.0f, UIMin = 0.01f, UIMax = 10.0f))
	float Scale = 1;
};

class FPCGMegaPlantScaleElement : public FPCGMegaPlantBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
