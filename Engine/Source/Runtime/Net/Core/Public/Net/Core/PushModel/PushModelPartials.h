// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Net/Core/PushModel/PushModel.h"

#include <type_traits>

// Mark a replicated property of a UPARTIAL struct dirty. Use them in a member function of the partial, the property is a replicated field of its
// owner. Like the MARK_PROPERTY_DIRTY_FROM_NAME macros they wrap, static array properties need the _STATIC_ARRAY variants.
// Only for the partial's own properties: the owner type comes from GetOwner(), so properties of the owner's base classes or their partials
// need MARK_PROPERTY_DIRTY_FROM_NAME with the class that declares them.
#if WITH_PUSH_MODEL

#define MARK_PARTIAL_PROPERTY_DIRTY(PropertyName) \
	do \
	{ \
		using FPartialOwner_Private = std::remove_cvref_t<decltype(GetOwner())>; \
		auto* PartialOwner_Private = &GetOwner(); \
		MARK_PROPERTY_DIRTY_FROM_NAME(FPartialOwner_Private, PropertyName, PartialOwner_Private); \
	} while (0)

// Marks one element of a static array property dirty. Callers are responsible for validating the index.
#define MARK_PARTIAL_PROPERTY_DIRTY_STATIC_ARRAY_INDEX(PropertyName, ArrayIndex) \
	do \
	{ \
		using FPartialOwner_Private = std::remove_cvref_t<decltype(GetOwner())>; \
		auto* PartialOwner_Private = &GetOwner(); \
		MARK_PROPERTY_DIRTY_FROM_NAME_STATIC_ARRAY_INDEX(FPartialOwner_Private, PropertyName, ArrayIndex, PartialOwner_Private); \
	} while (0)

// Marks all elements of a static array property dirty
#define MARK_PARTIAL_PROPERTY_DIRTY_STATIC_ARRAY(PropertyName) \
	do \
	{ \
		using FPartialOwner_Private = std::remove_cvref_t<decltype(GetOwner())>; \
		auto* PartialOwner_Private = &GetOwner(); \
		MARK_PROPERTY_DIRTY_FROM_NAME_STATIC_ARRAY(FPartialOwner_Private, PropertyName, PartialOwner_Private); \
	} while (0)

#else

#define MARK_PARTIAL_PROPERTY_DIRTY(PropertyName) do {} while (0)
#define MARK_PARTIAL_PROPERTY_DIRTY_STATIC_ARRAY_INDEX(PropertyName, ArrayIndex) do {} while (0)
#define MARK_PARTIAL_PROPERTY_DIRTY_STATIC_ARRAY(PropertyName) do {} while (0)

#endif
