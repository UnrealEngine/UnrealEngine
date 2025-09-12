// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Helpers/PVExportHelper.h"
#include "Nodes/PVBaseSettings.h"
#include "PVOutputSettings.generated.h"

UCLASS(ClassGroup = (Procedural))
class UPVOutputSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
	UPVOutputSettings();

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return ExportSettings.MeshName.IsNone() ? "ProceduralVegetation Output" : ExportSettings.MeshName; }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PVOutputSettings", "NodeTooltip", "Output node for Procedural Vegetation"); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::InputOutput; }
#endif

protected:
	virtual FPCGDataTypeIdentifier GetInputPinTypeIdentifier() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;

	virtual FPCGElementPtr CreateElement() const override;
	
public:
	UPROPERTY(EditAnywhere, Category = ExportSettings, meta = (ShowOnlyInnerProperties))
	FPVExportParams ExportSettings;
};

class FPVOutputElement : public FPVBaseElement
{
	virtual bool ExecuteInternal(FPCGContext* Context) const override;

	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
};