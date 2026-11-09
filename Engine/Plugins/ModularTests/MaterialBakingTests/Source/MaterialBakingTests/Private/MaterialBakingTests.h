// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MaterialBakingMTFTestBase.h"
#include "MaterialBakingTests.generated.h"

UCLASS(MinimalAPI)
class UMaterialBakingReadbackArrayTest : public UMaterialBakingMTFTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS(MinimalAPI)
class UMaterialBakingReadbackMappingTest : public UMaterialBakingMTFTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS(MinimalAPI)
class UMaterialBakingFloatShrinkingTest : public UMaterialBakingMTFTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS(MinimalAPI)
class UMaterialBakingBorderSmearingTest : public UMaterialBakingMTFTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS(MinimalAPI)
class UMaterialBakingHDRFloatSmearSentinelCollisionTest : public UMaterialBakingMTFTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS(MinimalAPI)
class UMaterialBakingLegacyOutputTest : public UMaterialBakingGPUMTFTestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_Implementation(UModularTestSuite* Suite) override;
};
