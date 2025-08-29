// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PCGMegaPlantBaseSettings.h"
#include "Implementations/MegaPlantGravity.h"
#include "PCGMegaPlantGravity.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGMegaPlantGravitySettings : public UPCGMegaPlantBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MegaPlantGravity")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMegaPlantGravity", "NodeTitle", "Gravity"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGMegaPlantGravity", "NodeTooltip", "Apply gravity to branches and main trunk"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }

	virtual TArray<EMegaPlantRenderType> GetRenderType() const override { return TArray{ EMegaPlantRenderType::Skeleton }; }
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;
public:
	UPROPERTY(EditAnywhere, Category="Gravity", meta=(ShowOnlyInnerProperties))
	FMegaPlantGravitySettings GravitySettings;
};

class FPCGMegaPlantGravityElement : public FPCGMegaPlantBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
