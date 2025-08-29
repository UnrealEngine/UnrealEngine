// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PCGMegaPlantBaseSettings.h"
#include "Implementations/MegaPlantCarve.h"
#include "PCGMegaPlantData.h"
#include "PCGMegaPlantCarve.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPCGMegaPlantCarveSettings : public UPCGMegaPlantBaseSettings
{
	GENERATED_BODY()

	friend class FPCGMegaPlantCarveElement;

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MegaPlantCarve")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMegaPlantCarve", "NodeTitle", "Carve"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGMegaPlantCarve", "NodeTooltip", "Carve branches or trunk"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }

	virtual TArray<EMegaPlantRenderType> GetRenderType() const override { return TArray{EMegaPlantRenderType::Skeleton}; }
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;

private:
	UPROPERTY(EditAnywhere, Category = "Carve", meta = (ShowOnlyInnerProperties))
	FMegaPlantCarveSettings CarveSettings;
};

class FPCGMegaPlantCarveElement : public FPCGMegaPlantBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
