// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTFPrewarmClaimTests.h"

#include "E2E/MTFBuiltInOps.h"
#include "E2E/MTFE2EWarmPool.h"
#include "E2E/MTFEnv.h"
#include "E2E/MTFRoles.h"
#include "E2E/MTFScopedCommandLine.h"
#include "E2E/MTFWorkerLaunchTestHook.h"
#include "GameFramework/DefaultPawn.h"
#include "IMessageContext.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "ModularTest.h"
#include "ModularTestSuite.h"
#include "MTFTimeoutSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTFPrewarmClaimTests)

#if !UE_BUILD_SHIPPING
namespace
{
	struct FWarmClaimResult
	{
		bool bTryClaimSucceeded = false;
		int32 ClaimedServers = 0;
		TArray<bool> ClaimedClientIndices;
	};

	// Adopts one idle server and clients 0 to ClientCount-1 under PoolIdentity, as prewarmed workers.
	void AdoptWarmWorkers(UE::MTF::E2E::FMTFE2EWarmPool& Pool, const FGuid& PoolIdentity, int32 ClientCount)
	{
		using namespace UE::MTF::E2E;

		// Mirrors the internal NAME_Server / ClientRoleName constants, which live in a private header.
		Pool.AdoptAdvertisedWorker(FName(TEXT("Server")), FMessageAddress::NewAddress(), EWorkerLifetime::Borrowed, PoolIdentity);
		for (int32 ClientIndex = 0; ClientIndex < ClientCount; ++ClientIndex)
		{
			Pool.AdoptAdvertisedWorker(FName(*FString::Printf(TEXT("Client%d"), ClientIndex)), FMessageAddress::NewAddress(), EWorkerLifetime::Borrowed, PoolIdentity);
		}
	}

	// Adopts one idle server and client 0 under PoolIdentity, as a prewarmed pair, then claims for a suite with SuiteIdentity.
	FWarmClaimResult ClaimWarmPair(const FGuid& PoolIdentity, const FGuid& SuiteIdentity)
	{
		using namespace UE::MTF::E2E;

		// Private session guid so real workers advertising on the process-wide one cannot touch this pool.
		FMTFE2EWarmPool Pool(FGuid::NewGuid());
		AdoptWarmWorkers(Pool, PoolIdentity, 1);

		FWarmClaimResult Result;
		Result.bTryClaimSucceeded = Pool.TryClaim(1, 1, SuiteIdentity, Result.ClaimedServers, Result.ClaimedClientIndices);
		return Result;
	}

	bool ClaimedClient0(const FWarmClaimResult& Result)
	{
		return Result.ClaimedClientIndices.IsValidIndex(0) && Result.ClaimedClientIndices[0];
	}
}
#endif

void UMTFPrewarmClaim_MatchingTopology::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FMTFResolvedRoleConfig DefaultServer;
	FMTFResolvedRoleConfig DefaultClient;
	TArray<const FMTFResolvedRoleConfig*> DefaultPair;
	DefaultPair.Add(&DefaultClient);
	DefaultPair.Add(&DefaultClient);

	const FGuid PrewarmIdentity = UE::MTF::E2E::ComputePrewarmClaimIdentity(TArray<int32>());
	const FGuid SuiteIdentity = UE::MTF::E2E::ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);

	const FWarmClaimResult Result = ClaimWarmPair(PrewarmIdentity, SuiteIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim succeeds"), Result.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("the prewarmed server is claimed by a default suite"), Result.ClaimedServers, 1);
	TEST_ASSERT_TRUE(TEXT("the prewarmed client 0 is claimed by a default suite"), ClaimedClient0(Result));

	// Empty extra args fold to the same identity, so they keep the claim.
	const TArray<FString> NoClientArgs = { FString(), FString() };
	const FGuid EmptyArgsIdentity = UE::MTF::E2E::FoldExtraWorkerArgsIntoConfigGuid(SuiteIdentity, FString(), NoClientArgs);
	const FWarmClaimResult EmptyArgsResult = ClaimWarmPair(PrewarmIdentity, EmptyArgsIdentity);
	TEST_ASSERT_EQUAL_INT(TEXT("empty extra args keep the server claim"), EmptyArgsResult.ClaimedServers, 1);
	TEST_ASSERT_TRUE(TEXT("empty extra args keep the client claim"), ClaimedClient0(EmptyArgsResult));
#endif
}

