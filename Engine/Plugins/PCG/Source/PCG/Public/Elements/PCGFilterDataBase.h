// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGSettings.h"

#include "PCGFilterDataBase.generated.h"

#define UE_API PCG_API

UCLASS(MinimalAPI, BlueprintType, Abstract, ClassGroup = (Procedural))
class UPCGFilterDataBaseSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Filter; }
	UE_API virtual void ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins) override;
#endif // WITH_EDITOR

	virtual bool HasDynamicPins() const override { return true; }
	virtual bool OutputPinsCanBeDeactivated() const override { return bDisableEmptyOutputs; }

protected:
	UE_API virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	//~End UPCGSettings interface

public:
	/** Mimic branch node when the filtering yield no data on the output pins. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	bool bDisableEmptyOutputs = false;
};

namespace PCGFilterDataBase
{
	UE_API void InitInactiveOutputPins(FPCGDataCollection& OutCollection, bool bDisableEmptyOutputs);

	// Only usable if the OutputPins are DefaultInFilterLabel and DefaultOutFilterLabel
	UE_API void AssignPinLabelToOutput(FPCGDataCollection& OutCollection, FPCGTaggedData& OutData, bool bFilteredIn);
}

#undef UE_API
