// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#define UE_API COOKER_API

struct FBlake3Hash;
class ITargetPlatform;
namespace UE::Cook { enum class ERequiredReachability : uint8; }

namespace UE::Cook
{
	/** 
	 * Calculate a hash representing the dependencies applied to every package.
	 * Some dependencies are per platform so this function needs to be called per platform cooked.
	 */
	UE_API void CalculateGlobalDependenciesHash(const ITargetPlatform* Platform, ERequiredReachability RequiredReachability,
		bool bUnversioned, bool bEnableLogging);

	FBlake3Hash GetGlobalDependenciesHash(const ITargetPlatform* Platform);
}

#undef UE_API
