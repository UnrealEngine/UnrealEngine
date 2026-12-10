// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Misc/ScopeLock.h"
#include "AutoRTFM.h"
#include "Components/BoxComponent.h"
#include "Engine/Level.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Streaming/LevelTextureManager.h"
#include "Streaming/SimpleStreamableAssetManager.h"
#include "Streaming/StreamingManagerTexture.h"

// Only this dev-test fixture can replace the owner's level list and access mutable
// static instances. DestroyActor still notifies the real global streaming owner.
class FScopedAutoRTFMStreamingActorDeletionFixture
{
public:
	FScopedAutoRTFMStreamingActorDeletionFixture(FRenderAssetStreamingManager& InOwner, ULevel* Level)
		: Owner(InOwner), Lock(Owner.CriticalSection), LevelManager(Level, Worker.GetTask())
	{
		check(IsInGameThread() && !AutoRTFM::IsClosed());
		check(!Owner.LevelRenderAssetManagersLock);
		Swap(SavedLevelManagers, Owner.LevelRenderAssetManagers);
		Owner.LevelRenderAssetManagers.Add(&LevelManager);
	}

	~FScopedAutoRTFMStreamingActorDeletionFixture()
	{
		Worker.EnsureCompletion();
		LevelManager.SyncStaticInstances();
		LevelManager.Remove(nullptr);
		Owner.LevelRenderAssetManagers.Reset();
		Swap(SavedLevelManagers, Owner.LevelRenderAssetManagers);
	}

	FStaticRenderAssetInstanceManager& Instances() { return LevelManager.StaticInstances; }

	void Refresh()
	{
		check(!AutoRTFM::IsClosed());
		Instances().Refresh(1.f);
		Worker.StartBackgroundTask();
		Worker.EnsureCompletion();
		// Worker completion leaves SyncPending, not Done. Only the owner retry
		// (or explicit cleanup) can synchronize results; no timing/sleep race.
	}

private:
	FRenderAssetStreamingManager& Owner;
	UE::TScopeLock<FTransactionallySafeCriticalSection> Lock;
	RenderAssetInstanceTask::FDoWorkAsyncTask Worker;
	FLevelRenderAssetManager LevelManager;
	TArray<FLevelRenderAssetManager*> SavedLevelManagers;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoRTFMStreamingActorDeletionTest,
	"System.Engine.Streaming.AutoRTFM.ActorDeletion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::EngineFilter)

bool FAutoRTFMStreamingActorDeletionTest::RunTest(const FString& Parameters)
{
	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		return true;
	}
	if (!TestFalse(TEXT("Legacy streaming path is active"), FSimpleStreamableAssetManager::IsEnabled()))
	{
		return false;
	}

	// Forced runtime retries would obscure the exact count being tested. Restore
	// the global setting even on a failed fixture assertion.
	const auto PreviousRetry = AutoRTFM::ForTheRuntime::GetRetryTransaction();
	AutoRTFM::ForTheRuntime::SetRetryTransaction(AutoRTFM::ForTheRuntime::NoRetry);
	ON_SCOPE_EXIT { AutoRTFM::ForTheRuntime::SetRetryTransaction(PreviousRetry); };

	// NullRHI commandlet harnesses have no default texture-streaming manager.
	// Register a production owner with the actual notification collection in
	// that case, rather than calling NotifyActorDestroyed or the retry directly.
	TUniquePtr<FRenderAssetStreamingManager> RegisteredOwner;
	const auto PreviousFlushStreamingFunc = GFlushStreamingFunc;
	if (!IStreamingManager::Get().IsTextureStreamingEnabled())
	{
		RegisteredOwner = MakeUnique<FRenderAssetStreamingManager>();
		IStreamingManager::Get().AddStreamingManager(RegisteredOwner.Get());
	}
	ON_SCOPE_EXIT
	{
		if (RegisteredOwner)
		{
			RegisteredOwner->FlushAsyncStreamingWork();
			IStreamingManager::Get().RemoveStreamingManager(RegisteredOwner.Get());
			RegisteredOwner.Reset();
			GFlushStreamingFunc = PreviousFlushStreamingFunc;
		}
	};
	auto& Owner = RegisteredOwner ? *RegisteredOwner : static_cast<FRenderAssetStreamingManager&>(IStreamingManager::Get().GetRenderAssetStreamingManager());
	for (int32 Case = 0; Case != 3; ++Case)
	{
		const bool bComponentless = Case == 2;
		const bool bAlreadyDone = Case == 1;
		const FString CaseName = bComponentless ? TEXT("Componentless pending") : bAlreadyDone ? TEXT("Primitive already done") : TEXT("Primitive pending");
		UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false);
		if (!TestNotNull(CaseName + TEXT(": world"), World)) { return false; }
		ON_SCOPE_EXIT { World->DestroyWorld(false); };

