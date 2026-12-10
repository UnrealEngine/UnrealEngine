// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/NotNull.h"

class UObject;

namespace UE
{

enum class EReferenceValueType : uint8
{
	Owned,     // holder's own value: in its outer chain
	Internal,  // inside holder's root, but not owned by holder (owned by another object in the root, or by none)
	External,  // outside holder's root
};

/** Returns how Value relates to Holder (per the enumeration above). */
COREUOBJECT_API EReferenceValueType GetReferenceValueType(TNotNull<const UObject*> Holder, TNotNull<const UObject*> Value);

} // namespace UE

