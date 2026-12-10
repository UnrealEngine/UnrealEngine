// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Perception/AIPerceptionTypes.h"
#include "UObject/Interface.h"
#include "AIPerceptionObserverInterface.generated.h"

class IGenericTeamAgentInterface;
class UAISenseConfig;
struct FCollisionQueryParams;

UINTERFACE(MinimalAPI)
class UAIPerceptionObserverInterface : public UInterface
{
	GENERATED_UINTERFACE_BODY()
};

/**
 * The full listener contract reached through FPerceptionListener::Listener. Lets the perception system and
 * senses drive a listener whether or not it is backed by an AActor. It must still be a UObject: the listener
 * is held in a TWeakInterfacePtr, which resolves to null for anything else.
 */
class IAIPerceptionObserverInterface
{
	GENERATED_IINTERFACE_BODY()

	/** World-space location and facing of the observer, used to seed cached listener placement. */
	virtual void GetLocationAndDirection(FVector& Location, FVector& Direction) const = 0;

	/** This observer viewed as a perception target, for the self-perception and observer-is-also-a-target cases. */
	virtual FPerceptionTarget GetSelfAsTarget() const = 0;

	/**
	 * Adds the bodies that make up this observer to a line-of-sight trace's ignore set, so a trace cast from the
	 * observer's own viewpoint doesn't immediately hit it.
	 */
	virtual void AddLineOfSightExclusions(FCollisionQueryParams& OutParams) const = 0;

	/** Sense channels this observer listens on. */
	virtual FPerceptionChannelAllowList GetPerceptionFilter() const = 0;

	/** Team this observer belongs to, for the affiliation filter. */
	virtual FGenericTeamId GetTeamIdentifier() const = 0;

	/** Team agent answering attitude queries about this observer, or null if it speaks for no team agent. */
	virtual const IGenericTeamAgentInterface* GetTeamAgent() const = 0;

	/** Stable id assigned by the perception system when the observer registers. */
	virtual FPerceptionListenerID GetListenerId() const = 0;

	/** Per-sense configuration; senses down-cast the result to their sense-specific config subclass. */
	virtual const UAISenseConfig* GetSenseConfig(const FAISenseID& SenseID) const = 0;

	/** Whether this listener wants Target considered at all. The answer may change over time; senses may reuse it for a few frames. */
	virtual bool WantsPerceptionTarget(const FPerceptionTarget& Target) const { return true; }

	/** Queues a stimulus from Source for this observer to process. */
	virtual void RegisterStimulus(const FPerceptionTarget& Source, const FAIStimulus& Stimulus) = 0;

	/** Processes any stimuli queued since the last call. */
	virtual void ProcessStimuli() = 0;

	/** Ages stored stimuli; returns true if aging changed anything requiring an update. */
	virtual bool AgeStimuli(const float ConstPerceptionAgingRate) = 0;

	/** Records the id the perception system assigns to this observer when it registers. */
	virtual void StoreListenerId(const FPerceptionListenerID InListenerId) = 0;
};
