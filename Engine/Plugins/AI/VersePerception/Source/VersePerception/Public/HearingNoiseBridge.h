// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Delegates/IDelegateInstance.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "HearingNoiseBridge.generated.h"

struct FAINoiseEvent;

namespace verse
{
	class entity;
	class hearing_detector_component;
}

/**
 * Carries engine-raised noises to Verse hearing detectors, so one sound reaches both a
 * UAIPerceptionComponent and a hearing_detector_component. Observes only, opens no residency, and
 * attributes through a reused per-instigator stand-in emitter. Instantiates no hearing sense, since that
 * rebinds the process-global AActor::MakeNoiseDelegate, so a world running none delivers nothing here.
 */
UCLASS(MinimalAPI)
class UHearingNoiseBridge : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	virtual void Deinitialize() override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	//~ End USubsystem interface

	/** Resolve the bridge owning this detector's world, or nullptr. */
	static VERSEPERCEPTION_API UHearingNoiseBridge* Get(verse::hearing_detector_component* Detector);

	/** Start delivering engine noises to Detector, binding the noise broadcast if it is the first listener. */
	VERSEPERCEPTION_API void AddListener(TWeakObjectPtr<verse::hearing_detector_component> Detector);

	/** Stop delivering engine noises to Detector, unbinding the noise broadcast once no listener remains. */
	VERSEPERCEPTION_API void RemoveListener(TWeakObjectPtr<verse::hearing_detector_component> Detector);

private:
	/**
	 * Listen to the noise broadcast only while a hearing detector is listening. The broadcast is process-global,
	 * so every bound bridge pays for every world's noises.
	 */
	void RefreshNoiseBinding();

	/** Drop listeners whose detector was destroyed without leaving. */
	void PruneDeadListeners();

	/** Hearing detectors enrolled in this world: the only components a bridged noise can reach. */
	TSet<TWeakObjectPtr<verse::hearing_detector_component>> Listeners;

	/**
	 * Observe one noise and offer it to every hearing detector in reach. Does nothing when the instigator
	 * has no interop entity, since Verse names a perceived subject by entity.
	 */
	void HandleNoiseEvent(const FAINoiseEvent& Event, UWorld* NoiseWorld);

	/** Registration with UAISense_Hearing's static broadcast. Valid only while the world has a hearing detector. */
	FDelegateHandle NoiseEventHandle;

	/** Set by Deinitialize, so a refresh arriving during teardown leaves the broadcast unbound. */
	bool bDeinitialized = false;

	/**
	 * Entities with a noise delivery in progress. Keyed on the entity because the stand-in emitter a nested
	 * noise could overwrite is the one on that entity, and a set rather than one entry because deliveries
	 * nest - a chain back to an outer entity has to be caught, not just the innermost.
	 */
	TSet<verse::entity*> DeliveringFor;

};