void UMTFPrewarmClaim_MismatchedTopology::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FMTFResolvedRoleConfig DefaultServer;
	FMTFResolvedRoleConfig DefaultClient;
	FMTFResolvedRoleConfig RenderingClient;
	RenderingClient.bRendering = true;

	TArray<const FMTFResolvedRoleConfig*> RenderingAtZero;
	RenderingAtZero.Add(&RenderingClient);
	RenderingAtZero.Add(&DefaultClient);

	const FGuid PrewarmIdentity = UE::MTF::E2E::ComputePrewarmClaimIdentity(TArray<int32>());
	const FGuid RenderingSuiteIdentity = UE::MTF::E2E::ComputeSuiteClaimIdentity(nullptr, DefaultServer, RenderingAtZero);
	TEST_REQUIRE_TRUE(TEXT("a rendering suite has its own identity"), RenderingSuiteIdentity != PrewarmIdentity);

	const FWarmClaimResult Result = ClaimWarmPair(PrewarmIdentity, RenderingSuiteIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim succeeds"), Result.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("a rendering suite does not claim the NullRHI prewarmed server"), Result.ClaimedServers, 0);
	TEST_ASSERT_FALSE(TEXT("a rendering suite does not claim the NullRHI prewarmed client"), ClaimedClient0(Result));
#endif
}

