// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVPCGBaseSettings.h"
#include "Implementations/PVGravity.h"
#include "PVPCGGravity.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVPCGGravitySettings : public UPVPCGBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationGravity")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVPCGGravity", "NodeTitle", "Gravity"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVPCGGravity", "NodeTooltip", "Apply gravity to branches and main trunk"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }

	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{ EPVRenderType::Skeleton }; }
#endif

protected:
	virtual FPCGElementPtr CreateElement() const override;
public:
	UPROPERTY(EditAnywhere, Category="Gravity", meta=(ShowOnlyInnerProperties))
	FPVGravitySettings GravitySettings;
};

class FPVPCGGravityElement : public FPVPCGBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
