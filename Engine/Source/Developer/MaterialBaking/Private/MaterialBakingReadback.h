// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Math/IntPoint.h"
#include "Templates/UnrealTemplate.h"

struct FMaterialBakingReadback
{
	static bool IsSizeValid(const FIntPoint& Size);

	template <typename PixelType, typename ReadFunction>
	static bool TryReadPixels(const FIntPoint& Size, TArray<PixelType>& OutPixels, ReadFunction&& ReadPixels)
	{
		OutPixels.Reset();
		if (!IsSizeValid(Size))
		{
			return false;
		}

		bool bSucceeded = Forward<ReadFunction>(ReadPixels)(OutPixels);
#if WITH_DEV_AUTOMATION_TESTS
		bSucceeded = bSucceeded && !ShouldFailReadbackForTests();
#endif
		const int64 ExpectedPixels = static_cast<int64>(Size.X) * Size.Y;
		if (!bSucceeded || OutPixels.Num() != ExpectedPixels)
		{
			OutPixels.Reset();
			return false;
		}
		return true;
	}

	template <typename CopyFunction>
	static bool TryCopyMappedPixels(const FIntPoint& Size, const void* Data, int32 RowPitchPixels, int32 DataHeight, CopyFunction&& CopyPixels)
	{
		if (!IsSizeValid(Size) || !Data || RowPitchPixels < Size.X || DataHeight < Size.Y)
		{
			return false;
		}
#if WITH_DEV_AUTOMATION_TESTS
		if (ShouldFailReadbackForTests())
		{
			return false;
		}
#endif
		Forward<CopyFunction>(CopyPixels)();
		return true;
	}

#if WITH_DEV_AUTOMATION_TESTS
	/** Exercises failure cleanup without requiring a GPU or driver fault. */
	static void SetReadbackFailureForTests(bool bFail, int32 SuccessfulReadsBeforeFailure = 0);

private:
	static bool ShouldFailReadbackForTests();
#endif
};
