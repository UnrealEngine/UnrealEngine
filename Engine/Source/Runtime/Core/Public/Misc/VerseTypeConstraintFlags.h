// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/EnumClassFlags.h"

namespace Verse
{
/// The constraints every type in a range of types satisfies, which Verse's
/// `castable_subtype` and `concrete_subtype` metatypes require.  Shared by the
/// Verse compiler's type system and the Verse VM's representation of a
/// metatype.
enum class ETypeConstraintFlags : uint8
{
	None = 0,
	/// Every type in the range is castable, i.e. a non-parametric class or
	/// interface that is not a struct or an attribute, and so may be the
	/// target of a dynamic cast (`castable_subtype`).  Note that a metatype
	/// such as `subtype(c)` denotes a range of types that may include
	/// parametric subclasses of `c`, and so is not castable.
	Castable = 1 << 0,
	/// Every type in the range is concrete, i.e. may be constructed as `t{}`,
	/// all of its data members having initializers (`concrete_subtype`).
	Concrete = 1 << 1,
	All = Castable | Concrete,
};
ENUM_CLASS_FLAGS(ETypeConstraintFlags)
} // namespace Verse
