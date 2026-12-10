// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#if WITH_VERSE_BPVM
#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "VerseDataTypeTraits.h"
#include "VerseArgument.h"
#include "VerseVM/VVMExecutionContext.h"
#include "VerseVM/VVMIfNoRuntimeError.h"
#include "VerseVM/VVMNativeFunction.h"

namespace CmdRunner
{
template <class T> struct VerseReturn
{
    using Type = TIfNoRuntimeError<T>;
};
template <> struct VerseReturn<void>
{
    using Type = void;
};

struct DummyArgument {};

template <typename ReturnType>
typename VerseReturn<ReturnType>::Type TriggerRetFunction(const uLang::TArray<CmdRunner::VerseArgument>& Arguments,
                                                          TVerseFunction<ReturnType()>& VerseFunction)
{
    // TODO: Convert `Arguments` to a form that TVerseFunction can use
#if 0
    int64 ArgumentsCount = Arguments.Num();
    if (ArgumentsCount < 2)
    {
        return VerseFunction(verse::FExecutionContext::GetActiveContext(), Arguments);
    }
    else
    {
        return VerseFunction(verse::FExecutionContext::GetActiveContext(), Arguments, DummyArgument{});
    }
#else
    if (Arguments.Num() == 0)
    {
        return VerseFunction(verse::FExecutionContext::GetActiveContext());
    }
    else
    {
        check(false);
        if constexpr (std::is_void_v<typename VerseReturn<ReturnType>::Type>)
        {
            return;
        }
        else
        {
            return {};
        }
#endif
    }
}

template <typename ReturnType>
typename VerseReturn<ReturnType>::Type CreateAndTriggerVerseFunction(const UClass* PackageClass,
                                                                     UFunction* UFunctionToCall,
                                                                     const uLang::TArray<CmdRunner::VerseArgument>& Arguments)
{
    TVerseFunction<ReturnType()> VerseFunction(PackageClass->GetDefaultObject(false), UFunctionToCall->GetFName());
    return TriggerRetFunction<ReturnType>(Arguments, VerseFunction);
}

template <typename TraitsType>
uLang::CUTF8String FormatOutputString(const typename VerseDataTypeTraits<TraitsType>::CType& Value)
{
    uLang::CUTF8StringBuilder ResultStringBuilder;
    ResultStringBuilder.AppendFormat("%s (%s)",
                                     VerseDataTypeTraits<TraitsType>::ToString(Value).AsCString(),
                                     VerseDataTypeTraits<TraitsType>::GetVerseType());
    return ResultStringBuilder.ToStringView();
}

struct TriggerResult
{
    uLang::CUTF8String StringResult;
    bool IsRuntimeError;
};

template <typename TraitsType>
TriggerResult CreateAndTriggerVerseFunctionAsString(const UClass* PackageClass,
    UFunction* UFunctionToCall, const uLang::TArray<CmdRunner::VerseArgument>& Arguments)
{
    using ReturnType = typename VerseDataTypeTraits<TraitsType>::CType;

    TIfNoRuntimeError<ReturnType> RetValue =
        CreateAndTriggerVerseFunction<ReturnType>(PackageClass, UFunctionToCall, Arguments);
    if (RetValue.IsSet())
    {
        return {FormatOutputString<TraitsType>(RetValue.GetValue()), false};
    }
    else
    {
        return {uLang::CUTF8String::GetEmpty(), true};
    }
}

template <>
TriggerResult CreateAndTriggerVerseFunctionAsString<void>(const UClass* PackageClass,
    UFunction* UFunctionToCall, const uLang::TArray<CmdRunner::VerseArgument>& Arguments)
{
    CreateAndTriggerVerseFunction<void>(PackageClass, UFunctionToCall, Arguments);
    return {VerseDataTypeTraits<void>::ToString(), false};
}

using TriggerFunctionPtr = TriggerResult (*)(const UClass*, UFunction*, const uLang::TArray<CmdRunner::VerseArgument>&);

struct TriggerFunctionHashed
{
    TriggerFunctionHashed(const uLang::CUTF8String& Type, TriggerFunctionPtr Function) : 
        ReturnType(Type),
        TriggerFunction(Function)
    {
    }

    uLang::CUTF8String ReturnType;
    TriggerFunctionPtr TriggerFunction;
};

template <typename T> inline TriggerFunctionHashed CreateTriggerFunctionHashed()
{
    return {VerseDataTypeTraits<T>::GetVerseType(),
            CreateAndTriggerVerseFunctionAsString<T>};
}

TriggerFunctionPtr FindTriggerFunction(const uLang::CUTF8String& Type)
{
    static TriggerFunctionHashed WellHandledTriggerFunctions[]{
        CreateTriggerFunctionHashed<void>(),
        CreateTriggerFunctionHashed<int>(),
        CreateTriggerFunctionHashed<double>(),
        CreateTriggerFunctionHashed<::verse::string>(),
        CreateTriggerFunctionHashed<bool>()
    };

    for (const TriggerFunctionHashed& Function : WellHandledTriggerFunctions)
    {
        if (Function.ReturnType == Type)
        {
            return Function.TriggerFunction;
        }
    }
    return nullptr;
}

}
#endif