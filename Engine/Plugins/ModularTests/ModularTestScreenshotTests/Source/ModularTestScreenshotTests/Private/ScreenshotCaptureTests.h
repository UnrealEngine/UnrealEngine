// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ModularSpec.h"
#include "ModularTest.h"

#include "E2E/MTFE2ETest.h"
#include "E2E/ModularTestE2ESuite.h"

#include "ScreenshotCaptureTests.generated.h"

UCLASS()
class UMTFShot_Suite : public UE2EModularTestSuite
{
	GENERATED_BODY()

public:
	virtual void DeclareTopology(FMTFEnvBuilder& Builder) override;
};

/** No rendering role, so a renderer-less host runs this suite instead of skipping it. */
UCLASS()
class UMTFShot_ComparisonSuite : public UE2EModularTestSuite
{
	GENERATED_BODY()

public:
	virtual void DeclareTopology(FMTFEnvBuilder& Builder) override;
};

UCLASS(Abstract)
class UMTFShot_TestBase : public UMTFE2ETest
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
};

UCLASS()
class UMTFShot_CaptureWritesFile : public UMTFShot_TestBase
{
	GENERATED_BODY()

	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFShot_CaptureIsTheClientViewport : public UMTFShot_TestBase
{
	GENERATED_BODY()

	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFShot_SelfComparisonMatches : public UMTFShot_TestBase
{
	GENERATED_BODY()

	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFShot_MissingApprovedIsNotMatch : public UMTFShot_TestBase
{
	GENERATED_BODY()

	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

/** Without this, an unconditional-match comparator passes every other test here. */
UCLASS()
class UMTFShot_DifferentImagesDoNotMatch : public UMTFShot_TestBase
{
	GENERATED_BODY()

	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

/** Without this, a rendering role added to the comparison suite silently skips the negative control. */
UCLASS()
class UMTFShot_SuiteRendering_Spec : public UModularSpec
{
	GENERATED_BODY()

public:
	virtual void Define() override;
};