void UMTFPrewarmClaim_ExtraArgsDropIt::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FMTFResolvedRoleConfig DefaultServer;
	FMTFResolvedRoleConfig DefaultClient;
	TArray<const FMTFResolvedRoleConfig*> DefaultPair;
	DefaultPair.Add(&DefaultClient);
	DefaultPair.Add(&DefaultClient);

	const FGuid PrewarmIdentity = UE::MTF::E2E::ComputePrewarmClaimIdentity(TArray<int32>());
	const FGuid SuiteIdentity = UE::MTF::E2E::ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);
	TEST_REQUIRE_TRUE(TEXT("a default suite matches the prewarm identity"), SuiteIdentity == PrewarmIdentity);

	const TArray<FString> ClientArgs = { TEXT("-SomeClientFlag"), FString() };
	const FGuid ClientArgsIdentity = UE::MTF::E2E::FoldExtraWorkerArgsIntoConfigGuid(SuiteIdentity, FString(), ClientArgs);
	const FWarmClaimResult ClientArgsResult = ClaimWarmPair(PrewarmIdentity, ClientArgsIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim with client args succeeds"), ClientArgsResult.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("client args drop the prewarmed server"), ClientArgsResult.ClaimedServers, 0);
	TEST_ASSERT_FALSE(TEXT("client args drop the prewarmed client"), ClaimedClient0(ClientArgsResult));

	const TArray<FString> NoClientArgs = { FString(), FString() };
	const FGuid ServerArgsIdentity = UE::MTF::E2E::FoldExtraWorkerArgsIntoConfigGuid(SuiteIdentity, TEXT("-SomeServerFlag"), NoClientArgs);
	const FWarmClaimResult ServerArgsResult = ClaimWarmPair(PrewarmIdentity, ServerArgsIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim with server args succeeds"), ServerArgsResult.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("server args drop the prewarmed server"), ServerArgsResult.ClaimedServers, 0);
	TEST_ASSERT_FALSE(TEXT("server args drop the prewarmed client"), ClaimedClient0(ServerArgsResult));
#endif
}

void UMTFPrewarmClaim_RenderingPrewarm::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	FMTFResolvedRoleConfig DefaultServer;
	FMTFResolvedRoleConfig DefaultClient;
	FMTFResolvedRoleConfig RenderingClient;
	RenderingClient.bRendering = true;

	TArray<const FMTFResolvedRoleConfig*> DefaultPair;
	DefaultPair.Add(&DefaultClient);
	DefaultPair.Add(&DefaultClient);

	TArray<const FMTFResolvedRoleConfig*> RenderingAtZero;
	RenderingAtZero.Add(&RenderingClient);
	RenderingAtZero.Add(&DefaultClient);

	const FGuid RenderingPrewarmIdentity = UE::MTF::E2E::ComputePrewarmClaimIdentity(TArray<int32>({ 0 }));
	const FGuid RenderingSuiteIdentity = UE::MTF::E2E::ComputeSuiteClaimIdentity(nullptr, DefaultServer, RenderingAtZero);
	const FGuid DefaultSuiteIdentity = UE::MTF::E2E::ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);

	const FWarmClaimResult RenderingResult = ClaimWarmPair(RenderingPrewarmIdentity, RenderingSuiteIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim for the rendering suite succeeds"), RenderingResult.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("a rendering suite claims the rendering prewarmed server"), RenderingResult.ClaimedServers, 1);
	TEST_ASSERT_TRUE(TEXT("a rendering suite claims the rendering prewarmed client 0"), ClaimedClient0(RenderingResult));

	const FWarmClaimResult DefaultResult = ClaimWarmPair(RenderingPrewarmIdentity, DefaultSuiteIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim for the default suite succeeds"), DefaultResult.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("a default suite does not claim the rendering prewarmed server"), DefaultResult.ClaimedServers, 0);
	TEST_ASSERT_FALSE(TEXT("a default suite does not claim the rendering prewarmed client"), ClaimedClient0(DefaultResult));
#endif
}

void UMTFPrewarmClaim_VisibleClient::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	// The hidden identities below can't be computed in a process that already runs with a visible client.
	if (IsVisibleClientRequestedForTest())
	{
		MarkSkipped(TEXT("the host runs with -MTF.E2E.VisibleClient or -MTF.E2E.VisibleClientArgs"));
		return;
	}

	ON_SCOPE_EXIT{ UMTFEnv::SetRequestedBackendOverride(TOptional<EMTFBackend>()); };

	FMTFResolvedRoleConfig DefaultServer;
	FMTFResolvedRoleConfig DefaultClient;
	TArray<const FMTFResolvedRoleConfig*> DefaultPair;
	DefaultPair.Add(&DefaultClient);
	DefaultPair.Add(&DefaultClient);

	const FGuid HiddenPrewarmIdentity = ComputePrewarmClaimIdentity(TArray<int32>());
	const FGuid HiddenSuiteIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);

	FGuid VisiblePrewarmIdentity;
	FGuid VisibleSuiteIdentity;
	{
		const FMTFScopedCommandLine VisibleClient(TEXT("-MTF.E2E.VisibleClient"));
		VisiblePrewarmIdentity = ComputePrewarmClaimIdentity(TArray<int32>());
		VisibleSuiteIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);
	}

	FGuid WindowedSuiteIdentity;
	{
		const FMTFScopedCommandLine WindowedClient(TEXT("-MTF.E2E.VisibleClientArgs=\"-windowed -ResX=1280\""));
		WindowedSuiteIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);
	}

	FGuid OtherWindowedSuiteIdentity;
	{
		const FMTFScopedCommandLine OtherWindowedClient(TEXT("-MTF.E2E.VisibleClientArgs=\"-windowed -ResX=640\""));
		OtherWindowedSuiteIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);
	}

	TEST_ASSERT_TRUE(TEXT("a visible client changes the suite identity"), VisibleSuiteIdentity != HiddenSuiteIdentity);
	TEST_ASSERT_TRUE(TEXT("the visible prewarm stamp equals the visible suite identity"), VisiblePrewarmIdentity == VisibleSuiteIdentity);
	TEST_ASSERT_TRUE(TEXT("visible client args change the suite identity"), WindowedSuiteIdentity != VisibleSuiteIdentity);
	TEST_ASSERT_TRUE(TEXT("other visible client args change the suite identity"), OtherWindowedSuiteIdentity != WindowedSuiteIdentity);

	const FWarmClaimResult VisibleResult = ClaimWarmPair(VisiblePrewarmIdentity, VisibleSuiteIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim for the visible suite succeeds"), VisibleResult.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("a visible suite claims the visible prewarmed server"), VisibleResult.ClaimedServers, 1);
	TEST_ASSERT_TRUE(TEXT("a visible suite claims the visible prewarmed client 0"), ClaimedClient0(VisibleResult));

	const FWarmClaimResult HiddenPoolResult = ClaimWarmPair(HiddenPrewarmIdentity, VisibleSuiteIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim for the visible suite on a hidden pool succeeds"), HiddenPoolResult.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("a visible suite does not claim the hidden prewarmed server"), HiddenPoolResult.ClaimedServers, 0);
	TEST_ASSERT_FALSE(TEXT("a visible suite does not claim the hidden prewarmed client"), ClaimedClient0(HiddenPoolResult));

	const FWarmClaimResult VisiblePoolResult = ClaimWarmPair(VisiblePrewarmIdentity, HiddenSuiteIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim for the hidden suite on a visible pool succeeds"), VisiblePoolResult.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("a hidden suite does not claim the visible prewarmed server"), VisiblePoolResult.ClaimedServers, 0);
	TEST_ASSERT_FALSE(TEXT("a hidden suite does not claim the visible prewarmed client"), ClaimedClient0(VisiblePoolResult));

	// The first -MTF.E2E.WorkerRendering= on the line wins over the =0 added below.
	FString HostWorkerRendering;
	const bool bHostSetsWorkerRendering = FParse::Value(FCommandLine::Get(), TEXT("MTF.E2E.WorkerRendering="), HostWorkerRendering);
	if (bHostSetsWorkerRendering)
	{
		MarkSkipped(TEXT("the host runs with -MTF.E2E.WorkerRendering="));
		return;
	}

	// A visible MultiProcess client counts as rendering over an explicit =0. Whatever the explicit value gives without the visible client is what InProcess keeps.
	bool bExplicitZeroAllowsRendering = false;
	bool bVisibleMultiProcessAllowsRendering = false;
	bool bVisibleInProcessAllowsRendering = false;
	{
		const FMTFScopedCommandLine NoWorkerRendering(TEXT("-MTF.E2E.WorkerRendering=0"));
		bExplicitZeroAllowsRendering = HostAllowsWorkerRendering();

		const FMTFScopedCommandLine VisibleClient(TEXT("-MTF.E2E.VisibleClient"));

		UMTFEnv::SetRequestedBackendOverride(EMTFBackend::MultiProcess);
		bVisibleMultiProcessAllowsRendering = HostAllowsWorkerRendering();

		UMTFEnv::SetRequestedBackendOverride(EMTFBackend::InProcess);
		bVisibleInProcessAllowsRendering = HostAllowsWorkerRendering();
	}

	TEST_ASSERT_TRUE(TEXT("a visible MultiProcess client allows rendering over -MTF.E2E.WorkerRendering=0"), bVisibleMultiProcessAllowsRendering);
	TEST_ASSERT_TRUE(TEXT("a visible client leaves the InProcess rendering decision unchanged"), bVisibleInProcessAllowsRendering == bExplicitZeroAllowsRendering);
#endif
}

void UMTFPrewarmClaim_WorkerEmulation::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	// The identities below assume a host line without these args
	if (HostCommandLineHasWorkerEmulationArgs())
	{
		MarkSkipped(TEXT("the host runs with a -MTF.E2E.<Role>WorkerFrameCap, -MTF.E2E.<Role>WorkerNetEmulation or -MTF.E2E.WorkerEmulationArgs arg"));
		return;
	}

	FMTFResolvedRoleConfig DefaultServer;
	FMTFResolvedRoleConfig DefaultClient;
	TArray<const FMTFResolvedRoleConfig*> DefaultPair;
	DefaultPair.Add(&DefaultClient);
	DefaultPair.Add(&DefaultClient);

	const FGuid PlainPrewarmIdentity = ComputePrewarmClaimIdentity(TArray<int32>());
	const FGuid PlainSuiteIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);
	TEST_REQUIRE_TRUE(TEXT("without emulation args a default suite matches the prewarm identity"), PlainSuiteIdentity == PlainPrewarmIdentity);

	FGuid CappedPrewarmIdentity;
	FGuid CappedSuiteIdentity;
	{
		const FMTFScopedCommandLine ClientCap(TEXT("-MTF.E2E.ClientWorkerFrameCap=30"));
		CappedPrewarmIdentity = ComputePrewarmClaimIdentity(TArray<int32>());
		CappedSuiteIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);
	}

	FGuid OtherCapSuiteIdentity;
	{
		const FMTFScopedCommandLine ClientCap(TEXT("-MTF.E2E.ClientWorkerFrameCap=60"));
		OtherCapSuiteIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);
	}

	FGuid ServerLossSuiteIdentity;
	{
		const FMTFScopedCommandLine ServerLoss(TEXT("-MTF.E2E.ServerWorkerNetEmulation=\"PktLoss=5\""));
		ServerLossSuiteIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);
	}

	FGuid ClientLossSuiteIdentity;
	{
		const FMTFScopedCommandLine ClientLoss(TEXT("-MTF.E2E.ClientWorkerNetEmulation=\"PktLoss=5\""));
		ClientLossSuiteIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);
	}

	FGuid KilledSuiteIdentity;
	{
		const FMTFScopedCommandLine KillSwitch(TEXT("-MTF.E2E.WorkerEmulationArgs=0 -MTF.E2E.ClientWorkerFrameCap=30"));
		KilledSuiteIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);
	}

	TEST_ASSERT_TRUE(TEXT("a frame cap changes the suite identity"), CappedSuiteIdentity != PlainSuiteIdentity);
	TEST_ASSERT_TRUE(TEXT("the capped prewarm stamp equals the capped suite identity"), CappedPrewarmIdentity == CappedSuiteIdentity);
	TEST_ASSERT_TRUE(TEXT("another frame cap changes the suite identity"), OtherCapSuiteIdentity != CappedSuiteIdentity);
	TEST_ASSERT_TRUE(TEXT("a server net emulation changes the suite identity"), ServerLossSuiteIdentity != PlainSuiteIdentity);
	TEST_ASSERT_TRUE(TEXT("the same setting on the server and on a client gives other identities"), ServerLossSuiteIdentity != ClientLossSuiteIdentity);
	TEST_ASSERT_TRUE(TEXT("the kill switch gives back the plain identity"), KilledSuiteIdentity == PlainSuiteIdentity);

	const FWarmClaimResult CappedResult = ClaimWarmPair(CappedPrewarmIdentity, CappedSuiteIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim for the capped suite succeeds"), CappedResult.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("a capped suite claims the capped prewarmed server"), CappedResult.ClaimedServers, 1);
	TEST_ASSERT_TRUE(TEXT("a capped suite claims the capped prewarmed client 0"), ClaimedClient0(CappedResult));

	const FWarmClaimResult PlainOnCappedResult = ClaimWarmPair(CappedPrewarmIdentity, PlainSuiteIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim for the plain suite on a capped pool succeeds"), PlainOnCappedResult.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("a plain suite does not claim the capped prewarmed server"), PlainOnCappedResult.ClaimedServers, 0);
	TEST_ASSERT_FALSE(TEXT("a plain suite does not claim the capped prewarmed client"), ClaimedClient0(PlainOnCappedResult));

	const FWarmClaimResult CappedOnPlainResult = ClaimWarmPair(PlainPrewarmIdentity, CappedSuiteIdentity);
	TEST_REQUIRE_TRUE(TEXT("TryClaim for the capped suite on a plain pool succeeds"), CappedOnPlainResult.bTryClaimSucceeded);
	TEST_ASSERT_EQUAL_INT(TEXT("a capped suite does not claim the plain prewarmed server"), CappedOnPlainResult.ClaimedServers, 0);
	TEST_ASSERT_FALSE(TEXT("a capped suite does not claim the plain prewarmed client"), ClaimedClient0(CappedOnPlainResult));
#endif
}

void UMTFPrewarmClaim_TwoWarmClients::RunTest_Implementation(UModularTestSuite* Suite)
{
#if !UE_BUILD_SHIPPING
	using namespace UE::MTF::E2E;

	FMTFResolvedRoleConfig DefaultServer;
	FMTFResolvedRoleConfig DefaultClient;
	TArray<const FMTFResolvedRoleConfig*> DefaultPair;
	DefaultPair.Add(&DefaultClient);
	DefaultPair.Add(&DefaultClient);

	const FGuid PrewarmIdentity = ComputePrewarmClaimIdentity(TArray<int32>());
	const FGuid SuiteIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, DefaultPair);
	TEST_REQUIRE_TRUE(TEXT("a default suite matches the prewarm identity"), SuiteIdentity == PrewarmIdentity);

	// Private session guid so real workers advertising on the process-wide one cannot touch these pools.
	{
		FMTFE2EWarmPool Pool(FGuid::NewGuid());
		AdoptWarmWorkers(Pool, PrewarmIdentity, 2);

		int32 ClaimedServers = 0;
		TArray<bool> ClaimedClients;
		TEST_REQUIRE_TRUE(TEXT("TryClaim for two clients succeeds"), Pool.TryClaim(1, 2, SuiteIdentity, ClaimedServers, ClaimedClients));
		TEST_ASSERT_EQUAL_INT(TEXT("the warm server is claimed"), ClaimedServers, 1);
		TEST_REQUIRE_TRUE(TEXT("one entry per required client"), ClaimedClients.Num() == 2);
		TEST_ASSERT_TRUE(TEXT("warm client 0 is claimed by a two-client suite"), ClaimedClients[0]);
		TEST_ASSERT_TRUE(TEXT("warm client 1 is claimed by a two-client suite"), ClaimedClients[1]);
		TEST_ASSERT_EQUAL_INT(TEXT("the pool reports two claimed clients"), Pool.GetLastClaimedClientCountForTest(), 2);
	}

	// A suite that needs only one client takes client 0 and leaves client 1 warm
	{
		FMTFE2EWarmPool Pool(FGuid::NewGuid());
		AdoptWarmWorkers(Pool, PrewarmIdentity, 2);

		TArray<const FMTFResolvedRoleConfig*> SingleClient;
		SingleClient.Add(&DefaultClient);
		const FGuid SingleClientIdentity = ComputeSuiteClaimIdentity(nullptr, DefaultServer, SingleClient);
		TEST_REQUIRE_TRUE(TEXT("a one-client default suite matches the prewarm identity"), SingleClientIdentity == PrewarmIdentity);

		int32 ClaimedServers = 0;
		TArray<bool> ClaimedClients;
		TEST_REQUIRE_TRUE(TEXT("TryClaim for one client succeeds"), Pool.TryClaim(1, 1, SingleClientIdentity, ClaimedServers, ClaimedClients));
		TEST_ASSERT_EQUAL_INT(TEXT("the warm server is claimed by a one-client suite"), ClaimedServers, 1);
		TEST_REQUIRE_TRUE(TEXT("one entry for the one required client"), ClaimedClients.Num() == 1);
		TEST_ASSERT_TRUE(TEXT("warm client 0 is claimed by a one-client suite"), ClaimedClients[0]);
		TEST_ASSERT_EQUAL_INT(TEXT("the pool reports one claimed client"), Pool.GetLastClaimedClientCountForTest(), 1);
	}

	// Only one warm client: the second is left to be spawned
	{
		FMTFE2EWarmPool Pool(FGuid::NewGuid());
		AdoptWarmWorkers(Pool, PrewarmIdentity, 1);

		int32 ClaimedServers = 0;
		TArray<bool> ClaimedClients;
		TEST_REQUIRE_TRUE(TEXT("TryClaim for two clients on a one-client pool succeeds"), Pool.TryClaim(1, 2, SuiteIdentity, ClaimedServers, ClaimedClients));
		TEST_REQUIRE_TRUE(TEXT("one entry per required client on a one-client pool"), ClaimedClients.Num() == 2);
		TEST_ASSERT_TRUE(TEXT("warm client 0 is claimed on a one-client pool"), ClaimedClients[0]);
		TEST_ASSERT_FALSE(TEXT("client 1 is not warm on a one-client pool"), ClaimedClients[1]);
		TEST_ASSERT_EQUAL_INT(TEXT("the pool reports one claimed client on a one-client pool"), Pool.GetLastClaimedClientCountForTest(), 1);
	}
#endif
}

