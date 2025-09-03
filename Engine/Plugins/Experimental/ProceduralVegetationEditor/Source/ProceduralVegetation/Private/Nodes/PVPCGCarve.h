// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVPCGBaseSettings.h"
#include "Implementations/PVCarve.h"
#include "PVPCGData.h"
#include "PVPCGCarve.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVPCGCarveSettings : public UPVPCGBaseSettings
{
	GENERATED_BODY()

	friend class FPVPCGCarveElement;

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationCarve")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVPCGCarve", "NodeTitle", "Carve"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVPCGCarve", "NodeTooltip", "Carve branches or trunk"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }

	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{EPVRenderType::Skeleton}; }
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;

private:
	UPROPERTY(EditAnywhere, Category = "Carve", meta = (ShowOnlyInnerProperties))
	FPVCarveSettings CarveSettings;
};

class FPVPCGCarveElement : public FPVPCGBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
