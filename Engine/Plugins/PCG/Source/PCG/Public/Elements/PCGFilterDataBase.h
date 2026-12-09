// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGSettings.h"

#include "PCGFilterDataBase.generated.h"

UCLASS(MinimalAPI, BlueprintType, Abstract, ClassGroup = (Procedural))
class UPCGFilterDataBaseSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Filter; }
	PCG_API virtual void ApplyDeprecationBeforeUpdatePins(UPCGNode* InOutNode, TArray<TObjectPtr<UPCGPin>>& InputPins, TArray<TObjectPtr<UPCGPin>>& OutputPins) override;
#endif // WITH_EDITOR

	virtual bool HasDynamicPins() const override { return true; }
	virtual bool OutputPinsCanBeDeactivated() const override { return bDisableEmptyOutputs; }

protected:
	PCG_API virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	//~End UPCGSettings interface

public:
	/** Mimic branch node when the filtering yield no data on the output pins. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings)
	bool bDisableEmptyOutputs = false;
};

namespace PCGFilterDataBase
{
	PCG_API void InitInactiveOutputPins(FPCGDataCollection& OutCollection, bool bDisableEmptyOutputs);

	// Only usable if the OutputPins are DefaultInFilterLabel and DefaultOutFilterLabel
	PCG_API void AssignPinLabelToOutput(FPCGDataCollection& OutCollection, FPCGTaggedData& OutData, bool bFilteredIn);
}
