// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM/Defines.h"
#include "HAL/Platform.h"

namespace Verse
{
struct FAbstractVisitor;
struct FMarkStackVisitor;

// If you have a class that is meant to be used exclusively for global variables (like VUniqueCreator), then
// subclass this to give that class the ability to mark its referenced cells.
//
// Never use this for things that aren't truly global.
struct AUTORTFM_DISABLE FGlobalHeapRoot
{
	COREUOBJECT_API FGlobalHeapRoot();

	AUTORTFM_DISABLE virtual void Visit(FMarkStackVisitor& Visitor) = 0;
	AUTORTFM_DISABLE virtual void Visit(FAbstractVisitor& Visitor) = 0;
};

} // namespace Verse
#endif // WITH_VERSE_VM
