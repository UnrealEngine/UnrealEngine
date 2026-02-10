// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "PVGrowerBaseSettings.h"
#include "DataTypes/PVGrowerParams.h"
#include "PVGrowerBranchingSettings.generated.h"

UCLASS(BlueprintType, ClassGroup = (Procedural))
class UPVGrowerBranchingSettings : public UPVGrowerBaseSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("GrowerBranchingSettings")); }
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
	UPROPERTY(EditAnywhere, Category="BranchingSettings", meta=(ShowOnlyInnerProperties, PCG_Overridable))
	FPVGrowerBranchingWithTargets ParamsWithTargets;
};

class FPVGrowerBranchingElement : public FPVBaseElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* InContext) const override;
};
