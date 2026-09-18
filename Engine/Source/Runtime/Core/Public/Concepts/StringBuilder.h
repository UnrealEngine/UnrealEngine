// Copyright Epic Games, Inc. All Rights Reserved.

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

	// This unusual construct allows a forward-declared TStringBuilderBase to pass
	// the concept check but a forward-declared derived class to fail to compile.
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
