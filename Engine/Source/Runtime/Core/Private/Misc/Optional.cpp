// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Optional.h"

#if DO_CHECK

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnUnsetOptionalEmplace()
{
	FDebug::AssertFailed("IsSet()", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("Optionals should not be unset by an emplacement."));
}

UE_COLD UE_MINSIZE UE_DEBUG_SECTION
void UE::Core::Private::OnUnsetOptionalGetValue()
{
	FDebug::AssertFailed("IsSet()", __FILE__, __LINE__, PLATFORM_RETURN_ADDRESS(), TEXT("It is an error to call GetValue() on an unset TOptional. Please either check IsSet() or use Get(DefaultValue) instead."));
}

#endif // DO_CHECK
