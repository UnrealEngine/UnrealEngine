// Copyright Epic Games, Inc. All Rights Reserved.
// Templates for conditional flow control inside other templates

#pragma once

namespace uLang
{

//------------------------------------------------------------------
// From EnableIf.h

/**
 * Includes a function in an overload set if the predicate is true.  It should be used similarly to this:
 *
 * // This function will only be instantiated if SomeTrait<T>::Value is true for a particular T
 * template <typename T>
 * typename TEnableIf<SomeTrait<T>::Value, ReturnType>::Type Function(const T& Obj)
 * {
 *     ...
 * }
 *
 * ReturnType is the real return type of the function.
 */
template <bool Predicate, typename Result = void>
class TEnableIf;

template <typename Result>
class TEnableIf<true, Result>
{
public:
    using Type = Result;
};

template <typename Result>
class TEnableIf<false, Result>
{};

template <bool Predicate, typename Result = void>
using TEnableIfT = typename TEnableIf<Predicate, Result>::Type;

//------------------------------------------------------------------
// From ChooseClass.h

/** Chooses between two different classes based on a boolean. */
template<bool Predicate, typename TrueClass, typename FalseClass>
class TChooseClass;

template<typename TrueClass, typename FalseClass>
class TChooseClass<true, TrueClass, FalseClass>
{
public:
    using Result = TrueClass;
};

template<typename TrueClass, typename FalseClass>
class TChooseClass<false, TrueClass, FalseClass>
{
public:
    using Result = FalseClass;
};

}