// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "AutoRTFM.h"
#include "VerseVM/VVMFromJsonCallback.h"

namespace Verse
{
	struct FRunningContext;
	struct VType;
	struct VValue;

	namespace Persona
	{
		// Makes the valid value closest to empty for a Persona field that has no default, or returns VValue() if there is none
		AUTORTFM_DISABLE VValue EmptyValue(FRunningContext Context, VType& Type, FFromJsonCallback Callback);
	} // namespace Persona
} // namespace Verse

#endif // WITH_VERSE_VM
