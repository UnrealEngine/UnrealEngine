// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MassLogging.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"

#include <atomic>

namespace UE::Mass::LLT
{

/**
 * Counts the removal-under-lock diagnostics FMassObserverManager::OnCompositionChanged emits while alive:
 * the buffered regime's log line and the immediate regime's testable ensure share the counted wording.
 * The buffered regime logs at Log verbosity, which no test harness turns into a failure, so a spec asserting silence has nothing else to check.
 */
struct FObserverLockDiagnosticCounter : public FOutputDevice
{
	FObserverLockDiagnosticCounter()
		: PreviousVerbosity(LogMass.GetVerbosity())
	{
		// the buffered regime logs at Log verbosity, below LogMass's default
		LogMass.SetVerbosity(ELogVerbosity::Log);
		// drain lines an earlier spec left queued, or the first GetCount flush delivers them here
		GLog->FlushThreadedLogs();
		GLog->AddOutputDevice(this);
	}

	virtual ~FObserverLockDiagnosticCounter() override
	{
		GLog->RemoveOutputDevice(this);
		LogMass.SetVerbosity(PreviousVerbosity);
	}

	virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (FCString::Strstr(Message, TEXT("the remove observers will")) != nullptr)
		{
			++Count;
		}
	}

	/** GLog buffers game-thread lines until a flush, so the count is only current after one. */
	int32 GetCount()
	{
		GLog->FlushThreadedLogs();
		return Count.load();
	}

private:
	std::atomic<int32> Count = 0;
	ELogVerbosity::Type PreviousVerbosity;
};

} // namespace UE::Mass::LLT
