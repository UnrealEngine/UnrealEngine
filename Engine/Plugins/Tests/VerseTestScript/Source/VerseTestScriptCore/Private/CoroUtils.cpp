// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoroUtils.h"
#include "Async/TransactionallySafeMutex.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ScopeLock.h"
#include "TestUtils/WaitingTaskArray.h"
#include "VerseContentScope.h"
#include "VerseEvent.h"
#include "VerseTaskGroup.h"
#include "VerseTestScriptCore.CoroUtils.gen.ipp"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMTaskGroup.h"

// Make sure this is defined if not already defined by the build
#ifndef UE_VERSE_SIMULATION_OVERRIDES
#define UE_VERSE_SIMULATION_OVERRIDES 0
#endif

#if UE_VERSE_SIMULATION_OVERRIDES
#include "IVerseSimulationModule.h" // For GGetSimulationElapsedTimeOverride & GSleepOverride
#endif

namespace verse {
namespace {

FString GEventLogString;
int32 GSuppressNextReset = 0;
FWaitingTaskArray* GWaitingTasks;
int64 GTickCount = 0;
} // namespace

#if UE_VERSE_SIMULATION_OVERRIDES

// Simulated time in this host is just a count of the ticks CoroUtils has been asked to drive.
constexpr double GSecondsPerTick = 1.0 / 30.0;

double OverrideGetSimulationElapsedTimeCall() { return static_cast<double>(GTickCount) * GSecondsPerTick; }

FVerseResult OverrideSleepCall(TVerseCall<void> Call, double Seconds)
{
    // Round up so that a zero-second sleep still waits a single tick, matching the "next update"
    // the world timer manager would otherwise give it.
    const int64 NumberOfTicks = FMath::Max<int64>(1, FMath::CeilToInt64(Seconds / GSecondsPerTick));
    return GWaitingTasks->WaitTicks(MoveTemp(Call), NumberOfTicks);
}

#endif // UE_VERSE_SIMULATION_OVERRIDES

void CoroUtils::Initialize()
{
    if (GWaitingTasks)
    {
        GWaitingTasks->Empty();
    }
    else
    {
        GWaitingTasks = new FWaitingTaskArray;
    }

#if UE_VERSE_SIMULATION_OVERRIDES
    // /Verse.org/Simulation has no world to take its time from here, so point it at the same pump
    // CoroUtils.Tick drives; that way one Tick(N) resumes every waiter in the host together.
    Simulation::GGetSimulationElapsedTimeOverride = &OverrideGetSimulationElapsedTimeCall;
    Simulation::GSleepOverride = &OverrideSleepCall;
#endif
}

void CoroUtils::Reset()
{
    // CoroUtils is meant for debugging execution and should not be instrumented by transactions
    UE_AUTORTFM_OPEN
    {
        if (GSuppressNextReset)
        {
            // don't clear the event log string
            GSuppressNextReset = 0;
        }
        else
        {
            GWaitingTasks->Empty();
            GEventLogString.Empty();
            GTickCount = 0;
        }
    };
}

void CoroUtils::SuppressNextReset()
{
    // CoroUtils is meant for debugging execution and should not be instrumented by transactions
    UE_AUTORTFM_OPEN { GSuppressNextReset++; };
}

int64 CoroUtils::GetNumActiveCoroutines()
{
    auto TaskGroup = FContentScopeGuard::GetActiveScope()->GetTaskGroup();
    return TaskGroup ? TaskGroup->GetNumActive() : 0;
}

bool CoroUtils::HasActiveContentScope() { return FContentScopeGuard::IsActive(); }

FVerseResult CoroUtils::WaitTicks(TVerseCall<void> Call, int64 NumberOfTicks)
{
    return GWaitingTasks->WaitTicks(MoveTemp(Call), NumberOfTicks);
}

void CoroUtils::Tick(int64 NumberOfTicks)
{
    FExecutionContext ExecContext = FExecutionContext::GetActiveContext();

    // Individually execute each tick
    for (int64 Count = 0; Count < NumberOfTicks; ++Count)
    {
        // GEventLogString is meant for debugging execution and should not be instrumented by transactions
        UE_AUTORTFM_OPEN
        {
            GEventLogString.AppendChar(',');
            ++GTickCount;
        };

        GWaitingTasks->TickOnce();
    }
}

void CoroUtils::LogEvent(const verse::string& text)
{
    // CoroUtils is meant for debugging execution and should not be instrumented by transactions
    UE_AUTORTFM_OPEN { GEventLogString.Append(text); };
}

verse::string CoroUtils::GetEventLogString() { return verse::string(GEventLogString); }

void CoroUtils::ResetThenLogEvent(const verse::string& text)
{
    // CoroUtils is meant for debugging execution and should not be instrumented by transactions
    UE_AUTORTFM_OPEN
    {
        GEventLogString.Empty();
        GEventLogString.Append(text);
    };
}

FVerseResult CoroUtils::AwaitWrapped(TVerseCall<FVerseValue> Call, TNonNullPtr<verse::event> Event, int64 Named)
{
    return Event->Await(Call);
}

void CoroUtils::SignalTransacts(TNonNullPtr<verse::event> Event, const FVerseValue& Val) { Event->Signal(Val); }

} // namespace verse
