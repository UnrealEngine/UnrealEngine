// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AutoRTFM.h"
#include "Async/TransactionallySafeMutex.h"
#include "Engine/World.h"
#include "PathTracing.h"
#include "PathTracingOutputInvalidateReason.h"
#include "RHI.h"
#include "ScenePrivate.h"

#include <type_traits>

// FScene::InvalidatePathTracedOutput() is reachable from within an AutoRTFM transaction.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoRTFMPathTracingInvalidationTest, "AutoRTFM + FScene InvalidatePathTracedOutput", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext)

bool FAutoRTFMPathTracingInvalidationTest::RunTest(const FString& Parameters)
{
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		ExecutionInfo.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("SKIPPED 'FAutoRTFMPathTracingInvalidationTest' test. AutoRTFM disabled.")));
		return true;
	}

	if (!GIsRHIInitialized || (GDynamicRHI == nullptr))
	{
		ExecutionInfo.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("SKIPPED 'FAutoRTFMPathTracingInvalidationTest' test. An RHI (the NullRHI suffices) is required to create an FScene.")));
		return true;
	}

	// Create a minimal world, skipping UWorld's own scene creation: in a commandlet (or under the
	// NullRHI) FRendererModule::AllocateScene() would hand us the FNullScene stub, whose
	// InvalidatePathTracedOutput() override is an empty no-op. Instead we construct the real
	// FScene ourselves, which we can do because this test compiles as part of the Renderer module.
	UWorld* const World = NewObject<UWorld>();
	World->InitializeNewWorld(UWorld::InitializationValues()
		.InitializeScenes(false)
		.CreateNavigation(false)
		.CreateAISystem(false)
		.ShouldSimulatePhysics(false));

	FScene* const Scene = new FScene(World, /* bInRequiresHitProxies */ false, /* bInIsEditorScene */ false, /* bCreateFXSystem */ false);

	// FScene's constructor installs itself as the world's scene.
	TestTrueExpr(World->Scene == Scene);

	FPathTracingSceneExtension& PathTracingExtension = Scene->GetExtension<FPathTracingSceneExtension>();
	auto ReadCounter = [&] AUTORTFM_ENABLE () -> uint32
	{
		return PathTracingExtension.GetInvalidationCounter();
	};

	// The number of increments expected from each invalidation reason (computed in the open).
	// Invalidation only increments the counter when RHI_RAYTRACING.
#if RHI_RAYTRACING
	const uint32 UncategorizedDelta = PathTracing::IsOutputInvalidateAllowed(PathTracing::EInvalidateReason::Uncategorized) ? 1 : 0;
	const uint32 UpdateMaterialParameterDelta = PathTracing::IsOutputInvalidateAllowed(PathTracing::EInvalidateReason::UpdateMaterialParameter) ? 1 : 0;
#else
	const uint32 UncategorizedDelta = 0;
	const uint32 UpdateMaterialParameterDelta = 0;
#endif

	const uint32 InitialCount = ReadCounter();

	// Invalidating in a committed transaction must increment the counter, with the write visible
	// both inside the transaction and after the commit, and must leave the mutex unlocked.
	uint32 CounterInsideTransaction = ~0u;
	AutoRTFM::ETransactionResult Result = AutoRTFM::Transact([&]
	{
		World->Scene->InvalidatePathTracedOutput(PathTracing::EInvalidateReason::Uncategorized);
		CounterInsideTransaction = ReadCounter();
	});
	TestTrueExpr(AutoRTFM::ETransactionResult::Committed == Result);
	TestFalseExpr(PathTracingExtension.InvalidationMutex.IsLocked());
	TestTrueExpr((InitialCount + UncategorizedDelta) == CounterInsideTransaction);
	TestTrueExpr((InitialCount + UncategorizedDelta) == ReadCounter());

	// Invalidating in an aborted transaction must roll the counter back and leave the mutex
	// unlocked.
	Result = AutoRTFM::Transact([&]
	{
		World->Scene->InvalidatePathTracedOutput(PathTracing::EInvalidateReason::Uncategorized);
		AutoRTFM::AbortTransaction();
	});
	TestTrueExpr(AutoRTFM::ETransactionResult::AbortedByRequest == Result);
	TestFalseExpr(PathTracingExtension.InvalidationMutex.IsLocked());
	TestTrueExpr((InitialCount + UncategorizedDelta) == ReadCounter());

	// UpdateMaterialParameter consults a console variable before invalidating; that read must
	// also be transactionally safe.
	Result = AutoRTFM::Transact([&]
	{
		World->Scene->InvalidatePathTracedOutput(PathTracing::EInvalidateReason::UpdateMaterialParameter);
	});
	TestTrueExpr(AutoRTFM::ETransactionResult::Committed == Result);
	TestFalseExpr(PathTracingExtension.InvalidationMutex.IsLocked());
	TestTrueExpr((InitialCount + UncategorizedDelta + UpdateMaterialParameterDelta) == ReadCounter());

	// Invalidating outside a transaction (the common case) must still work as before.
	World->Scene->InvalidatePathTracedOutput(PathTracing::EInvalidateReason::Uncategorized);
	TestFalseExpr(PathTracingExtension.InvalidationMutex.IsLocked());
	TestTrueExpr((InitialCount + 2 * UncategorizedDelta + UpdateMaterialParameterDelta) == ReadCounter());

	// Tear down. UWorld only releases its scene when garbage collected (UWorld::FinishDestroy) or
	// via the private ReleaseScene(), so do the equivalent explicitly to destroy the scene
	// deterministically. Release() deletes the scene inline as there is no rendering thread.
	World->CleanupWorld();
	World->Scene->Release();
	World->Scene = nullptr;

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
