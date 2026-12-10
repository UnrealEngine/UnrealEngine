// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialBakingReadback.h"

#include "IMaterialBakingModule.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/UnrealMathUtility.h"
#include "Templates/Atomic.h"
#endif

bool FMaterialBakingReadback::IsSizeValid(const FIntPoint& Size)
{
	const int32 MaxSize = IMaterialBakingModule::GetMaxBakeTextureSize();
	return Size.X > 0 && Size.Y > 0 && Size.X <= MaxSize && Size.Y <= MaxSize;
}

#if WITH_DEV_AUTOMATION_TESTS
static TAtomic<bool> GFailMaterialBakeReadbackForTests(false);
static TAtomic<int32> GSuccessfulMaterialBakeReadsBeforeFailureForTests(0);

void FMaterialBakingReadback::SetReadbackFailureForTests(bool bFail, int32 SuccessfulReadsBeforeFailure)
{
	GSuccessfulMaterialBakeReadsBeforeFailureForTests.Store(FMath::Max(0, SuccessfulReadsBeforeFailure));
	GFailMaterialBakeReadbackForTests.Store(bFail);
}

bool FMaterialBakingReadback::ShouldFailReadbackForTests()
{
	if (!GFailMaterialBakeReadbackForTests.Load())
	{
		return false;
	}
	int32 RemainingReads = GSuccessfulMaterialBakeReadsBeforeFailureForTests.Load();
	while (RemainingReads > 0)
	{
		if (GSuccessfulMaterialBakeReadsBeforeFailureForTests.CompareExchange(RemainingReads, RemainingReads - 1))
		{
			return false;
		}
	}
	return true;
}
#endif
