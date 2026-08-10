// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Mass/EntityQuery.h"
#include "Mass/ObserverProcessor.h"
#include "SceneGraphMassTestTypes.generated.h"

namespace verse
{
	class entity;
}

/**
 * Test-only creation observer raising a SceneGraph Mass signal from inside a build's creation observers,
 * exercising the mid-build Signal() window (see SceneGraphMassTest.cpp).
 * Declared outside WITH_DEV_AUTOMATION_TESTS because UHT cannot conditionally compile UCLASSes;
 * it never auto-registers and is only ever registered explicitly by the tests.
 * Supports one entity per observer run only (see EntityToSignal); a run observing any other count trips an ensure and signals nothing.
 */
UCLASS(MinimalAPI)
class UEntityMassSignalOnCreationTestProcessor : public UMassObserverProcessor
{
	GENERATED_BODY()

	UEntityMassSignalOnCreationTestProcessor();

public:
	/** Signal raised when the observer executes; ignored while unset. */
	FName SignalToRaise;

	/**
	 * Entity to signal, supplied by the test.
	 * The observed FVerseEntityFragment cannot provide it: on the synchronous path the creation observers run
	 * before the initial fragment values are applied, so the back-pointer is still default here.
	 * Because the target is fixed rather than derived from the observed entities, a run must observe exactly
	 * one entity for signal counts to track entities - Execute ensures on anything else.
	 */
	TWeakObjectPtr<verse::entity> EntityToSignal;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	// Initialized as Query(*this) in the constructor; no default member initializer, it would always be discarded.
	FMassEntityQuery Query;
};
