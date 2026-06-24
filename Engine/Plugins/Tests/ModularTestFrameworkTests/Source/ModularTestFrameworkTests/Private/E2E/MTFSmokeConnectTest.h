// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "E2E/MTFE2ETest.h"
#include "E2E/ModularTestE2ESuite.h"

#include "MTFSmokeConnectTest.generated.h"

UCLASS()
class UMTFSmoke_Suite : public UE2EModularTestSuite
{
	GENERATED_BODY()

public:
	virtual void DeclareTopology(FMTFEnvBuilder& Builder) override;
};

UCLASS()
class UMTFSmoke_ClientServerConnect : public UMTFE2ETest
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UModularTestSuite> GetTestSuite_Implementation() const override;
	virtual FString GetTags_Implementation() const override;
	virtual void RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client) override;
};
