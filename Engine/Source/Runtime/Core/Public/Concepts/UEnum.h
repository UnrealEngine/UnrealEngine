// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/CompleteType.h"
#include "Concepts/SameAs.h"
#include "UObject/CoreReflectedTypeAccessors.h"

#include <type_traits>

namespace UE
{
	/**
	* Concept which describes a UEnum (i.e. an enum marked up with UENUM(), not a UObject derived from UEnum).
	*/
	template <typename T>
	concept CUEnum = UE::CCompleteType<T> &&
		requires (T* Ptr)
		{
			{ StaticEnum<std::remove_cv_t<T>>() } -> UE::CSameAs<UEnum*>;
		};
}