#if !UE_BUILD_SHIPPING
namespace
{
	// -MTF.E2E.PrewarmClients=<N> on the host line, or 1 (the default) without it; capped like the pool does
	int32 HostPrewarmClients()
	{
		FString Value;
		if (!FParse::Value(FCommandLine::Get(), TEXT("MTF.E2E.PrewarmClients="), Value))
		{
			return 1;
		}

		return UE::MTF::E2E::ParsePrewarmClientCountForTest(Value, UMTFTimeoutSettings::Get()->MaxConcurrentWarmAdditionalClients);
	}

	// A host flag that keeps the prewarmed clients from being claimed as they are: a rendering prewarm changes the claim identity, and without the pool nothing is prewarmed
	bool HostFlagBlocksTwoWarmClaim()
	{
		FString IgnoredValue;
		return FParse::Value(FCommandLine::Get(), TEXT("MTF.E2E.PrewarmRenderingClients="), IgnoredValue) || FParse::Param(FCommandLine::Get(), TEXT("MTF.E2E.DisablePrewarmPool"));
	}
}
#endif

void UMTFPrewarmClaim_Suite_TwoClients::DeclareTopology(FMTFEnvBuilder& Builder)
{
	Builder.RequireServer();
	Builder.RequireClients(2);
	Builder.RequireBackend(EMTFBackend::MultiProcess);
}

