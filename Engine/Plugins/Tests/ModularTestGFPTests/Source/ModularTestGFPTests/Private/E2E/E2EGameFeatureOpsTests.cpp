// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "E2EGameFeatureOpsTests.h"

#include "E2E/MTFEnv.h"
#include "E2E/MTFRoles.h"
#include "MTFGameFeatureOps.h"

void UMTFGFP_Suite::DeclareTopology(FMTFEnvBuilder& Builder)
{
	Builder.RequireServer();
	Builder.RequireClient();
}

TSubclassOf<UModularTestSuite> UMTFGFP_OpRoundtrip::GetTestSuite_Implementation() const
{
	return UMTFGFP_Suite::StaticClass();
}

void UMTFGFP_OpRoundtrip::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFGameFeatureServerOps* ServerOps = RequireServerOps<UMTFGameFeatureServerOps>(Server);
	UMTFGameFeatureClientOps* ClientOps = RequireClientOps<UMTFGameFeatureClientOps>(Client);
	if (HasFatalFailure())
	{
		return;
	}

	const FMTFListGameFeaturesResult ServerList = ServerOps->ListGameFeatures();
	TEST_ASSERT_TRUE(TEXT("Server enumerated at least one game feature"), ServerList.Plugins.Num() > 0);

	bool bAnyServerNamed = false;

	for (const FMTFGameFeaturePluginInfo& Entry : ServerList.Plugins)
	{
		if (!Entry.PluginName.IsEmpty())
		{
			bAnyServerNamed = true;
			break;
		}
	}

	TEST_ASSERT_TRUE(TEXT("Server result has at least one non-empty PluginName"), bAnyServerNamed);

	const FMTFListGameFeaturesResult ClientList = ClientOps->ListGameFeatures();
	TEST_ASSERT_TRUE(TEXT("Client enumerated at least one game feature"), ClientList.Plugins.Num() > 0);

	bool bAnyClientNamed = false;

	for (const FMTFGameFeaturePluginInfo& Entry : ClientList.Plugins)
	{
		if (!Entry.PluginName.IsEmpty())
		{
			bAnyClientNamed = true;
			break;
		}
	}

	TEST_ASSERT_TRUE(TEXT("Client result has at least one non-empty PluginName"), bAnyClientNamed);
}
