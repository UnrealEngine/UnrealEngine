// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_BPVM

#include "StmCallbackErrors.h"
#include "VerseStm.h"
#include "VerseTestScriptCore.StmCallbackErrors.gen.ipp"

namespace verse {
void StmCallbackErrors::MakeRuntimeErrorOnCommit()
{
    Verse::Stm::OnCommit([] {
        RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal,
                                         TEXT("Attempting to call function from null object"));
    });
}
}
#endif
