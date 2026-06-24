// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "E2E/MTFE2ETest.h"
#include "E2EAcceptanceTests.h"

#include "MTFAcc_WaitHelpers.generated.h"

class UMTFEnv;
class UMTFServerRole;
class UMTFClientRole;

UCLASS()
class UMTFAcc_WaitHelpers_WaitForReplication_Succeeds : public UMTFAcc_TestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFAcc_WaitHelpers_WaitForUnreplication_Succeeds : public UMTFAcc_TestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFAcc_WaitHelpers_RefreshHandle_RestoresClearedNetID : public UMTFAcc_TestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};

UCLASS()
class UMTFAcc_WaitHelpers_WaitForReplicationBindAware_Succeeds : public UMTFAcc_TestBase
{
	GENERATED_BODY()

public:
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};
