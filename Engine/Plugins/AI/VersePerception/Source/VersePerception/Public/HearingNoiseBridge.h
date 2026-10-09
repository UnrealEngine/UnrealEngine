// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Delegates/IDelegateInstance.h"
#include "Subsystems/WorldSubsystem.h"

#include "HearingNoiseBridge.generated.h"

struct FAINoiseEvent;

namespace verse
{
	class entity;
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
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	//~ End USubsystem interface

private:
	/**
	 * Observe one noise and offer it to every hearing detector in reach. Does nothing when the instigator
	 * has no interop entity, since Verse names a perceived subject by entity.
	 */
	void HandleNoiseEvent(const FAINoiseEvent& Event, UWorld* NoiseWorld);

	/** Registration with UAISense_Hearing's static broadcast; released on Deinitialize. */
	FDelegateHandle NoiseEventHandle;

	/**
	 * Entities with a noise delivery in progress. Keyed on the entity because the stand-in emitter a nested
	 * noise could overwrite is the one on that entity, and a set rather than one entry because deliveries
	 * nest - a chain back to an outer entity has to be caught, not just the innermost.
	 */
	TSet<verse::entity*> DeliveringFor;

};
