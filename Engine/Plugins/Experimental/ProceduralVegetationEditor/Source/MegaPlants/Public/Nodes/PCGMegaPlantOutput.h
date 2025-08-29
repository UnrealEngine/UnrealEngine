// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Helpers/MegaPlantExportHelper.h"
#include "Nodes/PCGMegaPlantBaseSettings.h"
#include "PCGMegaPlantOutput.generated.h"

UCLASS(ClassGroup = (Procedural))
class UPCGMegaPlantOutputSettings : public UPCGMegaPlantBaseSettings
{
	GENERATED_BODY()

public:
	UPCGMegaPlantOutputSettings();

	#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("MegaPlantOutput")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGMegaPlantOutput", "NodeTitle", "MegaPlant Output"); }
	virtual FText GetNodeTooltipText() const override { return NSLOCTEXT("PCGMegaPlantOutput", "NodeTooltip", "Output node for Mega plant"); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::InputOutput; }
	#endif

protected:
	
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
	
public:
	UPROPERTY(EditAnywhere, Category = ExportSettings, meta = (ShowOnlyInnerProperties))
	FMegaPlantExportSettings ExportSettings;
};

class UPCGMegaPlantOutputElement : public FPCGMegaPlantBaseElement
{
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};