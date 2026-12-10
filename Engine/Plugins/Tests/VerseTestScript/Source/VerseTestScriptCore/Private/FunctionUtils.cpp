// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTestScriptCore.FunctionUtils.gen.h"
#include "VerseTestScriptCore.FunctionUtils.gen.ipp"

#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMGlobalHeapRoot.h"

#include "VerseValue.h"

FVerseValue verse::FunctionUtils::Invoke(TVerseFunction<FVerseValue(FVerseValue const&)> F, FVerseValue const& Arg)
{
    TIfNoRuntimeError<FVerseValue> Result = F(FExecutionContext::GetActiveContext(), Arg);
    return Result.IsSet() ? Result.GetValue() : FVerseValue{FVerseValue::EConstruct::UninitializedValue};
}

FVerseValue verse::FunctionUtils::InvokeComputesReads(TVerseFunction<FVerseValue(FVerseValue const&)> F,
                                                      FVerseValue const& Arg)
{
    return Invoke(F, Arg);
}
