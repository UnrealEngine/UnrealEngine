// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Math/IntPoint.h"
#include "Templates/Function.h"

#if WITH_DEV_AUTOMATION_TESTS

struct FColor;
class FFloat16Color;

/** Test-only access to production readback validation and recoverable readback failures. */
struct FMaterialBakingTestAccess
{
	static MATERIALBAKING_API bool IsSizeValid(const FIntPoint& Size);
	static MATERIALBAKING_API bool TryReadPixels(const FIntPoint& Size, TArray<FColor>& OutPixels, TFunctionRef<bool(TArray<FColor>&)> ReadPixels);
	static MATERIALBAKING_API bool TryReadPixels(const FIntPoint& Size, TArray<FFloat16Color>& OutPixels, TFunctionRef<bool(TArray<FFloat16Color>&)> ReadPixels);
	static MATERIALBAKING_API bool TryCopyMappedPixels(const FIntPoint& Size, const void* Data, int32 RowPitchPixels, int32 DataHeight, TFunctionRef<void()> CopyPixels);

	/** Fails subsequent readbacks after allowing the requested number of successful reads. */
	static MATERIALBAKING_API void SetReadbackFailureForTests(bool bFail, int32 SuccessfulReadsBeforeFailure = 0);
};

#endif // WITH_DEV_AUTOMATION_TESTS
