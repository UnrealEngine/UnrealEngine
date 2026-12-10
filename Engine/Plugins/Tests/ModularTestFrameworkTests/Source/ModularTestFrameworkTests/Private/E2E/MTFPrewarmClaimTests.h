// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "E2EAcceptanceTests.h"
#include "ModularTest.h"

#include "MTFPrewarmClaimTests.generated.h"

// Pool level checks of which warm slots a suite claims. No workers are started.
UCLASS()
class UMTFPrewarmClaim_MatchingTopology : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFPrewarmClaim_MismatchedTopology : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFPrewarmClaim_ExtraArgsDropIt : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFPrewarmClaim_RenderingPrewarm : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

UCLASS()
class UMTFPrewarmClaim_VisibleClient : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// A frame cap or net emulation arg changes the claim identity, so a warm worker started under other args is never claimed. No workers are started.
UCLASS()
class UMTFPrewarmClaim_WorkerEmulation : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Pool level checks of two warm clients: a two-client suite claims both, a one-client suite claims client 0 only. No workers are started.
UCLASS()
class UMTFPrewarmClaim_TwoWarmClients : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Two clients, MultiProcess only. Listed by a bare run only when the host runs with -MTF.E2E.PrewarmClients=2 or more.
UCLASS()
class UMTFPrewarmClaim_Suite_TwoClients : public UE2EModularTestSuite
{
	GENERATED_BODY()

public:
	virtual void DeclareTopology(FMTFEnvBuilder& Builder) override;
	virtual bool ShouldRunByDefault_Implementation() const override;
};

// Needs the host to run with -MTF.E2E.PrewarmClients=2 (MTF_PREWARM on). One test claims both prewarmed clients: the latest pool claim took two client slots, both clients connect and see a replicated actor.
UCLASS()
class UMTFPrewarmClaim_E2E_TwoWarmClients : public UMTFAcc_TestBase
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};
