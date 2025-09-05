// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Helpers/PVExportHelper.h"
#include "Nodes/PVPCGBaseSettings.h"
#include "PVPCGOutput.generated.h"

UCLASS(ClassGroup = (Procedural))
class UPVPCGOutputSettings : public UPVPCGBaseSettings
{
	GENERATED_BODY()

public:
	UPVPCGOutputSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("ProceduralVegetationOutput")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PVPCGOutput", "NodeTitle", "Procedural Vegetation Output"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVPCGOutput", "NodeTooltip", "Output node for Procedural Vegetation"); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::InputOutput; }
#endif

protected:
	
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
	
public:
	UPROPERTY(EditAnywhere, Category = ExportSettings, meta = (ShowOnlyInnerProperties))
	FPVExportSettings ExportSettings;
};

class FPVPCGOutputElement : public FPVPCGBaseElement
{
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};