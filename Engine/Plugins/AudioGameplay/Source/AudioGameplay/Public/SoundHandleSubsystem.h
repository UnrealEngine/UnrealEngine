// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Subsystems/AudioEngineSubsystem.h"

#include "SoundHandleSubsystem.generated.h"

UCLASS(Deprecated, meta = (DeprecationMessage = "SoundHandleSubsystem was never completed. Use UAudioComponent to play sounds from gameplay."))
class UE_DEPRECATED(6.0, "SoundHandleSubsystem was never completed. Use UAudioComponent to play sounds from gameplay.") UDEPRECATED_SoundHandleSubsystem : public UAudioEngineSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override { return false; }
	//~ End USubsystem interface
};
