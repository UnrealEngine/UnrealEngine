// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "MegaSeedDataAsset.h"

#include "Nodes/PVPCGBaseSettings.h"
#include "PCGSettings.h"

#include "PVPCGMegaSeedLoad.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVPCGMegaSeedLoadSettings : public UPVPCGBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationMegaSeedLoad")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVPCGMegaSeedLoad", "NodeTitle", "Procedural Vegetation MegaSeed Load"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVPCGPlantMegaSeedLoad", "NodeTooltip", "Load a MegaSeed asset as Procedural Vegetation"); }

	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{ EPVRenderType::Skeleton }; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(EditAnywhere, Category="MegaSeed")
	TObjectPtr<UMegaSeedDataAsset> MegaSeedDataAsset = nullptr;
};

class FPVPCGMegaSeedLoadElement : public FPVPCGBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
