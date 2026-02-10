// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "PVGrowerBaseSettings.h"
#include "DataTypes/PVGrowerParams.h"
#include "PVGrowerRandomAngleSettings.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerRandomAngleSettings : public UPVGrowerBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("GrowerRandomAngleSettings")); }
	virtual FText GetDefaultNodeTitle() const override;
#endif

	virtual FString GetAdditionalTitleInformation() const override;
	
protected:
	virtual FPCGDataTypeIdentifier GetOutputPinTypeIdentifier() const override;
	virtual FPCGElementPtr CreateElement() const override;
	virtual void OnPresetChanged() override;
#if WITH_EDITOR
	virtual bool ShowPresetPickFrom() override { return HasValidPreset(); }
#endif

public:

	UPROPERTY(EditAnywhere, Category="RandomAngleSettings", meta=(ShowOnlyInnerProperties, PCG_Overridable))
	FPVGrowerRandomAngleWithTargets ParamsWithTargets;
};

class FPVGrowerAngleElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
