// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Templates for invoking functors

#pragma once

#include "AutoRTFM/Defines.h"
#include "uLang/Common/Common.h"
#include "uLang/Common/Templates/References.h"
#include "uLang/Common/Templates/TypeTraits.h"

namespace uLang
{

//------------------------------------------------------------------
// From Invoke.h

namespace Private
{
    template <typename BaseType, typename CallableType>
    requires (std::is_convertible_v<typename TDecay<CallableType>::Type*, typename TDecay<BaseType>::Type*>)
    auto DereferenceIfNecessary(CallableType&& Callable) -> decltype((CallableType&&)Callable)
    {
        return (CallableType&&)Callable;
    }

    template <typename BaseType, typename CallableType>
    requires (!std::is_convertible_v<typename TDecay<CallableType>::Type*, typename TDecay<BaseType>::Type*>)
    auto DereferenceIfNecessary(CallableType&& Callable) -> decltype(*(CallableType&&)Callable)
    {
        return *(CallableType&&)Callable;
    }
}


/**
 * Invokes a callable with a set of arguments.  Allows the following:
 *
 * - Calling a functor object given a set of arguments.
 * - Calling a function pointer given a set of arguments.
 * - Calling a member function given a reference to an object and a set of arguments.
 * - Calling a member function given a pointer (including smart pointers) to an object and a set of arguments.
 * - Projecting via a data member pointer given a reference to an object.
 * - Projecting via a data member pointer given a pointer (including smart pointers) to an object.
 *
 * See: http://en.cppreference.com/w/cpp/utility/functional/invoke
 */
template <typename FuncType, typename... ArgTypes>
AUTORTFM_INFER auto Invoke(FuncType&& Func, ArgTypes&&... Args)
    -> decltype(uLang::ForwardArg<FuncType>(Func)(uLang::ForwardArg<ArgTypes>(Args)...))
{
    return uLang::ForwardArg<FuncType>(Func)(uLang::ForwardArg<ArgTypes>(Args)...);
}

template <typename ReturnType, typename ObjType, typename CallableType>
auto Invoke(ReturnType ObjType::*pdm, CallableType&& Callable)
    -> decltype(Private::DereferenceIfNecessary<ObjType>(uLang::ForwardArg<CallableType>(Callable)).*pdm)
{
    return Private::DereferenceIfNecessary<ObjType>(uLang::ForwardArg<CallableType>(Callable)).*pdm;
}

template <typename ReturnType, typename ObjType, typename... PMFArgTypes, typename CallableType, typename... ArgTypes>
auto Invoke(ReturnType (ObjType::*PtrMemFun)(PMFArgTypes...), CallableType&& Callable, ArgTypes&&... Args)
    -> decltype((Private::DereferenceIfNecessary<ObjType>(uLang::ForwardArg<CallableType>(Callable)).*PtrMemFun)(uLang::ForwardArg<ArgTypes>(Args)...))
{
    return (Private::DereferenceIfNecessary<ObjType>(uLang::ForwardArg<CallableType>(Callable)).*PtrMemFun)(uLang::ForwardArg<ArgTypes>(Args)...);
}

template <typename ReturnType, typename ObjType, typename... PMFArgTypes, typename CallableType, typename... ArgTypes>
auto Invoke(ReturnType (ObjType::*PtrMemFun)(PMFArgTypes...) const, CallableType&& Callable, ArgTypes&&... Args)
    -> decltype((Private::DereferenceIfNecessary<ObjType>(uLang::ForwardArg<CallableType>(Callable)).*PtrMemFun)(uLang::ForwardArg<ArgTypes>(Args)...))
{
    return (Private::DereferenceIfNecessary<ObjType>(uLang::ForwardArg<CallableType>(Callable)).*PtrMemFun)(uLang::ForwardArg<ArgTypes>(Args)...);
}


}
