// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine.h"
#include "AutoRTFMTestEngine.generated.h"

UCLASS()
class UAutoRTFMTestEngine : public UEngine
{
    GENERATED_BODY()

public:
	void InitializeEngineSubsystemCollection()
	{
		EngineSubsystemCollection.Initialize(this);
	}

	int Value = 42;

	void Tick(const FEngineTickContext&) override {}
};
