// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Concepts/Class.h"
#include "Concepts/CompleteType.h"

template <typename CharType>
class TStringBuilderBase;

namespace UE::Private::StringBuilder
{
	template <typename CharType>
	void Resolve(const volatile TStringBuilderBase<CharType>*);

	template <typename T>
	concept CDerivedFromStringBuilder =
		requires (T* Ptr)
		{
			UE::Private::StringBuilder::Resolve(Ptr);
		};

	// This unusual construct allows a forward-declared TStringBuilderBase to pass the concept check, because
	// Resolve accepts it by identity conversion and so short-circuits, while any other forward-declared class
	// fails to compile.  UE::CCompleteType is never false - it is true or a hard error - so the second disjunct
	// rejects incomplete types by diagnosing them rather than by answering.
	template <typename T>
	concept CStringBuilderImpl = CDerivedFromStringBuilder<T> || !UE::CCompleteType<T>;
}

namespace UE
{
	/**
	 * Concept which describes a string builder.
	 */
	template <typename T>
	concept CStringBuilder =
		// Only classes can be string builders
		UE::CClass<T> &&
		UE::Private::StringBuilder::CStringBuilderImpl<const volatile T>;
}
