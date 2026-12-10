// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "VVMIfNoRuntimeError.generated.h"

// To tell if a native call to a Verse function is valid
UENUM()
enum class EVerseNativeCallResult : uint8
{
	Valid,   // The call completed normally
	Invalid, // The call was terminated or skipped
};

/** Verse return values/out-parameters are wrapped in this type when returned to native code.
 ** If the verse code encounters a verse runtime error, the TIfNoRuntimeError will be unset, otherwise
 ** calling GetValue or Get will yield the underlying return value from verse
 */

template <typename T>
class TIfNoRuntimeError : public TOptional<T>
{
public:
	template <typename... ArgTypes>
	TIfNoRuntimeError(ArgTypes&&... Args)
		: TOptional<T>(Forward<ArgTypes>(Args)...)
	{
	}

	EVerseNativeCallResult GetNativeCallResult() const { return TOptional<T>::IsSet() ? EVerseNativeCallResult::Valid : EVerseNativeCallResult::Invalid; }
};
