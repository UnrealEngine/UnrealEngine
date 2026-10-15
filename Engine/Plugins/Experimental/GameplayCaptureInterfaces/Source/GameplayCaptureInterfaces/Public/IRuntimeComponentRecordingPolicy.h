// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"

class USceneComponent;
class USkeletalMeshComponent;
class UStaticMeshComponent;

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

	/**
	 * Return true if a cosmetic track should be recorded for the input static mesh component, false otherwise.
	 *
	 * The cosmetic track supports skeletal mesh components and static mesh components and records the component's mesh and runtime material instances
	 * in order to recreate the correct cosmetic appearance during playback. Skeletal mesh components always get a cosmetic track.
	 * By default, static mesh components do not get a cosmetic track. However, if any registered policy returns true,
	 * the input static mesh component will get a cosmetics track.
	 * 
	 * Note: This differs from most of the other methods in this interface, in that only one policy needs to return true to opt in a component.
	 */
	virtual bool ShouldRecordCosmeticsForStaticMesh(const UStaticMeshComponent* Component) const { return false; }
};
