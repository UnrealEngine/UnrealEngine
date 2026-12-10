// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Engine/EngineBaseTypes.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "SubsonicParameterStore.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"

#define UE_API SUBSONICENGINE_API

class UObject;
class UWorld;

namespace UE::Subsonic
{
	class USubsonicEventCollection;
	class USubsonicEventCollectionExecutor;

	// An event a host was asked to execute, with the event-level parameters it was asked with.
	// Sequence numbers rise by one per request, so a gap means requests were dropped before this
	// host saw them.
	struct FRecordedEvent
	{
		int64 Sequence = 0;
		FName EventName;

		// Event-level overrides: the first scope the event's bound properties resolve against, as for
		// the store passed to USubsonicEventCollectionExecutor::ExecuteEvent.
		FSubsonicParameterStore Parameters;
	};

	// Owns the executor behind a host that has no actor of its own, such as a SceneGraph component.
	// The host's owner records every event request in order and shares the record (for example by
	// replicating it); each machine's FExecutorHost executes every recorded event once, and only where
	// there is something to hear.
	class FExecutorHost
	{
	public:
		UE_API FExecutorHost();
		UE_API ~FExecutorHost();

		UE_NONCOPYABLE(FExecutorHost);

		// Returns whether a world should run an executor: a game world that is not a dedicated server,
		// since a dedicated server has nothing to hear.
		UE_INTERNAL UE_API static bool ShouldRunExecutor(const UWorld& World);
		UE_INTERNAL UE_API static bool ShouldRunExecutor(bool bIsGameWorld, ENetMode NetMode);

		// Creates an executor for Collection on World's audio device, outered to Owner, after stopping
		// any executor already running. Does nothing in a world that should not run one. Returns whether
		// an executor is running afterwards.
		UE_INTERNAL UE_API bool Start(UObject& Owner, const UWorld& World, const USubsonicEventCollection& Collection);

		// Unregisters and releases the executor, which stops its sounds. Safe to call when not running.
		UE_INTERNAL UE_API void Stop();

		UE_INTERNAL UE_API bool IsRunning() const;

		// Returns the running executor, or null when not running.
		UE_INTERNAL UE_API USubsonicEventCollectionExecutor* GetExecutor() const;

		// Executes, in order, each event in Record newer than the last one consumed, with its event-level
		// parameters, then consumes them. Record must be in ascending sequence order. Events are consumed even while no executor runs, so
		// a host that starts again does not replay them. Until the first call or SetLastExecutedSequence,
		// every event in Record is new. Returns the number of events that executed.
		UE_INTERNAL UE_API int32 ExecuteRecordedEvents(TConstArrayView<FRecordedEvent> Record);

		// Consumes every event up to and including Sequence without executing it, so a late joiner skips
		// what was recorded before it arrived.
		UE_INTERNAL UE_API void SetLastExecutedSequence(int64 Sequence);

		UE_INTERNAL UE_API TOptional<int64> GetLastExecutedSequence() const;

	private:
		TStrongObjectPtr<USubsonicEventCollectionExecutor> Executor;
		TOptional<int64> LastExecutedSequence;
	};
} // namespace UE::Subsonic

#undef UE_API // SUBSONICENGINE_API
