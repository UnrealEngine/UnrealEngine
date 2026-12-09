// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MaterialBakingMTFTestBase.h"
#include "MaterialBakingHDRTests.generated.h"

UCLASS(MinimalAPI)
class UMaterialBakingHDROutputModesTest : public UMaterialBakingGPUMTFTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS(MinimalAPI)
class UMaterialBakingHDRProcessingTest : public UMaterialBakingGPUMTFTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS(MinimalAPI)
class UMaterialBakingHDRValidationTest : public UMaterialBakingGPUMTFTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS(MinimalAPI)
class UMaterialBakingDimensionValidationTest : public UMaterialBakingEditorMTFTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS(MinimalAPI)
class UMaterialBakingHDRReadbackFailureRecoveryTest : public UMaterialBakingGPUMTFTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
