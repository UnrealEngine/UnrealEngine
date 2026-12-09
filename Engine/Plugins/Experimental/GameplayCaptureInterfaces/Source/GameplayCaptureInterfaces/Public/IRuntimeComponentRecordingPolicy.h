// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"

class AActor;
class UActorComponent;
class UMeshComponent;
class USceneComponent;
class USkeletalMeshComponent;
class UStaticMeshComponent;
class UWorld;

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

	/**
	 * Return false to keep the input component out of the recording of the actor that owns it, so that it gets no binding, no track and no
	 * copy on the recorded actor. Asked each time the components of a recorded actor are gathered, so the answer for a component should not
	 * change while it is being recorded. Mostly for components that only make sense from the view of the player they belong to.
	 */
	virtual bool ShouldRecordComponent(const UActorComponent* Component) const { return true; }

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
	 * Return true if the input static mesh component should be considered by the Cosmetic track recorder.
	 * Defaults to false, so only static mesh components that are opted in by at least one policy can get a cosmetic track.
	 */
	virtual bool ShouldRecordCosmeticsForStaticMesh(const UStaticMeshComponent* Component) const { return false; }

	/**
	 * Return true if the input mesh component (skeletal or static) should record changes to material parameters as part of its Cosmetics recording.
	 * Initial overrides are preserved in the section's duplicated material instances regardless of this setting.
	 */
	virtual bool ShouldRecordMaterialParameters(const UMeshComponent* Component) const { return true; }

	/**
	 * Add the components whose attach offset should currently be ignored on import. List the root component of an actor for
	 * the actor itself.
	 *
	 * Asked once per recorded sample. The offset is still recorded. The frames over which a component is listed are stamped onto its binding,
	 * and the importer places it on its socket across them. Used for a held weapon that a first person camera moves off the hand socket while
	 * aiming, and for the muzzle FX of a scoped weapon, which the game moves to the view of the aiming player.
	 */
	virtual void GetComponentsWithIgnoredAttachOffset(const UWorld* World, TArray<const USceneComponent*>& OutComponents) const {}

	/**
	 * Called once per recorded sample with the actors that were recorded on it, right after they were sampled.
	 */
	virtual void OnActorsRecorded(const UWorld& World, TConstArrayView<AActor*> RecordedActors) const {}
};
