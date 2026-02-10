// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Nodes/PVBaseSettings.h"
#include "PVGrowerBaseSettings.generated.h"

class UProceduralVegetationGrowerPreset;

enum class EPVPresetTarget : uint8;

UCLASS(BlueprintType, Abstract, ClassGroup = (Procedural))
class UPVGrowerBaseSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("UPVGrowerBaseSettings")); }
	virtual FText GetNodeTooltipText() const override;
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor::Yellow; }
	virtual TArray<EPVRenderType> GetDefaultRenderType() const override { return TArray{ EPVRenderType::None }; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;

#if WITH_EDITOR
	
	UFUNCTION()
	virtual bool ShowPresetPickFrom() { return false; }

	virtual bool HasValidPreset() const { return Preset != nullptr; }
	
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

	virtual void OnPresetChanged() PURE_VIRTUAL(UPVGrowerBaseSettings::OnPresetChanged, );
	
	UPROPERTY(EditAnywhere, Category = Preset)
	TObjectPtr<UProceduralVegetationGrowerPreset> Preset;

	UPROPERTY(EditAnywhere, Category = Preset, meta=(EditCondition = "ShowPresetPickFrom()", EditConditionHides))
	EPVPresetTarget PickFrom;
};