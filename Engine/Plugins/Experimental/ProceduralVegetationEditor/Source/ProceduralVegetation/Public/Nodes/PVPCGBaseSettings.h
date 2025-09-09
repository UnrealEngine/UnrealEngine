// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "PCGSettings.h"
#include "PVPCGData.h"
#include "Helpers/PVUtilities.h"
#include "PVPCGBaseSettings.generated.h"

UCLASS(BlueprintType, Abstract, HideCategories=(Debug), ClassGroup = (Procedural))
class UPVPCGBaseSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spatial; }
	virtual TArray<EPVRenderType> GetRenderType() const { return TArray<EPVRenderType>(); }
#endif

#if PV_SHOW_DEBUG_VISUALIZATION
	FPVDebugSettings GetDebugVisualizationSettings() const { return DebugVisualizationSettings; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
private:
	
	UPROPERTY(EditAnywhere, Category = DebugSettings, meta=(EditCondition = "bDebug", EditConditionHides))
	FPVDebugSettings DebugVisualizationSettings;
};

class FPVPCGBaseElement : public IPCGElement
{
protected:
	virtual void PostExecuteInternal(FPCGContext* InContext) const override;
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};