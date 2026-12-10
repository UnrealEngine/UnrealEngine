// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/UnrealString.h"

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
#include "AutoRTFM.h"
#include "VerseVM/VVMFromJsonCallback.h"
#endif // WITH_VERSE_VM

namespace Verse
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	class FNativeType;
	struct FRunningContext;
	struct VType;
	struct VValue;
#endif // WITH_VERSE_VM

	namespace Persona
	{
		// While enabled on this thread, Persona struct fields that are missing or fail to parse are given a default instead of failing
		COREUOBJECT_API bool& FieldFallbackEnabled();

		COREUOBJECT_API void LogFieldFallback(const FString& FieldName);

#if WITH_VERSE_VM || defined(__INTELLISENSE__)
		// Makes the valid value closest to empty for a Persona field that has no default, or returns VValue() if there is none
		AUTORTFM_DISABLE VValue EmptyValue(FRunningContext Context, VType& Type, FFromJsonCallback Callback);

		// Whether a field directly inside a value of this type is given its default when it is missing or fails to parse while
		// FieldFallbackEnabled is set: true for a struct, false for a class or anything else
		COREUOBJECT_API bool FallsBackPerField(const FNativeType& Type);
#endif // WITH_VERSE_VM
	} // namespace Persona
} // namespace Verse
