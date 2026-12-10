// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/Processor.h"
#include "Mass/ObserverProcessor.h"
#include "Mass/EntityQuery.h"
#include "MassUnloadingTestProcessors.generated.h"

/**
 * Processors hosted by MassUnloadingTestModule. Loaded on demand by module-unloading tests, they
 * exercise the registration paths a runtime-loaded module goes through: one processor auto-registers
 * with the processing phases, one is meant for dynamic registration only, one auto-registers as
 * an observer with the observer registry, and one stands in for a phase group class a plugin supplies.
 */

/** Auto-registers with the processing phases when the module loads (default registration path). */
UCLASS(MinimalAPI)
class UMassUnloadingTestAutoProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassUnloadingTestAutoProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

/** Never auto-registers; tests register instances dynamically. */
UCLASS(MinimalAPI)
class UMassUnloadingTestDynamicProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassUnloadingTestDynamicProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

/** Auto-registers with the observer registry when the module loads; observes FMassUnloadingTestFragment_Int addition. */
UCLASS(MinimalAPI)
class UMassUnloadingTestObserver : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UMassUnloadingTestObserver();

	/** Value the observer stamps into FMassUnloadingTestFragment_Int::Value when the fragment is added to an entity. */
	static constexpr int32 ObservedAddValue = 0x0BB5E4;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

	FMassEntityQuery EntityQuery;
};

/** Stands in for a phase group class supplied by a runtime-loaded module; inert, like every composite processor. */
UCLASS(MinimalAPI)
class UMassUnloadingTestPhaseGroupProcessor : public UMassCompositeProcessor
{
	GENERATED_BODY()
};
