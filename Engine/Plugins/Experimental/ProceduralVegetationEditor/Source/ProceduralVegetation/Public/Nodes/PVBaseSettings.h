// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "PCGSettings.h"
#include "DataTypes/PVData.h"
#include "Helpers/PVUtilities.h"
#include "PVBaseSettings.generated.h"

UCLASS(BlueprintType, Abstract, HideCategories=(Debug), ClassGroup = (Procedural))
class UPVBaseSettings : public UPCGSettings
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

	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const;
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const;
private:
	
	UPROPERTY(EditAnywhere, Category = DebugSettings, meta=(EditCondition = "bDebug", EditConditionHides))
	FPVDebugSettings DebugVisualizationSettings;
};

class FPVBaseElement : public IPCGElement
{
protected:
	virtual void PostExecuteInternal(FPCGContext* InContext) const override;
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};