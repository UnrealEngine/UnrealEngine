// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/Count.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Engine/Engine.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/SpectatorPawn.h"
#include "Misc/AutomationTest.h"
#include "ReplicationGraph.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

extern int32 CVar_RepGraph_TrackClassReplication;

BEGIN_DEFINE_SPEC(FReplicationGraphClassSettingsSpec, "System.Networking.ReplicationGraph.ClassSettings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UReplicationGraph> Graph;
	TUniquePtr<FScopedScriptExceptionCapture> ExceptionCapture;
	UWorld* World = nullptr;
	APawn* Pawn = nullptr;
	UNetReplicationGraphConnection* ViewerConnection = nullptr;
	UNetReplicationGraphConnection* OtherConnection = nullptr;

	int32 CountCellsHolding(const UReplicationGraphNode_GridSpatialization2D& GridNode) const;

	/** Stands in for a Blueprint class that a test can unload by marking it as garbage. */
	static UClass* NewTransientActorClass()
	{
		UClass* Class = NewObject<UClass>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UClass::StaticClass(), TEXT("ReplicationGraphTestActorClass")), RF_Transient);
		Class->SetSuperStruct(APawn::StaticClass());
		return Class;
	}

	void TestNoException()
	{
		TestTrue(FString::Printf(TEXT("No script error (got '%s')"), *ExceptionCapture->GetCapturedMessage()), ExceptionCapture->GetCapturedMessage().IsEmpty());
	}

	void ResetCapturedException()
	{
		ExceptionCapture.Reset();
		ExceptionCapture = MakeUnique<FScopedScriptExceptionCapture>();
	}

	void TestExceptionContains(const TCHAR* Expected)
	{
		TestTrue(FString::Printf(TEXT("Script error contains '%s' (got '%s')"), Expected, *ExceptionCapture->GetCapturedMessage()), ExceptionCapture->GetCapturedMessage().Contains(Expected));
	}
END_DEFINE_SPEC(FReplicationGraphClassSettingsSpec)

