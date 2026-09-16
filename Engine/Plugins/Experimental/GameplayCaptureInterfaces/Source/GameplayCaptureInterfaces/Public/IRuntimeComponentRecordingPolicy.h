// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"

class USceneComponent;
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

	/**
	 * Return true if a transform track should be recorded for the non-root input component, false otherwise.
	 *
	 * Recording a component's transform captures its per-frame transform relative to its owning actor, which is what a consumer needs whenever the component can
	 * move relative to that actor during the recording. Return false to skip a component whose relative transform is not wanted. Note that root component
	 * transforms are recorded through the actor directly.
	 */
	virtual bool ShouldRecordNonRootComponentTransform(const USceneComponent* Component) const { return true; }
};
