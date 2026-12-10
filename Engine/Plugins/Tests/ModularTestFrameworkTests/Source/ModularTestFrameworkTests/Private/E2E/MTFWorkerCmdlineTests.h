// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "E2EAcceptanceTests.h"
#include "ModularTest.h"

#include "MTFWorkerCmdlineTests.generated.h"

// Checks of the prewarmed worker command lines: where the project's extra args go, and how a visible client changes the client line. No workers are started.
UCLASS()
class UMTFWorkerCmdline_ProjectArgsAndVisibleClient : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks that the host's -UDPMESSAGING_TRANSPORT_MULTICAST= reaches the prewarmed and direct worker lines, and that -MTF.E2E.ForwardMessagingArgs=0 stops it. No workers are started.
UCLASS()
class UMTFWorkerCmdline_ForwardedMessagingArgs : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks of the per-role worker frame cap arg: valid caps, 0 for none, and invalid values. No workers are started.
UCLASS()
class UMTFWorkerCmdline_FrameCapArgs : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks of the t.MaxFPS parse a client worker does to find its cap: the last -ini: value, 0 for anything else.
UCLASS()
class UMTFWorkerCmdline_ParseFrameCap : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Client frame cap 30 through the suite's own client args. MultiProcess only; the client is a fresh launch, not a prewarmed worker.
UCLASS()
class UMTFWorkerCmdline_Suite_ClientFrameCap : public UE2EModularTestSuite
{
	GENERATED_BODY()

public:
	virtual void DeclareTopology(FMTFEnvBuilder& Builder) override;
	virtual FString GetExtraClientCmdlineArgs_Implementation(int32 ClientIndex) const override;
	virtual bool ShouldRunByDefault_Implementation() const override;
};

// The client worker keeps its frame cap after engine init, which applies the user's frame rate limit over the launch-line t.MaxFPS:
// t.MaxFPS and the game user settings' frame rate limit both read 30 a few seconds after the join.
UCLASS()
class UMTFWorkerCmdline_E2E_ClientFrameCapHolds : public UMTFAcc_TestBase
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual bool ShouldRunByDefault_Implementation() const override;
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

// Checks of the per-role worker net emulation arg: Pkt* settings become engine args, anything else is skipped with a warning. No workers are started.
UCLASS()
class UMTFWorkerCmdline_NetEmulationArgs : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks that each role's frame cap and net emulation reach only that role's prewarmed and direct worker lines, that none are added by default, and that -MTF.E2E.WorkerEmulationArgs=0 stops them. No workers are started.
UCLASS()
class UMTFWorkerCmdline_WorkerEmulationRoles : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks of the direct-launch server line: map URL, the caller's and project args, the online stack and RHI args, external sessions and cooked binaries. No workers are started.
UCLASS()
class UMTFWorkerCmdline_BuildServerCmdline : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks of the direct-launch client line: map URL, index, the caller's and project args, the online stack and RHI args, external sessions, cooked binaries and a visible client. No workers are started.
UCLASS()
class UMTFWorkerCmdline_BuildClientCmdline : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};

// Checks of the on-demand client line: framework default map, config wait, project args and a visible client. No workers are started.
UCLASS()
class UMTFWorkerCmdline_BuildOnDemandClientCmdline : public UModularTest
{
	GENERATED_BODY()

public:
	void RunTest_Implementation(UModularTestSuite* Suite) override;
};