void FReplicationGraphClassSettingsSpec::Define()
{
	BeforeEach([this]()
	{
		Graph.Reset(NewObject<UReplicationGraph>(GetTransientPackage()));
		ExceptionCapture = MakeUnique<FScopedScriptExceptionCapture>();
	});

	AfterEach([this]()
	{
		ExceptionCapture.Reset();
		Graph.Reset();
	});

	Describe(TEXT("Cull distance"), [this]()
	{
		It(TEXT("reads back the value set for a class, and derived classes without their own settings inherit it"), [this]()
		{
			float PawnCullDistance = 0.f;
			float DefaultPawnCullDistance = 0.f;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, &PawnCullDistance, &DefaultPawnCullDistance]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 5000.f);
				PawnCullDistance = Graph->GetClassCullDistance(APawn::StaticClass());
				DefaultPawnCullDistance = Graph->GetClassCullDistance(ADefaultPawn::StaticClass());
			});
			TestNoException();
			TestEqual(TEXT("Pawn cull distance"), PawnCullDistance, 5000.f);
			TestEqual(TEXT("DefaultPawn cull distance"), DefaultPawnCullDistance, 5000.f);
		});

		It(TEXT("reading a derived class does not stop it from following later changes to its parent"), [this]()
		{
			float DefaultPawnCullDistance = 0.f;
			int32 DefaultPawnPeriodFrame = 0;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, &DefaultPawnCullDistance, &DefaultPawnPeriodFrame]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 5000.f);
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 3);
				Graph->GetClassCullDistance(ADefaultPawn::StaticClass());
				Graph->GetClassReplicationPeriodFrame(ADefaultPawn::StaticClass());
				Graph->SetClassCullDistance(APawn::StaticClass(), 7000.f);
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 4);
				DefaultPawnCullDistance = Graph->GetClassCullDistance(ADefaultPawn::StaticClass());
				DefaultPawnPeriodFrame = Graph->GetClassReplicationPeriodFrame(ADefaultPawn::StaticClass());
			});
			TestNoException();
			TestEqual(TEXT("DefaultPawn cull distance"), DefaultPawnCullDistance, 7000.f);
			TestEqual(TEXT("DefaultPawn period frame"), DefaultPawnPeriodFrame, 4);
		});

		It(TEXT("sets the requested class, not an ancestor, for a class several levels below the nearest known class"), [this]()
		{
			float PawnCullDistance = -1.f;
			float SpectatorPawnCullDistance = -1.f;
			int32 PawnPeriodFrame = 0;
			int32 SpectatorPawnPeriodFrame = 0;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, &PawnCullDistance, &SpectatorPawnCullDistance, &PawnPeriodFrame, &SpectatorPawnPeriodFrame]()
			{
				const float DefaultPawnCullDistance = Graph->GetClassCullDistance(APawn::StaticClass());
				Graph->SetClassCullDistance(ASpectatorPawn::StaticClass(), DefaultPawnCullDistance + 4000.f);
				Graph->SetClassReplicationPeriodFrame(ASpectatorPawn::StaticClass(), 5);
				PawnCullDistance = Graph->GetClassCullDistance(APawn::StaticClass()) - DefaultPawnCullDistance;
				SpectatorPawnCullDistance = Graph->GetClassCullDistance(ASpectatorPawn::StaticClass()) - DefaultPawnCullDistance;
				PawnPeriodFrame = Graph->GetClassReplicationPeriodFrame(APawn::StaticClass());
				SpectatorPawnPeriodFrame = Graph->GetClassReplicationPeriodFrame(ASpectatorPawn::StaticClass());
			});
			TestNoException();
			TestEqual(TEXT("Pawn cull distance change"), PawnCullDistance, 0.f);
			TestEqual(TEXT("SpectatorPawn cull distance change"), SpectatorPawnCullDistance, 4000.f);
			TestEqual(TEXT("Pawn period frame"), PawnPeriodFrame, 1);
			TestEqual(TEXT("SpectatorPawn period frame"), SpectatorPawnPeriodFrame, 5);
		});

		It(TEXT("accepts 0, which turns distance culling off"), [this]()
		{
			float CullDistance = -1.f;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, &CullDistance]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 5000.f);
				Graph->SetClassCullDistance(APawn::StaticClass(), 0.f);
				CullDistance = Graph->GetClassCullDistance(APawn::StaticClass());
			});
			TestNoException();
			TestEqual(TEXT("Pawn cull distance"), CullDistance, 0.f);
		});

		It(TEXT("raises for a negative distance and leaves the class unchanged"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 5000.f);
				Graph->SetClassCullDistance(APawn::StaticClass(), -1.f);
			});
			TestExceptionContains(TEXT("CullDistance must be between 0 and 2097152"));
			TestEqual(TEXT("Pawn cull distance"), Graph->GetClassCullDistance(APawn::StaticClass()), 5000.f);
		});

		It(TEXT("raises above the replication graph world size"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 5000.f);
				Graph->SetClassCullDistance(APawn::StaticClass(), 1e20f);
			});
			TestExceptionContains(TEXT("CullDistance must be between 0 and 2097152"));
			TestEqual(TEXT("Pawn cull distance"), Graph->GetClassCullDistance(APawn::StaticClass()), 5000.f);
		});

		It(TEXT("raises when a grid node would cover more than 64 x 64 cells per actor"), [this]()
		{
			UReplicationGraphNode_GridSpatialization2D* GridNode = Graph->CreateNewNode<UReplicationGraphNode_GridSpatialization2D>();
			GridNode->CellSize = 1000.f;
			Graph->AddGlobalGraphNode(GridNode);

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 31500.f);
			});
			TestNoException();
			TestEqual(TEXT("Pawn cull distance at the limit"), Graph->GetClassCullDistance(APawn::StaticClass()), 31500.f);

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 31600.f);
			});
			TestExceptionContains(TEXT("cover 4225 grid cells per actor (limit 4096"));
			TestExceptionContains(TEXT("Use at most 31500."));
			TestEqual(TEXT("Pawn cull distance after the rejected value"), Graph->GetClassCullDistance(APawn::StaticClass()), 31500.f);

			Graph->RemoveGlobalGraphNode(GridNode);
		});

		It(TEXT("raises for a null class on get and set"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->GetClassCullDistance(nullptr);
			});
			TestExceptionContains(TEXT("ActorClass must not be null"));

			ResetCapturedException();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(nullptr, 100.f);
			});
			TestExceptionContains(TEXT("ActorClass must not be null"));
		});
	});

	Describe(TEXT("Replication period frame"), [this]()
	{
		It(TEXT("defaults to every frame and reads back the value set for a class"), [this]()
		{
			int32 DefaultPeriodFrame = 0;
			int32 PeriodFrame = 0;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this, &DefaultPeriodFrame, &PeriodFrame]()
			{
				DefaultPeriodFrame = Graph->GetClassReplicationPeriodFrame(APawn::StaticClass());
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 3);
				PeriodFrame = Graph->GetClassReplicationPeriodFrame(APawn::StaticClass());
			});
			TestNoException();
			TestEqual(TEXT("Default period frame"), DefaultPeriodFrame, 1);
			TestEqual(TEXT("Pawn period frame"), PeriodFrame, 3);
		});

		It(TEXT("raises for 0 and leaves the class unchanged"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 3);
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 0);
			});
			TestExceptionContains(TEXT("PeriodFrame must be between 1 and 65535, got 0"));
			TestEqual(TEXT("Pawn period frame"), Graph->GetClassReplicationPeriodFrame(APawn::StaticClass()), 3);
		});

		It(TEXT("raises above 65535 and leaves the class unchanged"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 3);
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 65536);
			});
			TestExceptionContains(TEXT("got 65536"));
			TestEqual(TEXT("Pawn period frame"), Graph->GetClassReplicationPeriodFrame(APawn::StaticClass()), 3);
		});

		It(TEXT("raises for a null class on get and set"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->GetClassReplicationPeriodFrame(nullptr);
			});
			TestExceptionContains(TEXT("ActorClass must not be null"));

			ResetCapturedException();
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassReplicationPeriodFrame(nullptr, 2);
			});
			TestExceptionContains(TEXT("ActorClass must not be null"));
		});
	});

	Describe(TEXT("Class replication counts"), [this]()
	{
		It(TEXT("reads back a connection's counts per class while tracking is on, and reset clears them"), [this]()
		{
			const int32 SavedTrackClassReplication = CVar_RepGraph_TrackClassReplication;
			CVar_RepGraph_TrackClassReplication = 1;
			UNetReplicationGraphConnection* Connection = NewObject<UNetReplicationGraphConnection>(Graph.Get());
			FRepGraphConnectionClassAccumulators& Accumulators = Connection->ClassAccumulators;
			Accumulators.Changed.Increment(ADefaultPawn::StaticClass());
			Accumulators.Changed.Increment(ADefaultPawn::StaticClass());
			Accumulators.Changed.Increment(APawn::StaticClass());
			Accumulators.Unchanged.Increment(APawn::StaticClass());
			Accumulators.DormancyCulled.Increment(ASpectatorPawn::StaticClass());
			Accumulators.DistanceCulled.Increment(ADefaultPawn::StaticClass());

			FReplicationGraphClassCounts Counts;
			FReplicationGraphClassCounts CountsAfterReset;
			FScopedScriptExceptionCapture::CallWithinScriptContext([Connection, &Counts, &CountsAfterReset]()
			{
				Counts = UReplicationGraph::GetConnectionClassReplicationCounts(Connection);
				UReplicationGraph::ResetClassReplicationCounts();
				CountsAfterReset = UReplicationGraph::GetConnectionClassReplicationCounts(Connection);
			});
			CVar_RepGraph_TrackClassReplication = SavedTrackClassReplication;

			TestNoException();
			TestEqual(TEXT("Changed class count"), Counts.Changed.Num(), 2);
			TestEqual(TEXT("Changed DefaultPawn"), Counts.Changed.FindRef(ADefaultPawn::StaticClass()), 2);
			TestEqual(TEXT("Changed Pawn"), Counts.Changed.FindRef(APawn::StaticClass()), 1);
			TestEqual(TEXT("Unchanged Pawn"), Counts.Unchanged.FindRef(APawn::StaticClass()), 1);
			TestEqual(TEXT("Dormancy culled SpectatorPawn"), Counts.DormancyCulled.FindRef(ASpectatorPawn::StaticClass()), 1);
			TestEqual(TEXT("Distance culled DefaultPawn"), Counts.DistanceCulled.FindRef(ADefaultPawn::StaticClass()), 1);
			TestEqual(TEXT("Class count after reset"), CountsAfterReset.Changed.Num() + CountsAfterReset.Unchanged.Num() + CountsAfterReset.DormancyCulled.Num() + CountsAfterReset.DistanceCulled.Num(), 0);
		});
	});

	Describe(TEXT("Class rebuild deny list"), [this]()
	{
		It(TEXT("stops covering a subclass that was queried before its parent was removed"), [this]()
		{
			UReplicationGraphNode_GridSpatialization2D* GridNode = Graph->CreateNewNode<UReplicationGraphNode_GridSpatialization2D>();
			bool bCoveredBeforeRemove = false;
			bool bCoveredAfterRemove = true;
			FScopedScriptExceptionCapture::CallWithinScriptContext([GridNode, &bCoveredBeforeRemove, &bCoveredAfterRemove]()
			{
				GridNode->AddToClassRebuildDenyList(APawn::StaticClass());
				bCoveredBeforeRemove = GridNode->IsClassInRebuildDenyList(ADefaultPawn::StaticClass());
				GridNode->RemoveFromClassRebuildDenyList(APawn::StaticClass());
				bCoveredAfterRemove = GridNode->IsClassInRebuildDenyList(ADefaultPawn::StaticClass());
			});
			TestNoException();
			TestTrue(TEXT("DefaultPawn is covered while Pawn is in the list"), bCoveredBeforeRemove);
			TestFalse(TEXT("DefaultPawn is not covered after Pawn is removed"), bCoveredAfterRemove);
		});

		It(TEXT("stops listing a class once it is marked as garbage"), [this]()
		{
			UReplicationGraphNode_GridSpatialization2D* GridNode = Graph->CreateNewNode<UReplicationGraphNode_GridSpatialization2D>();
			UClass* TransientClass = NewTransientActorClass();
			int32 NumListedBeforeUnload = 0;
			TArray<UClass*> ListedAfterUnload;
			FScopedScriptExceptionCapture::CallWithinScriptContext([GridNode, TransientClass, &NumListedBeforeUnload, &ListedAfterUnload]()
			{
				GridNode->AddToClassRebuildDenyList(APawn::StaticClass());
				GridNode->AddToClassRebuildDenyList(TransientClass);
				NumListedBeforeUnload = GridNode->GetClassRebuildDenyList().Num();
				TransientClass->MarkAsGarbage();
				ListedAfterUnload = GridNode->GetClassRebuildDenyList();
			});
			TestNoException();
			TestEqual(TEXT("Classes listed before the transient class is gone"), NumListedBeforeUnload, 2);
			TestTrue(TEXT("Only Pawn is listed after the transient class is gone"), ListedAfterUnload == TArray<UClass*>({ APawn::StaticClass() }));
			TestTrue(TEXT("DefaultPawn is still covered through Pawn"), GridNode->IsClassInRebuildDenyList(ADefaultPawn::StaticClass()));
		});
	});

	Describe(TEXT("Always relevant classes"), [this]()
	{
		It(TEXT("stops listing a class once it is marked as garbage"), [this]()
		{
			UReplicationGraphNode_AlwaysRelevant* Node = Graph->CreateNewNode<UReplicationGraphNode_AlwaysRelevant>();
			UClass* TransientClass = NewTransientActorClass();
			int32 NumListedBeforeUnload = 0;
			TArray<UClass*> ListedAfterUnload;
			FScopedScriptExceptionCapture::CallWithinScriptContext([Node, TransientClass, &NumListedBeforeUnload, &ListedAfterUnload]()
			{
				Node->AddAlwaysRelevantClass(ASpectatorPawn::StaticClass());
				Node->AddAlwaysRelevantClass(TransientClass);
				NumListedBeforeUnload = Node->GetAlwaysRelevantClasses().Num();
				TransientClass->MarkAsGarbage();
				ListedAfterUnload = Node->GetAlwaysRelevantClasses();
			});
			TestNoException();
			TestEqual(TEXT("Classes listed before the transient class is gone"), NumListedBeforeUnload, 2);
			TestTrue(TEXT("Only SpectatorPawn is listed after the transient class is gone"), ListedAfterUnload == TArray<UClass*>({ ASpectatorPawn::StaticClass() }));
		});
	});

	Describe(TEXT("Live actors"), [this]()
	{
		BeforeEach([this]()
		{
			World = UWorld::CreateWorld(EWorldType::Game, false);
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
			WorldContext.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());

			FActorSpawnParameters SpawnParameters;
			SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Pawn = World->SpawnActor<APawn>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParameters);
			Graph->AddNetworkActor(Pawn);

			ViewerConnection = NewObject<UNetReplicationGraphConnection>(Graph.Get());
			ViewerConnection->ActorInfoMap.SetGlobalMap(Graph->GetGraphGlobals()->GlobalActorReplicationInfoMap);
			OtherConnection = NewObject<UNetReplicationGraphConnection>(Graph.Get());
			OtherConnection->ActorInfoMap.SetGlobalMap(Graph->GetGraphGlobals()->GlobalActorReplicationInfoMap);
			Graph->Connections.Add(ViewerConnection);
			Graph->Connections.Add(OtherConnection);
		});

		AfterEach([this]()
		{
			Graph->Connections.Reset();
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
			World = nullptr;
			Pawn = nullptr;
		});

		It(TEXT("keeps a per-connection cull distance that differs from the actor's"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 5000.f);
			});
			ViewerConnection->ActorInfoMap.FindOrAdd(Pawn).SetCullDistanceSquared(0.f);
			OtherConnection->ActorInfoMap.FindOrAdd(Pawn);

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 8000.f);
			});
			TestNoException();
			TestEqual(TEXT("Overridden cull distance"), ViewerConnection->ActorInfoMap.FindOrAdd(Pawn).GetCullDistance(), 0.f);
			TestEqual(TEXT("Cull distance on another connection"), OtherConnection->ActorInfoMap.FindOrAdd(Pawn).GetCullDistance(), 8000.f);
		});

		It(TEXT("keeps a view target's zero cull distance when its class goes from 0 to a positive distance"), [this]()
		{
			USimulatedClientNetConnection* NetConnection = NewObject<USimulatedClientNetConnection>();
			NetConnection->ViewTarget = Pawn;
			ViewerConnection->NetConnection = NetConnection;

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 0.f);
			});
			ViewerConnection->ActorInfoMap.FindOrAdd(Pawn);
			OtherConnection->ActorInfoMap.FindOrAdd(Pawn);

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 8000.f);
			});
			TestNoException();
			TestEqual(TEXT("View target cull distance on its own connection"), ViewerConnection->ActorInfoMap.FindOrAdd(Pawn).GetCullDistance(), 0.f);
			TestEqual(TEXT("Cull distance on another connection"), OtherConnection->ActorInfoMap.FindOrAdd(Pawn).GetCullDistance(), 8000.f);
		});

		It(TEXT("pulls in a pending replication when the period frame gets shorter"), [this]()
		{
			FConnectionReplicationActorInfo& ConnectionActorInfo = OtherConnection->ActorInfoMap.FindOrAdd(Pawn);
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 600);
			});
			const uint32 Frame = Graph->GetReplicationGraphFrame();
			ConnectionActorInfo.NextReplicationFrameNum = Frame + 600;

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 2);
			});
			TestNoException();
			TestEqual(TEXT("Next replication frame"), ConnectionActorInfo.NextReplicationFrameNum, Frame + 2);

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 10);
			});
			TestEqual(TEXT("Next replication frame after a longer period"), ConnectionActorInfo.NextReplicationFrameNum, Frame + 2);
		});

		It(TEXT("updates actor records in pending connection managers"), [this]()
		{
			UNetReplicationGraphConnection* PendingConnection = NewObject<UNetReplicationGraphConnection>(Graph.Get());
			PendingConnection->ActorInfoMap.SetGlobalMap(Graph->GetGraphGlobals()->GlobalActorReplicationInfoMap);
			Graph->PendingConnections.Add(PendingConnection);
			PendingConnection->ActorInfoMap.FindOrAdd(Pawn);

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 6000.f);
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 3);
			});
			TestNoException();
			TestEqual(TEXT("Pending connection cull distance"), PendingConnection->ActorInfoMap.FindOrAdd(Pawn).GetCullDistance(), 6000.f);
			TestEqual(TEXT("Pending connection period frame"), static_cast<int32>(PendingConnection->ActorInfoMap.FindOrAdd(Pawn).ReplicationPeriodFrame), 3);
			Graph->PendingConnections.Reset();
		});

		It(TEXT("keeps a per-connection cull distance hidden by a forced zero"), [this]()
		{
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 5000.f);
			});
			FConnectionReplicationActorInfo& ConnectionActorInfo = OtherConnection->ActorInfoMap.FindOrAdd(Pawn);
			ConnectionActorInfo.SetCullDistanceSquared(3000.f * 3000.f);
			ConnectionActorInfo.bForceCullDistanceToZero = true;

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 8000.f);
			});
			TestNoException();
			TestTrue(TEXT("Still forced to zero"), ConnectionActorInfo.bForceCullDistanceToZero != 0);
			ConnectionActorInfo.bForceCullDistanceToZero = false;
			TestEqual(TEXT("Stored per-connection cull distance"), ConnectionActorInfo.GetCullDistance(), 3000.f);
		});

		It(TEXT("updates a view target's period frame on its own connection too"), [this]()
		{
			USimulatedClientNetConnection* NetConnection = NewObject<USimulatedClientNetConnection>();
			NetConnection->ViewTarget = Pawn;
			ViewerConnection->NetConnection = NetConnection;
			ViewerConnection->ActorInfoMap.FindOrAdd(Pawn);
			OtherConnection->ActorInfoMap.FindOrAdd(Pawn);

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 4);
			});
			TestNoException();
			TestEqual(TEXT("Actor period frame"), static_cast<int32>(Graph->GetGraphGlobals()->GlobalActorReplicationInfoMap->Get(Pawn).Settings.ReplicationPeriodFrame), 4);
			TestEqual(TEXT("View target period frame on its own connection"), static_cast<int32>(ViewerConnection->ActorInfoMap.FindOrAdd(Pawn).ReplicationPeriodFrame), 4);
			TestEqual(TEXT("Period frame on another connection"), static_cast<int32>(OtherConnection->ActorInfoMap.FindOrAdd(Pawn).ReplicationPeriodFrame), 4);
		});

		It(TEXT("keeps a per-connection period frame that differs from the actor's"), [this]()
		{
			OtherConnection->ActorInfoMap.FindOrAdd(Pawn).ReplicationPeriodFrame = 7;

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassReplicationPeriodFrame(APawn::StaticClass(), 4);
			});
			TestNoException();
			TestEqual(TEXT("Overridden period frame"), static_cast<int32>(OtherConnection->ActorInfoMap.FindOrAdd(Pawn).ReplicationPeriodFrame), 7);
		});

		It(TEXT("keeps an actor's own cull distance"), [this]()
		{
			Graph->GetGraphGlobals()->GlobalActorReplicationInfoMap->Get(Pawn).Settings.SetCullDistanceSquared(1234.f * 1234.f);

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 5000.f);
			});
			TestNoException();
			TestEqual(TEXT("Actor cull distance"), Graph->GetGraphGlobals()->GlobalActorReplicationInfoMap->Get(Pawn).Settings.GetCullDistance(), 1234.f);
		});

		It(TEXT("updates subclasses that inherit the value and their actors, and keeps subclasses with their own value"), [this]()
		{
			FGlobalActorReplicationInfoMap& GlobalMap = *Graph->GetGraphGlobals()->GlobalActorReplicationInfoMap;
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 5000.f);
			});

			FActorSpawnParameters SpawnParameters;
			SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ADefaultPawn* DefaultPawn = World->SpawnActor<ADefaultPawn>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParameters);
			Graph->AddNetworkActor(DefaultPawn);
			FClassReplicationInfo SpectatorInfo;
			SpectatorInfo.SetCullDistanceSquared(9000.f * 9000.f);
			GlobalMap.SetClassInfo(ASpectatorPawn::StaticClass(), SpectatorInfo);

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 7000.f);
			});
			TestNoException();
			TestEqual(TEXT("DefaultPawn class cull distance"), GlobalMap.GetClassInfo(ADefaultPawn::StaticClass()).GetCullDistance(), 7000.f);
			TestEqual(TEXT("DefaultPawn actor cull distance"), GlobalMap.Get(DefaultPawn).Settings.GetCullDistance(), 7000.f);
			TestEqual(TEXT("SpectatorPawn class cull distance"), GlobalMap.GetClassInfo(ASpectatorPawn::StaticClass()).GetCullDistance(), 9000.f);
		});

		It(TEXT("on a graph with a class info init function, updates subclasses on the old value and leaves new subclasses to the init function"), [this]()
		{
			FGlobalActorReplicationInfoMap& GlobalMap = *Graph->GetGraphGlobals()->GlobalActorReplicationInfoMap;
			GlobalMap.SetInitClassInfoFunc([](UClass* Class, FClassReplicationInfo& OutInfo)
			{
				OutInfo.SetCullDistanceSquared(15000.f * 15000.f);
				return true;
			});
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 15000.f);
			});

			FActorSpawnParameters SpawnParameters;
			SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			ADefaultPawn* DefaultPawn = World->SpawnActor<ADefaultPawn>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParameters);
			Graph->AddNetworkActor(DefaultPawn);

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 6000.f);
			});
			TestNoException();
			TestEqual(TEXT("DefaultPawn actor cull distance"), GlobalMap.Get(DefaultPawn).Settings.GetCullDistance(), 6000.f);
			TestEqual(TEXT("DefaultPawn class cull distance"), Graph->GetClassCullDistance(ADefaultPawn::StaticClass()), 6000.f);
			TestEqual(TEXT("SpectatorPawn, first seen after the change"), Graph->GetClassCullDistance(ASpectatorPawn::StaticClass()), 15000.f);
		});

		It(TEXT("moves a static grid actor into the cells its new cull distance covers"), [this]()
		{
			UReplicationGraphNode_GridSpatialization2D* GridNode = Graph->CreateNewNode<UReplicationGraphNode_GridSpatialization2D>();
			GridNode->CellSize = 1000.f;
			GridNode->SpatialBias = FVector2D(-20000.f, -20000.f);
			Graph->AddGlobalGraphNode(GridNode);

			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 500.f);
			});
			FGlobalActorReplicationInfo& GlobalInfo = Graph->GetGraphGlobals()->GlobalActorReplicationInfoMap->Get(Pawn);
			GridNode->AddActor_Static(FNewReplicatedActorInfo(Pawn), GlobalInfo);
			TestTrue(TEXT("Grid holds the pawn"), GridNode->ContainsSpatializedActor(Pawn));

			const int32 CellsBefore = CountCellsHolding(*GridNode);
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 5000.f);
			});
			const int32 CellsAfterIncrease = CountCellsHolding(*GridNode);
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 500.f);
			});
			TestNoException();
			TestTrue(FString::Printf(TEXT("More cells after raising the cull distance (%d -> %d)"), CellsBefore, CellsAfterIncrease), CellsAfterIncrease > CellsBefore);
			TestEqual(TEXT("Cells after restoring the cull distance"), CountCellsHolding(*GridNode), CellsBefore);

			AddExpectedMessage(TEXT("CullDistance = 0.00. (Must be > 0)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0, false);
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 0.f);
			});
			TestEqual(TEXT("Cells at cull distance 0"), CountCellsHolding(*GridNode), 1);
			FScopedScriptExceptionCapture::CallWithinScriptContext([this]()
			{
				Graph->SetClassCullDistance(APawn::StaticClass(), 500.f);
			});
			TestNoException();
			TestEqual(TEXT("Cells after going from 0 back to the original cull distance"), CountCellsHolding(*GridNode), CellsBefore);

			// The grid node expects removals through RemoveActor_Static, not the graph's routing when the world is cleaned up.
			GridNode->RemoveActor_Static(FNewReplicatedActorInfo(Pawn));
			Graph->RemoveGlobalGraphNode(GridNode);
		});

		It(TEXT("returns each actor of a node and its child nodes once"), [this]()
		{
			UReplicationGraphNode_ActorList* Node = Graph->CreateNewNode<UReplicationGraphNode_ActorList>();
			UReplicationGraphNode_ActorList* ChildNode = Node->CreateChildNode<UReplicationGraphNode_ActorList>();
			ChildNode->NotifyAddNetworkActor(FNewReplicatedActorInfo(Pawn));
			TestTrue(TEXT("Actors of the node include the child node's actor"), Node->GetActors() == TArray<AActor*>({ Pawn }));

			Node->NotifyAddNetworkActor(FNewReplicatedActorInfo(Pawn));
			TestTrue(TEXT("An actor in the node and its child node is returned once"), Node->GetActors() == TArray<AActor*>({ Pawn }));
		});

		It(TEXT("returns the torn off actors of a connection's tear off node"), [this]()
		{
			UReplicationGraphNode_TearOff_ForConnection* Node = Graph->CreateNewNode<UReplicationGraphNode_TearOff_ForConnection>();
			Node->NotifyTearOffActor(Pawn, 0);
			TestTrue(TEXT("Actors of the tear off node include the torn off actor"), Node->GetActors() == TArray<AActor*>({ Pawn }));
		});
	});
}

int32 FReplicationGraphClassSettingsSpec::CountCellsHolding(const UReplicationGraphNode_GridSpatialization2D& GridNode) const
{
	TArray<FActorRepListType> Actors;
	GridNode.GetAllActorsInNode_Debugging(Actors);
	return static_cast<int32>(Algo::Count(Actors, Pawn));
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
