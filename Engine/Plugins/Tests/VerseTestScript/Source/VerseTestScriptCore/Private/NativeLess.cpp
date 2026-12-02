// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTestScriptCore.gen.h"

namespace verse {
TOptional<EVerseTrue> VerseTestScriptCmd::NativeIntLess(int64 Left, int64 Right)
{
    return Left < Right ? TOptional{EVerseTrue::Value} : NullOpt;
}

TOptional<EVerseTrue> VerseTestScriptCmd::NativeAlwaysLess(const FVerseValue&, const FVerseValue&)
{
    return TOptional{EVerseTrue::Value};
}

TOptional<EVerseTrue> VerseTestScriptCmd::NativeNeverLess(const FVerseValue&, const FVerseValue&) { return NullOpt; }

TOptional<EVerseTrue> VerseTestScriptCmd::NativeErrLess(const FVerseValue&, const FVerseValue&)
{
    RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("Less"));
    return NullOpt;
}

TOptional<int64> VerseTestScriptCmd::NativeAlwaysOpenResult(bool bRaiseError, bool bReturnValue)
{
#if WITH_VERSE_VM
    AutoRTFM::UnreachableIfClosed("NativeAlwaysOpenResult must run in the open");
#endif
    if (bRaiseError)
    {
        RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrRuntime_Internal, TEXT("Always-open failure"));
    }
    return bReturnValue ? TOptional<int64>{42} : NullOpt;
}
}
