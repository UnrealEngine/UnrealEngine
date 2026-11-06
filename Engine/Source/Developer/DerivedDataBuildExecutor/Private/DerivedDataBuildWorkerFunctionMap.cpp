// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataBuildWorkerFunctionMap.h"

#include "Async/SharedLock.h"
#include "Async/UniqueLock.h"
#include "DerivedDataBuildAction.h"
#include "DerivedDataBuildWorker.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Misc/StringBuilder.h"

namespace UE::DerivedData
{

DEFINE_LOG_CATEGORY_STATIC(LogDerivedDataBuildWorkerExecutor, Log, All);

FBuildWorkerFunctionMap::FBuildWorkerFunctionMap(FUtf8StringView InExecutorName)
	: ExecutorName(InExecutorName)
{
}

void FBuildWorkerFunctionMap::AddWorker(TNotNull<const FBuildWorker*> Worker)
{
	TUniqueLock Lock(FunctionWorkersMutex);
	Worker->IterateFunctions([this, Worker](FUtf8StringView Name, const FGuid& Version)
	{
		FunctionWorkers.Emplace(MakeTuple(FUtf8SharedString(Name), Version), Worker);
	});
}

void FBuildWorkerFunctionMap::RemoveWorker(TNotNull<const FBuildWorker*> Worker)
{
	TUniqueLock Lock(FunctionWorkersMutex);
	Worker->IterateFunctions([this, Worker](FUtf8StringView Name, const FGuid& Version)
	{
		FunctionWorkers.Remove(MakeTuple(FUtf8SharedString(Name), Version), Worker);
	});
}

const FBuildWorker* FBuildWorkerFunctionMap::FindWorker(const FBuildAction& Action) const
{
	{
		const FFunctionKey Key(Action.GetFunction(), Action.GetFunctionVersion());
		TSharedLock Lock(FunctionWorkersMutex);
		for (auto It = FunctionWorkers.CreateConstKeyIterator(Key); It; ++It)
		{
			if (It.Value()->GetBuildSystemVersion() == Action.GetBuildSystemVersion())
			{
				return It.Value();
			}
		}
	}
	LogMismatch(Action);
	return nullptr;
}

void FBuildWorkerFunctionMap::LogMismatch(const FBuildAction& Action) const
{
	FFunctionKey Key(Action.GetFunction(), Action.GetFunctionVersion());
	{
		TUniqueLock Lock(LoggedMismatchesMutex);
		if (LoggedMismatches.Contains(Key))
		{
			return;
		}
	}

	TUtf8StringBuilder<512> Workers;
	{
		TSharedLock Lock(FunctionWorkersMutex);
		for (const TPair<FFunctionKey, const FBuildWorker*>& FunctionWorker : FunctionWorkers)
		{
			if (FunctionWorker.Key.Get<0>() == Key.Get<0>())
			{
				const FBuildWorker& Worker = *FunctionWorker.Value;
				Workers << (Workers.Len() ? ANSITEXTVIEW("; ") : ANSITEXTVIEW("")) << Worker.GetName()
					<< ANSITEXTVIEW(" (") << Worker.GetHostPlatform() << ANSITEXTVIEW(") version ") << FunctionWorker.Key.Get<1>();
				if (Worker.GetBuildSystemVersion() != Action.GetBuildSystemVersion())
				{
					Workers << ANSITEXTVIEW(" with build system version ") << Worker.GetBuildSystemVersion();
				}
			}
		}
	}

	// A function that no worker has is not a mismatch.
	if (Workers.Len() == 0)
	{
		return;
	}

	bool bAlreadyLogged = false;
	{
		TUniqueLock Lock(LoggedMismatchesMutex);
		LoggedMismatches.Add(MoveTemp(Key), &bAlreadyLogged);
	}
	UE_CLOGFMT(!bAlreadyLogged, LogDerivedDataBuildWorkerExecutor, Display,
		"The {Executor} executor has no build worker for {Function} version {FunctionVersion} with build system version "
		"{BuildSystemVersion}. Workers with other versions of the function: {Workers}.",
		*ExecutorName, *Action.GetFunction(), Action.GetFunctionVersion(), Action.GetBuildSystemVersion(), Workers.ToView());
}

} // UE::DerivedData
