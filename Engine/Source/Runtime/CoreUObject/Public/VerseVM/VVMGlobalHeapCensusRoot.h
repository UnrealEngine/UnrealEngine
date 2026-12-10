// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM/Defines.h"
#include "HAL/Platform.h"

namespace Verse
{
// If you have a class that is meant to be used exclusively globally and has weak references, then
// subclass this to give that class the ability to conduct census and clear those references.
//
// Never use this for things that aren't truly global.
//
// It's fine to have classes subclass both FGlobalHeapRoot (for strong references) and
// FGlobalHeapCensusRoot (for weak references).
struct AUTORTFM_DISABLE FGlobalHeapCensusRoot
{
	COREUOBJECT_API FGlobalHeapCensusRoot();

	virtual void ConductCensus() = 0;
};

} // namespace Verse
#endif // WITH_VERSE_VM
