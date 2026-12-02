// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Inputs/IWaterInput.h"
#include "Templates/Function.h"
#include "UObject/Object.h"

#include "WaterGenerationTestTypes.generated.h"

/** Reflected test input for readiness and garbage-collection tests; UHT requires this declaration in a header. */
UCLASS(Transient)
class UWaterGenerationTestInput : public UObject, public IWaterInput
{
	GENERATED_BODY()

public:
	// Begin IWaterInput interface
	virtual bool IsReady() const override { return bReady; }
	virtual FWaterInputProxy* CreateWaterInputProxy() const override { return ProxyFactory ? ProxyFactory() : nullptr; }
	// End IWaterInput interface

	/** Readiness controlled by the test without a production actor or component. */
	bool bReady = true;

	/** Optional proxy factory for publication tests without production input components. */
	TFunction<FWaterInputProxy*()> ProxyFactory;
};
