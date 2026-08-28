// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Concepts/CompleteType.h"
#include <type_traits>

namespace UE::Private::CopyConstructible
{
	template <typename T>
	concept CCopyConstructibleImpl = std::is_copy_constructible_v<T>;
}

namespace UE
{
	/**
	 * Concept which describes a type which is copy-constructible.
	 */
	template <typename T>
	concept CCopyConstructible =
		UE::CCompleteType<T> &&
		UE::Private::CopyConstructible::CCopyConstructibleImpl<const T>; // We don't add volatile as is usual because copy
		                                                                 // constructors aren't typically volatile-qualified.
}
