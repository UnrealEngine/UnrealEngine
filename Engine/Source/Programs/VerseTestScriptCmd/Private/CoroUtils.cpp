// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoroUtils.h"
#include "Async/TransactionallySafeMutex.h"
#include "Misc/ScopeLock.h"
#include "TestUtils/WaitingTaskArray.h"
#include "VerseContentScope.h"
#include "VerseEvent.h"
#include "VerseTaskGroup.h"
#include "VerseTestScriptCmd.CoroUtils.gen.ipp"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMTaskGroup.h"

namespace verse {
namespace {

FString GEventLogString;
int32 GSuppressNextReset = 0;
FWaitingTaskArray* GWaitingTasks;

} // namespace

void CoroUtils::Initialize() { GWaitingTasks = new FWaitingTaskArray; }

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
    return GWaitingTasks->WaitTicks(Call, NumberOfTicks);
}

void CoroUtils::Tick(int64 NumberOfTicks)
{
    FExecutionContext ExecContext = FExecutionContext::GetActiveContext();

    // Individually execute each tick
    for (int64 Count = 0; Count < NumberOfTicks; ++Count)
    {
        // GEventLogString is meant for debugging execution and should not be instrumented by transactions
        UE_AUTORTFM_OPEN { GEventLogString.AppendChar(','); };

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

void CoroUtils::SignalTransacts(TNonNullPtr<verse::event> Event, const FVerseValue& Val) { Event->Signal(Val); }

} // namespace verse