		AActor* PrimitiveActor = World->SpawnActor<AActor>();
		if (!TestNotNull(CaseName + TEXT(": primitive actor"), PrimitiveActor)) { return false; }
		UBoxComponent* Component = NewObject<UBoxComponent>(PrimitiveActor);
		Component->SetMobility(EComponentMobility::Static);
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		PrimitiveActor->AddInstanceComponent(Component);
		PrimitiveActor->SetRootComponent(Component);
		Component->RegisterComponent();
		AActor* DeletedActor = bComponentless ? World->SpawnActor<AActor>() : PrimitiveActor;
		if (!TestNotNull(CaseName + TEXT(": deleted actor"), DeletedActor)) { return false; }

		// Quiesce all existing owner work BEFORE replacing its list. The fixture's
		// worker is separate, so no unrelated level can sync it or add retries.
		Owner.FlushAsyncStreamingWork();
		FScopedAutoRTFMStreamingActorDeletionFixture Fixture(Owner, World->PersistentLevel);
		auto& Instances = Fixture.Instances();

		// Use the production pre-add payload path with a real registered primitive,
		// its actual bounds, and an in-memory asset (no content/editor dependency).
		TArray<FRenderAssetInstanceState::FPreAddComponentPayload> Payloads;
		auto& Payload = Payloads.AddDefaulted_GetRef();
		Payload.Component = Component->GetPrimitiveComponentInterface();
		Payload.Result = EAddComponentResult::Success;
		auto& Bounds = Payload.Bounds.Emplace_GetRef(Component->Bounds, 0, false, Component->Bounds.Origin, 0.f, 0.f, FLT_MAX);
		Bounds.RenderAssets.Emplace(NewObject<UTexture2D>(World), 1.f);
		bool bAddFailed = false;
		Instances.Add(Payloads, [&](const auto&, EAddComponentResult) { bAddFailed = true; });
		if (!TestFalse(CaseName + TEXT(": static instance added"), bAddFailed)) { return false; }
		if (!TestTrue(CaseName + TEXT(": real primitive referenced"), Instances.IsReferenced(Payload.Component))) { return false; }
		Component->SetAttachedToStreamingManagerAsStatic(true);

		// Creating the view resets DirtyIndex to zero. With real bounds present,
		// Refresh cannot silently do nothing (DirtyIndex < NumBounds).
		const FRenderAssetInstanceView* View = Instances.GetAsyncView(true);
		if (!TestTrue(CaseName + TEXT(": real static bounds"), View && View->NumBounds4() > 0)) { return false; }
		Fixture.Refresh();
		if (!TestFalse(CaseName + TEXT(": refresh outstanding before transaction"), Instances.AreTasksDone())) { return false; }
		if (bAlreadyDone)
		{
			Instances.Sync();
			if (!TestTrue(CaseName + TEXT(": explicitly synchronized before transaction"), Instances.AreTasksDone())) { return false; }
		}

		int32 Attempts = 0;
		bool bDestroyed = false;
		const auto Result = AutoRTFM::Transact([&]
		{
			AutoRTFM::Open([&] { ++Attempts; }); // Survive rollback.
			bDestroyed = World->DestroyActor(DeletedActor);
		});
		TestTrue(CaseName + TEXT(": committed"), Result == AutoRTFM::ETransactionResult::Committed);
		TestTrue(CaseName + TEXT(": DestroyActor succeeded"), bDestroyed);
		TestEqual(CaseName + TEXT(": exact transaction attempts"), Attempts, (!bAlreadyDone && !bComponentless) ? 2 : 1);
		TestEqual(CaseName + TEXT(": tasks synchronized only for primitive deletion"), Instances.AreTasksDone(), !bComponentless);
		TestEqual(CaseName + TEXT(": static reference survives only unrelated deletion"), Instances.IsReferenced(Payload.Component), bComponentless);
		TestFalse(CaseName + TEXT(": actor removed from world"), World->PersistentLevel->Actors.Contains(DeletedActor));
		if (bComponentless)
		{
			TestTrue(CaseName + TEXT(": unrelated primitive survives"), IsValid(PrimitiveActor) && !PrimitiveActor->IsActorBeingDestroyed());
			Instances.Sync();
			TestTrue(CaseName + TEXT(": explicit cleanup synchronizes unrelated work"), Instances.AreTasksDone());
		}
		// Fixture drains/detaches then restores the original owner list before
		// World destruction, including when an assertion returned early above.
	}
	return true;
}

#endif
