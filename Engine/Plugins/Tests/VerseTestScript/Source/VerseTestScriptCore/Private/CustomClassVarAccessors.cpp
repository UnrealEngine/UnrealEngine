// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CustomClassVarAccessors.h"
#include "VerseTestScriptCore.CoroUtils.gen.h"
#include "VerseTestScriptCmd.accessors_test.gen.ipp"
#include "VerseTestScriptCmd.accessors_test_runtime_error.gen.ipp"
#include "VerseVM/VVMRuntimeError.h"

namespace verse {

int64 accessors_test::GetX(Eaccessor __0) // const
{
    CoroUtils::LogEvent("G");
    return XData.Get();
}

void accessors_test::SetX(Eaccessor __1, int64 N) // const
{
    CoroUtils::LogEvent(verse::string::Printf("%lld", N));
    XData.Set(N, this);
}

int64 accessors_test_runtime_error::GetX(Eaccessor __0) // const
{
    RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrorRequested, TEXT("native getter err"));
    return XData.Get();
}

void accessors_test_runtime_error::SetX(Eaccessor __1, int64 N) // const
{
    RAISE_VERSE_RUNTIME_ERROR_FORMAT(::Verse::ERuntimeDiagnostic::ErrorRequested, TEXT("native setter err"));
    XData.Set(N, this);
}

}
