// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessTestTypes.h"

#if WITH_TESTS && !defined(PLATFORM_COMPILER_IWYU)

#include "NessBindUE.h"

// Custom binding for FNessInstancedStructTestCustomBound, used to exercise the
// FInstancedStruct binding when the inner struct itself has a custom binding
struct FNessInstancedStructTestCustomBoundSerializer
{
UE_NESS_BEGIN_MEMBERS(FNessInstancedStructTestCustomBound)
	UE_NESS_MEMBER(bValue) // Inherited
	UE_NESS_MEMBER(Id)
UE_NESS_END_MEMBERS()
};
UE_NESS_REBIND_DENSE_STRUCT(FNessInstancedStructTestCustomBoundSerializer);

#endif // WITH_TESTS && !defined(PLATFORM_COMPILER_IWYU)
