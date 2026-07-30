// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"

class USkeletalMeshComponent;

/**
 * Modular feature: per-component recording policy for runtime recording and gameplay capture.
 * Lets a game plugin decide how an individual component should be recorded.
 */
class IRuntimeComponentRecordingPolicy : public IModularFeature
{
public:
	virtual ~IRuntimeComponentRecordingPolicy() = default;

	/** Stable name used to register and look up this modular feature. */
	static FName GetFeatureName()
	{
		static const FName Name("RuntimeComponentRecordingPolicy");
		return Name;
	}

	/** Return true if animation data should be recorded for the input component, false otherwise. */
	virtual bool ShouldRecordAnimation(const USkeletalMeshComponent* Component) const { return true; }
};
