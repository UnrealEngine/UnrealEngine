// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Templates/UnrealTemplate.h"
#include "VerseTestScriptCore.StackRollback.gen.h"
#include "VerseTestScriptCore.StackRollback.gen.ipp"

#include "VerseVM/VVMExecutionContext.h"

namespace verse {

namespace {
thread_local int64* GStackInt = nullptr;
} // namespace

int64 StackRollback::WithStackInt(TVerseFunction<void()> F)
{
    int64 StackInt = 0;

    TGuardValue<int64*> GuardStackInt(GStackInt, &StackInt);
    F(FExecutionContext::GetActiveContext());

    return StackInt;
}

void StackRollback::WriteStackInt(int64 X)
{
    check(GStackInt);
    *GStackInt = X;
}

} // namespace verse
