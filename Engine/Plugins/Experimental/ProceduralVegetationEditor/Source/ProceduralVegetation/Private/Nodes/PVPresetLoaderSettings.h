// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVBaseSettings.h"

#include "PVPresetLoaderSettings.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVPresetLoaderSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationPresetLoader")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVPresetLoaderSettings", "NodeTitle", "Growth Data Loader"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVPresetLoaderSettings", "NodeTooltip", "Load Procedural Vegetation Growth Data"); }

	virtual TArray<EPVRenderType> GetRenderType() const override { return TArray{ EPVRenderType::Skeleton }; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;
	virtual FPCGElementPtr CreateElement() const override;

public:
	UPROPERTY(EditAnywhere, Category="Preset Data Asset")
	TObjectPtr<class UMegaSeedDataAsset> PresetDataAsset = nullptr;
};

class FPVPresetLoaderElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
