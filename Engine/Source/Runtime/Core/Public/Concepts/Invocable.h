// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/Class.h"
#include "Concepts/CompleteType.h"
#include "Concepts/Union.h"
#include <type_traits>

namespace UE::Private::Invocable
{
	// Invocability can depend on the definition of a class type, e.g. finding operator() on a callable or a conversion of an argument,
	// so class and union types need to be complete.  Other types, like function types, pointers and cv void, don't need to be.
	//
	// The pointees of pointer types are not currently checked, even though they can affect the result, e.g. converting a pointer to an
	// incomplete type to a pointer to its base, or invoking a member pointer on a pointer to an incomplete derived type.
	template <typename T>
	concept CCompleteIfClassOrUnion =
		!(UE::CClass<T> || UE::CUnion<T>) ||
		UE::CCompleteType<T>;

	template <typename FuncType, typename... ArgTypes>
	concept CInvocableImpl = std::is_invocable_v<FuncType, ArgTypes...>;
}

namespace UE
{
	/**
	 * Concept which is satisfied if a callable of type FuncType can be invoked with arguments of the given types,
	 * following the rules of std::invoke (functors, function pointers, and member pointers given an object,
	 * a pointer or a smart pointer as the first argument).
	 *
	 * We use this instead of std::invocable because <concepts> isn't a well supported header yet.
	 *
	 * Unlike std::invocable, a compile error is given if the callable or any argument is (or is a reference to) an incomplete
	 * class or union type, rather than an ill-formed program.
	 *
	 * Examples:
	 *     UE::CInvocable<void()>                                 == true
	 *     UE::CInvocable<void(), FString>                        == false
	 *     UE::CInvocable<void(FString), const TCHAR*>            == true
	 *     UE::CInvocable<void(FString), int32>                   == false
	 *     UE::CInvocable<void (FFoo::*)(int32), FFoo&, int32>    == true
	 *     UE::CInvocable<void (FFoo::*)(int32), FFoo*, int32>    == true
	 *     UE::CInvocable<TFunction<void(FString)>, FString>      == true
	 */
	template <typename FuncType, typename... ArgTypes>
	concept CInvocable =
		UE::Private::Invocable::CCompleteIfClassOrUnion<std::remove_reference_t<FuncType>> &&
		(UE::Private::Invocable::CCompleteIfClassOrUnion<std::remove_reference_t<ArgTypes>> && ...) &&
		UE::Private::Invocable::CInvocableImpl<FuncType, ArgTypes...>;
}