bool UMTFPrewarmClaim_Suite_TwoClients::ShouldRunByDefault_Implementation() const
{
#if !UE_BUILD_SHIPPING
	return HostPrewarmClients() >= 2;
#else
	return false;
#endif
}

TSubclassOf<UModularTestSuite> UMTFPrewarmClaim_E2E_TwoWarmClients::GetTestSuite_Implementation() const
{
	return UMTFPrewarmClaim_Suite_TwoClients::StaticClass();
}

void UMTFPrewarmClaim_E2E_TwoWarmClients::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
#if !UE_BUILD_SHIPPING
	if (HostPrewarmClients() < 2)
	{
		MarkSkipped(TEXT("the host runs without -MTF.E2E.PrewarmClients=2 or more, so only client 0 is prewarmed"));
		return;
	}

	TEST_REQUIRE_TRUE(TEXT("two clients staged"), Env->GetClientCount() == 2);

	const UE::MTF::E2E::FMTFE2EWarmPool* Pool = FModularTestFrameworkModule::GetPool();
	TEST_REQUIRE_TRUE(TEXT("the warm pool exists"), Pool != nullptr);
	// The claim takes both clients only from slots stamped with this suite's identity; another suite that ran first with a different identity, or a host flag, leaves them out
	if (Pool->GetLastClaimedClientCountForTest() < 2)
	{
		MarkSkipped(HostFlagBlocksTwoWarmClaim()
			? TEXT("a host flag (-MTF.E2E.PrewarmRenderingClients or -MTF.E2E.DisablePrewarmPool) keeps the prewarmed clients from being claimed")
			: TEXT("the claim did not take both prewarmed clients: an earlier suite with another identity dropped the slots"));
		return;
	}

	UMTFClientRole* Client1 = Env->GetClient(1);
	TEST_REQUIRE_TRUE(TEXT("client 1 exists"), Client1 != nullptr);

	UMTFBuiltInServerOps* ServerOps = RequireServerOps<UMTFBuiltInServerOps>(Server);
	UMTFBuiltInClientOps* Client0Ops = RequireClientOps<UMTFBuiltInClientOps>(Client);
	UMTFBuiltInClientOps* Client1Ops = RequireClientOps<UMTFBuiltInClientOps>(Client1);
	if (HasFatalFailure())
	{
		return;
	}

	const bool bBothConnected = Env->TickUntil(TEXT("server sees 2 connected clients"), [ServerOps]{ return ServerOps->GetConnectedClientCount() == 2; });
	TEST_REQUIRE_TRUE(TEXT("the server sees both prewarmed clients connected"), bBothConnected);

	FActorHandle Pawn = ServerOps->SpawnActor(ADefaultPawn::StaticClass(), FTransform(FVector(400.0f, 500.0f, 600.0f)));
	TEST_REQUIRE_TRUE(TEXT("the server spawned a pawn"), Pawn.IsValid());

	const bool bBothReplicated = Env->TickUntil(TEXT("pawn replicated to both clients"), [Client0Ops, Client1Ops, &Pawn]{ return Client0Ops->HasReplicated(Pawn) && Client1Ops->HasReplicated(Pawn); });
	TEST_ASSERT_TRUE(TEXT("the pawn replicated to both prewarmed clients"), bBothReplicated);
#else
	MarkSkipped(TEXT("the pool seam is not built in shipping"));
#endif
}
