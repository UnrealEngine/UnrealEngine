// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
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

	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};
