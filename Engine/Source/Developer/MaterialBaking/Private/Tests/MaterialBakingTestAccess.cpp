// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/MaterialBakingTestAccess.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MaterialBakingReadback.h"
#include "Math/Color.h"
#include "Math/Float16Color.h"

bool FMaterialBakingTestAccess::IsSizeValid(const FIntPoint& Size)
{
	return FMaterialBakingReadback::IsSizeValid(Size);
}

bool FMaterialBakingTestAccess::TryReadPixels(const FIntPoint& Size, TArray<FColor>& OutPixels, TFunctionRef<bool(TArray<FColor>&)> ReadPixels)
{
	return FMaterialBakingReadback::TryReadPixels(Size, OutPixels, ReadPixels);
}

bool FMaterialBakingTestAccess::TryReadPixels(const FIntPoint& Size, TArray<FFloat16Color>& OutPixels, TFunctionRef<bool(TArray<FFloat16Color>&)> ReadPixels)
{
	return FMaterialBakingReadback::TryReadPixels(Size, OutPixels, ReadPixels);
}

bool FMaterialBakingTestAccess::TryCopyMappedPixels(const FIntPoint& Size, const void* Data, int32 RowPitchPixels, int32 DataHeight, TFunctionRef<void()> CopyPixels)
{
	return FMaterialBakingReadback::TryCopyMappedPixels(Size, Data, RowPitchPixels, DataHeight, CopyPixels);
}

void FMaterialBakingTestAccess::SetReadbackFailureForTests(bool bFail, int32 SuccessfulReadsBeforeFailure)
{
	FMaterialBakingReadback::SetReadbackFailureForTests(bFail, SuccessfulReadsBeforeFailure);
}

#endif // WITH_DEV_AUTOMATION_TESTS
