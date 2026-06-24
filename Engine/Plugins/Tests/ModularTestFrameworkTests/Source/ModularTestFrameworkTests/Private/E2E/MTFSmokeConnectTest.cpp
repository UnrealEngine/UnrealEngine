// Copyright Epic Games, Inc. All Rights Reserved.

#include "MTFSmokeConnectTest.h"

#include "E2E/MTFEnv.h"

void UMTFSmoke_Suite::DeclareTopology(FMTFEnvBuilder& Builder)
{
	Builder.RequireServer();
	Builder.RequireClient();
}

TSubclassOf<UModularTestSuite> UMTFSmoke_ClientServerConnect::GetTestSuite_Implementation() const
{
	return UMTFSmoke_Suite::StaticClass();
}

FString UMTFSmoke_ClientServerConnect::GetTags_Implementation() const
{
	return TEXT("[Smoke]");
}

void UMTFSmoke_ClientServerConnect::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	const bool bConnected = Env->TickUntilRolesReady();
	TEST_REQUIRE_TRUE(TEXT("Server ready and client connected"), bConnected);
}
