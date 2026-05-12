// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "PCGAssetExporter.h"
#include "Nodes/PVBaseSettings.h"
#include "PVSaveGrowerPresetSettings.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVSaveGrowerPresetSettings : public UPVBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("SaveGrowerPreset")); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::InputOutput; }
	virtual FLinearColor GetNodeTitleColor() const override { return FLinearColor(FColor::FromHex(TEXT("EFB441FF"))); }
	virtual FText GetCategoryOverride() const override { return NSLOCTEXT("PVNodeCategories", "CategoryInputOutputLabel", "Input Output"); }
#endif

	virtual bool CanCullTaskIfUnwired() const override { return false; }

	UPROPERTY(EditAnywhere, Category = Settings, meta = (ShowOnlyInnerProperties, PCG_Overridable))
	FPCGAssetExporterParameters ExportParams;

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override { return {}; }
	virtual FPCGElementPtr CreateElement() const override;
};

class FPVSaveGrowerPresetElement : public FPVBaseElement
{
public:
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
