// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Mass/Processor.h"
#include "Mass/ObserverProcessor.h"
#include "Mass/EntityQuery.h"
#include "MassNetProcessors.generated.h"

class UMassNetServerSubsystem;
class UMassNetClientSubsystem;

/**
 * Registration processor (Approach 1). Runs on game thread.
 * - Lazily builds profiles from archetype composition on first encounter.
 * - Allocates proxies and registers them with Iris via StartReplicatingRootObject.
 *
 * Deregistration is NOT handled here - UMassNetDeregistrationObserver does it synchronously
 * when FMassNetReplicationFragment is removed. There is no deregistration queue.
 */
UCLASS(MinimalAPI)
class UMassNetRegistrationProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassNetRegistrationProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery RegistrationQuery;

	UPROPERTY(Transient)
	TObjectPtr<UMassNetServerSubsystem> NetSubsystem = nullptr;

	/** Per-instance rate limiter for the "NetSubsystem is NULL" diagnostic. */
	int32 NullSubsystemLogCounter = 0;
};

/**
 * Sync processor (Approach 1). Runs on game thread after simulation.
 * Copies entity fragment data into proxy staging buffers.
 */
UCLASS(MinimalAPI)
class UMassNetProxySyncProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassNetProxySyncProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery SyncQuery;

	UPROPERTY(Transient)
	TObjectPtr<UMassNetServerSubsystem> NetSubsystem = nullptr;

	/** Per-instance rate limiter for the per-frame "synced/skipped" summary log. */
	int32 SyncLogCounter = 0;
};

/**
 * Client-side processor that copies proxy state into client Mass entities each frame.
 * Runs on clients only. Does not query entities - iterates proxies via the subsystem.
 */
UCLASS(MinimalAPI)
class UMassNetClientApplyProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassNetClientApplyProcessor();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	UPROPERTY(Transient)
	TObjectPtr<UMassNetClientSubsystem> NetSubsystem = nullptr;
};

/**
 * Observer that fires when FMassNetReplicationFragment is removed from an entity.
 * Deregisters the entity from Iris synchronously in its own Execute (on GT): calls
 * Bridge->StopReplicatingNetRefHandle and NetSubsystem->FreeProxy inline, per entity.
 */
UCLASS(MinimalAPI)
class UMassNetDeregistrationObserver : public UMassObserverProcessor
{
	GENERATED_BODY()

public:
	UMassNetDeregistrationObserver();

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void InitializeInternal(UObject& Owner, const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery ObserverQuery;

	UPROPERTY(Transient)
	TObjectPtr<UMassNetServerSubsystem> NetSubsystem = nullptr;
};
