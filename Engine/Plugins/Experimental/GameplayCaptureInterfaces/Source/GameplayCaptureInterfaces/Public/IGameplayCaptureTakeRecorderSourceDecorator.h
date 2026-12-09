// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Features/IModularFeature.h"

#include "UObject/NameTypes.h"

class IGameplayCaptureTakeRecorderSources;

/**
 * Modular feature: Supports adding decorations to the bindings and/or tracks known to a 
 * particular Take Recorder source type. 
 */
class IGameplayCaptureTakeRecorderSourceDecorator : public IModularFeature
{
public:
	virtual ~IGameplayCaptureTakeRecorderSourceDecorator() = default;

	/** Stable name used to register and look up this modular feature. */
	static FName GetFeatureName()
	{
		static const FName Name("GameplayCaptureTakeRecorderSourceDecorator");
		return Name;
	}

	/** Decorate bindings and/or tracks known to the input Take Recorder sources */
	virtual void DecorateBindings(IGameplayCaptureTakeRecorderSources& InSources) const = 0;
};
