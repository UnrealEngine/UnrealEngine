// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"

namespace Ness::UE
{

template<uint64 Mask>
static bool HasAny(uint64 Flags)
{
	return (Mask & Flags) != 0;
}

static constexpr uint64 LeafMask =			CASTFIELD_FNumericProperty | CASTFIELD_FEnumProperty| CASTFIELD_FBoolProperty;
static constexpr uint64 IntSMask =			CASTFIELD_FInt8Property | CASTFIELD_FInt16Property | CASTFIELD_FIntProperty | CASTFIELD_FInt64Property;
static constexpr uint64 IntUMask =			CASTFIELD_FByteProperty | CASTFIELD_FUInt16Property | CASTFIELD_FUInt32Property | CASTFIELD_FUInt64Property;
static constexpr uint64 ContainerMask =		CASTFIELD_FArrayProperty | CASTFIELD_FSetProperty | CASTFIELD_FMapProperty  | CASTFIELD_FOptionalProperty;
static constexpr uint64 StringMask =		CASTFIELD_FStrProperty | CASTFIELD_FUtf8StrProperty | CASTFIELD_FAnsiStrProperty | CASTFIELD_FVerseStringProperty;
static constexpr uint64 CommonStructMask =	CASTFIELD_FNameProperty | CASTFIELD_FTextProperty |  CASTFIELD_FFieldPathProperty | CASTFIELD_FClassProperty |
											CASTFIELD_FObjectProperty | CASTFIELD_FWeakObjectProperty | CASTFIELD_FSoftObjectProperty | CASTFIELD_FLazyObjectProperty |
											CASTFIELD_FDelegateProperty | CASTFIELD_FMulticastInlineDelegateProperty;
static constexpr uint64 MiscMask =			CASTFIELD_FMulticastSparseDelegateProperty | CASTFIELD_FInterfaceProperty;
static constexpr uint64 DependencyMask =	CASTFIELD_FStructProperty | CASTFIELD_FEnumProperty | CASTFIELD_FByteProperty | ContainerMask;

} // namespace Ness::UE
