// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "Async/SharedMutex.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/SharedString.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Templates/Tuple.h"

namespace UE::DerivedData { class FBuildAction; }
namespace UE::DerivedData { class FBuildWorker; }

namespace UE::DerivedData
{

/**
 * Maps each build function version to the workers that have it, for a build worker executor.
 *
 * The first time that no worker can build an action whose function some worker has with another version or build
 * system version, FindWorker logs the versions of those workers.
 */
class FBuildWorkerFunctionMap
{
public:
	/** ExecutorName identifies the executor in the log. */
	explicit FBuildWorkerFunctionMap(FUtf8StringView ExecutorName);

	void AddWorker(TNotNull<const FBuildWorker*> Worker);
	void RemoveWorker(TNotNull<const FBuildWorker*> Worker);

	/** Finds a worker with the function version and build system version of the action, or returns null. */
	[[nodiscard]] const FBuildWorker* FindWorker(const FBuildAction& Action) const;

private:
	void LogMismatch(const FBuildAction& Action) const;

	using FFunctionKey = TTuple<FUtf8SharedString, FGuid>;

	FUtf8SharedString ExecutorName;
	TMultiMap<FFunctionKey, const FBuildWorker*> FunctionWorkers;
	mutable FSharedMutex FunctionWorkersMutex;
	mutable TSet<FFunctionKey> LoggedMismatches;
	mutable FMutex LoggedMismatchesMutex;
};

} // UE::DerivedData
