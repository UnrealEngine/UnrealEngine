// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTestScriptCmd.gen.h"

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
}
