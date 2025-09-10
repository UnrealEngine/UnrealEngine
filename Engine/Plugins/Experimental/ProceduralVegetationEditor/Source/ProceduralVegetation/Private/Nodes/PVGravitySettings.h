// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVBaseSettings.h"
#include "Implementations/PVGravity.h"
#include "PVGravitySettings.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGravitySettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationGravity")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVGravitySettings", "NodeTitle", "Gravity"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVGravitySettings", "NodeTooltip", "Apply gravity to branches and main trunk"); }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }
	
	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{ EPVRenderType::Skeleton }; }
#endif

protected:
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;

	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(EditAnywhere, Category="Gravity", meta=(ShowOnlyInnerProperties))
	FPVGravityParams GravitySettings;
};

class FPVGravityElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
