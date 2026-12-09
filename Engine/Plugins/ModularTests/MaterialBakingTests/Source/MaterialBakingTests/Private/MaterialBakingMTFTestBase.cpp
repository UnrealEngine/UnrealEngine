// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MaterialBakingMTFTestBase.h"

#include "Misc/App.h"
#include "RHI.h"

bool UMaterialBakingMTFTestBase::TestTrue(const TCHAR* What, bool bCondition)
{
	if (!bCondition)
	{
		AddError(FString(What));
	}
	return bCondition;
}

bool UMaterialBakingMTFTestBase::TestFalse(const TCHAR* What, bool bCondition)
{
	return TestTrue(What, !bCondition);
}

bool UMaterialBakingMTFTestBase::TestNotNull(const TCHAR* What, const void* Pointer)
{
	return TestTrue(What, Pointer != nullptr);
}

bool UMaterialBakingMTFTestBase::TestEqual(const TCHAR* What, int32 Actual, int32 Expected)
{
	if (Actual == Expected)
	{
		return true;
	}

	AddError(FString::Printf(TEXT("%s: actual %d, expected %d"), What, Actual, Expected));
	return false;
}

bool UMaterialBakingMTFTestBase::TestEqual(const TCHAR* What, float Actual, float Expected, float Tolerance)
{
	if (FMath::IsNearlyEqual(Actual, Expected, Tolerance))
	{
		return true;
	}

	AddError(FString::Printf(TEXT("%s: actual %g, expected %g (tolerance %g)"), What, Actual, Expected, Tolerance));
	return false;
}

EMTFTestContext UMaterialBakingEditorMTFTestBase::GetRequiredContext_Implementation() const
{
	return EMTFTestContext::Editor;
}

float UMaterialBakingGPUMTFTestBase::GetPhaseTimeout_Implementation() const
{
	return 180.0f;
}

bool UMaterialBakingGPUMTFTestBase::ShouldSkip_Implementation(FString& OutReason) const
{
	if (GUsingNullRHI)
	{
		OutReason = TEXT("Material baking GPU tests require a non-null RHI.");
		return true;
	}
	if (!FApp::CanEverRender())
	{
		OutReason = TEXT("Material baking GPU tests require a rendering-capable process.");
		return true;
	}
	return false;
}
