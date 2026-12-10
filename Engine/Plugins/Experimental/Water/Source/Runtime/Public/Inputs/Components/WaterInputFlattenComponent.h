// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Inputs/Components/WaterInputBoundedComponent.h"

#include "WaterInputFlattenComponent.generated.h"

UCLASS(ClassGroup = (Water), meta = (BlueprintSpawnableComponent))
class UWaterInputFlattenComponent
	: public UWaterInputBoundedComponent
{
	GENERATED_BODY()

public:
	//~Begin IWaterInput interface
	virtual bool IsReady() const override;
	virtual FWaterInputProxy* CreateWaterInputProxy() const override;
	//~End IWaterInput interface

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
};
