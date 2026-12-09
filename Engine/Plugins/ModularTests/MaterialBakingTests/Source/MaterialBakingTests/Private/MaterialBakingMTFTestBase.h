// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ModularTest.h"
#include "MaterialBakingMTFTestBase.generated.h"

UCLASS(Abstract, MinimalAPI)
class UMaterialBakingMTFTestBase : public UModularTest
{
	GENERATED_BODY()

public:
	bool TestTrue(const TCHAR* What, bool bCondition);
	bool TestFalse(const TCHAR* What, bool bCondition);
	bool TestNotNull(const TCHAR* What, const void* Pointer);
	bool TestEqual(const TCHAR* What, int32 Actual, int32 Expected);
	bool TestEqual(const TCHAR* What, float Actual, float Expected, float Tolerance = UE_KINDA_SMALL_NUMBER);

	template <typename TValue>
	bool TestEqual(const TCHAR* What, const TValue& Actual, const TValue& Expected)
	{
		if (Actual == Expected)
		{
			return true;
		}

		AddError(FString::Printf(TEXT("%s: values differ"), What));
		return false;
	}
};

UCLASS(Abstract, MinimalAPI)
class UMaterialBakingEditorMTFTestBase : public UMaterialBakingMTFTestBase
{
	GENERATED_BODY()

public:
	virtual EMTFTestContext GetRequiredContext_Implementation() const override;
};

UCLASS(Abstract, MinimalAPI)
class UMaterialBakingGPUMTFTestBase : public UMaterialBakingEditorMTFTestBase
{
	GENERATED_BODY()

public:
	virtual float GetPhaseTimeout_Implementation() const override;
	virtual bool ShouldSkip_Implementation(FString& OutReason) const override;
};
