// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_BPVM

#include "ReentrantExceptions.h"
#include "VerseTestScriptCore.ReentrantExceptions.gen.ipp"

namespace verse {
void ReentrantExceptions::RaiseBlueprintException()
{
    FBlueprintExceptionInfo Info(EBlueprintExceptionType::AccessViolation,
                                 FText::FromString(TEXT("RaiseBlueprintException()")));
    FBlueprintCoreDelegates::ThrowScriptException(
        FFrame::GetThreadLocalTopStackFrame()->Object, *FFrame::GetThreadLocalTopStackFrame(), Info);
}

void ReentrantExceptions::CallReentrant(int64 N) { CallReentrantCallback(FExecutionContext::GetActiveContext(), N); }
}

#endif
