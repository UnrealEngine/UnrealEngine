// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Internationalization/Text.h"
#include "StructUtils/InstancedStruct.h"

struct FLocalizationContext;

namespace LocalizationOverrides
{
	using FOverrideFunction = TFunction<TOptional<FFormatArgumentValue>(const FInstancedStruct&, const FLocalizationContext&)>;

	/** Returns the override function for the given type. */
	LOCALIZABLEMESSAGE_API const FOverrideFunction* FindOverride(FName SubstitutionType);

	 /** Thread-local override for localization. */
	struct FScopedOverride
	{
		LOCALIZABLEMESSAGE_API FScopedOverride(FName SubstitutionType, FOverrideFunction OverrideFunction);
		LOCALIZABLEMESSAGE_API ~FScopedOverride();
		FScopedOverride(const FScopedOverride&) = delete;
		FScopedOverride& operator=(const FScopedOverride&) = delete;
	private:
		FName Key;
		TOptional<FOverrideFunction> PreviousOverride;
	};
}
