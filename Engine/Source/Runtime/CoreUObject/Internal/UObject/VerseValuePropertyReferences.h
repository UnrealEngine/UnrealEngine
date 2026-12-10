// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "CoreTypes.h"
#include "Templates/Function.h"

class FVRestValueProperty;
class UObject;

namespace UE::Private
{
/**
 * Calls ObjectFunc for each object the Verse value at ValueAddress refers to, directly or through the cells that
 * can hold instanced objects (VCppClassInfo::InstancedCell). A cell is entered once, however it is reached.
 */
COREUOBJECT_API void ForEachObjectReferencedByVerseValue(const FVRestValueProperty& Property, const void* ValueAddress, TFunctionRef<void(const UObject*)> ObjectFunc);
}

#endif // WITH_VERSE_VM
