// Copyright Epic Games, Inc. All Rights Reserved.

#include "PredictsObjectVarProbe.h"

#include "Cadence/CadenceReports.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Cadence/CadenceVisualDebugger.h"
#include "CadenceTestWorlds.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "IVersePredictsModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/CString.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "Tests/EnsureScope.h"
#include "Tests/NetTestHelpers.h"
#include "TransformEntityComponent.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseExecution.h"
#include "VerseVM/VVMVerseClass.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace CadenceSceneGraphTests
{

/** A <predicts> var that references an object is cached for resimulation: a reference in sync is captured and keeps its object while the client replays, a reference the server changed reaches the client and is what a later correction restores, a reference the client alone changed goes back to the server's object, and a reference to an object that is garbage or collected is restored as null and stays null. */
BEGIN_DEFINE_CADENCE_SPEC(FPredictsObjectVarTest, UE::Cadence::Tests::FWorldsSpecBase, "Cadence.SceneGraph.PredictsObjectVar", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	verse::entity* ServerEntity = nullptr;
	verse::predicts_object_var_probe* ServerProbe = nullptr;
	verse::predicts_object_var_probe* ClientProbe = nullptr;

	/** What the probe's Target, Other and Decoy vars reference once the client holds the server's values. Compared, never dereferenced: a test marks ClientTarget as garbage. */
	UObject* ServerTarget = nullptr;
	UObject* ClientTarget = nullptr;
	UObject* ClientOther = nullptr;
	UObject* ClientDecoy = nullptr;

	/** Game-thread resims of the client's world that replayed at least one frame, since the worlds were set up. */
	int32 ClientReplays = 0;
	FDelegateHandle ResimHandle;

	static constexpr int32 MaxSetupTicks = 300;
	/** Frames each side holds its packets back under Cadence, so a received state lands on a frame the client has already left. */
	static constexpr uint32 LagFrames = 4;
	/** How long a change the server made may take to reach the client's head: the lag both ways and the payload interval on top. */
	static constexpr int32 MaxCorrectionTicks = 150;
	static constexpr int32 NumNudges = 12;
	static constexpr int32 TicksPerNudge = 10;

	virtual bool SetUpWorlds() override
	{
		Fixture.LagFrames = LagFrames;
		ServerEntity = nullptr;
		ServerProbe = nullptr;
		ClientProbe = nullptr;
		ServerTarget = nullptr;
		ClientTarget = nullptr;
		ClientOther = nullptr;
		ClientDecoy = nullptr;
		ClientReplays = 0;

		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.BeforeEach();
		if (!TestNotNull(TEXT("Verse.Predicts.Enabled cvar exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.Predicts.Enabled"))))
		{
			return false;
		}
		Fixture.CVars.SetInt(TEXT("Verse.Predicts.Enabled"), 1);
		Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);

		UE::Cadence::Tests::FFixtureOptions Options = FixtureOptions();
		Options.OnWorldsCreated = [this](UE::Net::FTestWorlds& TestWorld) { SetupNetTests.OnTestWorldCreated(TestWorld); };
		if (!Fixture.SetUp(*this, Options))
		{
			return false;
		}

		{
			/** Predicts reads GWorld to tell server from client, and the probe is a server object. */
			UE::Cadence::Tests::FScopedGWorld ServerGWorld(Fixture.ServerContext.World);
			verse::simulation_entity* ServerSim = ASimulationEntity::GetSimulationEntity(Fixture.ServerContext.World, Fixture.ServerContext.World->PersistentLevel);
			if (!TestNotNull(TEXT("Fixture setup: server simulation entity"), ServerSim))
			{
				return false;
			}
			ServerEntity = FEntityAutomationAccess::CreateEntity(ServerSim);
			if (!TestNotNull(TEXT("Fixture setup: the probe entity"), ServerEntity))
			{
				return false;
			}
			/** Replicated, so the client owns the probe object a replicated <predicts> handler's Self resolves to. */
			UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(ServerEntity);
			ServerEntity->CreateComponentNative<verse::transform_component>();
			ServerProbe = ServerEntity->CreateComponentNative<verse::predicts_object_var_probe>();
			if (!TestNotNull(TEXT("Fixture setup: the probe"), ServerProbe))
			{
				return false;
			}
		}
		/** The heartbeat keeps payloads arriving for the probe. The client's var source starts its server state from the first one it consumes, which has to land while the client's references still agree with the server's. */
		CallOn(Fixture.ServerContext.World, [this]() { ServerProbe->SetHeartbeatOn(verse::FExecutionContext::GetActiveContext(), true); });

		if (!TestTrue(FString::Printf(TEXT("Fixture setup: Cadence engaged on the server and the client within %d ticks"), MaxSetupTicks), Fixture.TickUntilEngaged(MaxSetupTicks)))
		{
			return false;
		}

		ResimHandle = UE::Cadence::Reports::OnResim().AddLambda([this](const FCadenceResimReport& Report)
		{
			if (Fixture.ClientContext.World != nullptr && Report.World == Fixture.ClientContext.World && Report.ReplayedFrames > 0)
			{
				++ClientReplays;
			}
		});

		/** The entity must replicate, Predicts must deliver the handler and the client must have run it. */
		const bool bClientReady = Fixture.TickUntil([this]()
		{
			FindClientProbe();
			return ClientProbe != nullptr && ReadHeartbeat(Fixture.ClientContext.World, ClientProbe) > 0;
		}, MaxSetupTicks);
		if (!TestTrue(FString::Printf(TEXT("Fixture setup: the client has the probe and runs its <predicts> handler within %d ticks"), MaxSetupTicks), bClientReady))
		{
			return false;
		}

		/** Past the first corrections after engaging, and past the first payloads the client's var source consumed. */
		Fixture.Tick(60);

		ServerTarget = ReadReference(ServerProbe, "Target");
		ClientTarget = ReadReference(ClientProbe, "Target");
		ClientOther = ReadReference(ClientProbe, "Other");
		ClientDecoy = ReadReference(ClientProbe, "Decoy");
		const bool bThreeObjects = ClientTarget != nullptr && ClientOther != nullptr && ClientDecoy != nullptr && ClientTarget != ClientOther && ClientTarget != ClientDecoy && ClientOther != ClientDecoy;
		if (!TestTrue(TEXT("Fixture setup: Target, Other and Decoy are object-reference <predicts> vars, and reference three objects on the client"), ServerTarget != nullptr && bThreeObjects))
		{
			return false;
		}
		const UCadenceStateCacheSubsystem* ClientStateCache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
		return TestTrue(TEXT("Fixture setup: the client tracks the probe's <predicts> vars"), ClientStateCache != nullptr && ClientStateCache->IsTracked(ClientProbe));
	}

	void FindClientProbe()
	{
		if (ClientProbe != nullptr || ServerEntity == nullptr || !Fixture.TestWorld.IsValid())
		{
			return;
		}
		verse::entity* ClientEntity = Cast<verse::entity>(Fixture.TestWorld->FindReplicatedObjectOnClient(ServerEntity, Fixture.ClientId));
		ClientProbe = ClientEntity != nullptr ? ClientEntity->GetComponentByType<verse::predicts_object_var_probe>() : nullptr;
	}

	/** Runs Call under World's GWorld and simulation entity scope, the way a spec reaches a probe's native-callable. */
	void CallOn(UWorld* World, TFunctionRef<void()> Call)
	{
		UE::Cadence::Tests::FScopedGWorld ScopedGWorld(World);
		verse::simulation_entity* Sim = ASimulationEntity::GetSimulationEntity(World, World->PersistentLevel);
		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), Sim);
		Call();
	}

	void SetSwapOnClient(bool bSwap)
	{
		CallOn(Fixture.ServerContext.World, [this, bSwap]() { ServerProbe->SetSwapOnClient(verse::FExecutionContext::GetActiveContext(), bSwap); });
	}

	int64 ReadHeartbeat(UWorld* World, verse::predicts_object_var_probe* Probe)
	{
		int64 Value = 0;
		CallOn(World, [Probe, &Value]() { Value = Probe->ReadHeartbeat(verse::FExecutionContext::GetActiveContext()).Get(0); });
		return Value;
	}

	int64 ReadServerNudges(UWorld* World, verse::predicts_object_var_probe* Probe)
	{
		int64 Value = 0;
		CallOn(World, [Probe, &Value]() { Value = Probe->ReadServerNudges(verse::FExecutionContext::GetActiveContext()).Get(0); });
		return Value;
	}

	/** The object Probe's <predicts> var VarName references; null when it references none, or when the var is not an object reference. */
	static UObject* ReadReference(const verse::predicts_object_var_probe* Probe, const ANSICHAR* VarName)
	{
		const UObject* Container = Probe;
		const UVerseClass* Class = Container != nullptr ? Cast<UVerseClass>(Container->GetClass()) : nullptr;
		const FPredictsVarInfo* Var = Class != nullptr ? Class->FindPredictsVar(FAnsiString(VarName)) : nullptr;
		const FObjectProperty* Property = Var != nullptr ? CastField<FObjectProperty>(Class->FindPropertyByName(Var->PropertyName)) : nullptr;
		return Property != nullptr ? Property->GetObjectPropertyValue_InContainer(Container) : nullptr;
	}

#if WITH_CHAOS_VISUAL_DEBUGGER
	/**
	 * The value the visual debugger's decoder reads for the client probe's var VarName from the newest capture the client's state cache holds of
	 * the probe. Empty when the cache holds no capture, when the capture does not decode, or when it has no var of that name.
	 */
	FString ReadCapturedVarText(const TCHAR* VarName)
	{
		const UCadenceStateCacheSubsystem* ClientStateCache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
		if (ClientStateCache == nullptr)
		{
			return FString();
		}

		/** The newest capture is the one the last frame left, a frame past the head; a frame between two time-spaced captures has none of its own. */
		constexpr uint64 MaxFramesBack = 8;
		const uint64 NewestFrame = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) + 1;
		TArray<uint8> Capture;
		for (uint64 FramesBack = 0; FramesBack <= MaxFramesBack && FramesBack <= NewestFrame && Capture.IsEmpty(); ++FramesBack)
		{
			if (!ClientStateCache->ReadOpaqueState(ClientProbe, NewestFrame - FramesBack, Capture))
			{
				Capture.Reset();
			}
		}

		TArray<FCadenceVDPredictsVar> Vars;
		if (Capture.IsEmpty() || !UE::Cadence::VD::DecodePredictsVars(*ClientProbe, Capture, Vars))
		{
			return FString();
		}
		const FCadenceVDPredictsVar* Var = Vars.FindByPredicate([VarName](const FCadenceVDPredictsVar& Candidate) { return Candidate.Name == VarName; });
		return Var != nullptr && Var->Kind == ECadenceVDPredictsVarKind::Object ? Var->Value : FString();
	}
#endif // WITH_CHAOS_VISUAL_DEBUGGER

	/**
	 * Has the server change a var the client cannot predict NumNudges times, TicksPerNudge frames apart, then ticks until the client holds every
	 * change and TicksPerNudge frames more, running CheckFrame after every frame. Each change reaches the client as a state it did not predict:
	 * the client rewinds to the frame the state landed on and replays, restoring the probe's references on the way. False, the error added,
	 * when the client does not come to hold every change.
	 */
	bool NudgeServerAndTick(TFunctionRef<void()> CheckFrame)
	{
		auto&& TickAndCheck = [this, &CheckFrame](int32 NumTicks)
		{
			Fixture.TickUntil([&CheckFrame]()
			{
				CheckFrame();
				return false;
			}, NumTicks);
		};

		for (int32 Nudge = 0; Nudge < NumNudges; ++Nudge)
		{
			CallOn(Fixture.ServerContext.World, [this]() { ServerProbe->NudgeServer(verse::FExecutionContext::GetActiveContext()); });
			TickAndCheck(TicksPerNudge);
		}

		const bool bNudgesArrived = Fixture.TickUntil([this, &CheckFrame]()
		{
			CheckFrame();
			return ReadServerNudges(Fixture.ClientContext.World, ClientProbe) == NumNudges;
		}, MaxCorrectionTicks);

		/** The last change has landed: these frames follow the replay it caused. */
		TickAndCheck(TicksPerNudge);
		return TestTrue(FString::Printf(TEXT("the client holds all %d server nudges within %d more frames"), NumNudges, MaxCorrectionTicks), bNudgesArrived);
	}

	/** Has the client's handler point Target at Decoy's object, where the server never points it. False, the error added, when it did not within 120 frames. */
	bool SwapTargetOnClient()
	{
		SetSwapOnClient(true);
		const bool bSwapped = Fixture.TickUntil([this]() { return ReadReference(ClientProbe, "Target") == ClientDecoy; }, 120);
		return TestTrue(TEXT("the client's handler pointed Target at Decoy's object within 120 frames"), bSwapped);
	}

	/** Marks the client's first Target object as garbage once no var on the client references it and, when bCollectGarbage, has a garbage collection free it. Then has the server's state come back, and checks that the client's Target is null and stays null. */
	void TestGarbageTargetRestoresNull(bool bCollectGarbage)
	{
		if (!SwapTargetOnClient())
		{
			return;
		}

		/** No var on the client references the server's Target now; Predicts alone holds the object, as it holds one the server has let go of until it is collected. */
		const TWeakObjectPtr<UObject> FirstTarget(ClientTarget);
		ClientTarget->MarkAsGarbage();
		ClientTarget = nullptr;
		if (bCollectGarbage)
		{
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			if (!TestTrue(TEXT("the garbage collection freed the client's first Target object"), FirstTarget.Get(/*bEvenIfGarbage*/ true) == nullptr))
			{
				return;
			}
		}

		SetSwapOnClient(false);
		const bool bRestoredNull = Fixture.TickUntil([this]() { return ReadReference(ClientProbe, "Target") == nullptr; }, MaxCorrectionTicks);
		if (!TestTrue(FString::Printf(TEXT("the client's Target is null within %d frames: the server's object is gone on the client"), MaxCorrectionTicks), bRestoredNull))
		{
			return;
		}

		/** Every capture from here on is taken with Target null, and each nudge has the client rewind to one of them and replay. */
		bool bStayedNull = true;
		NudgeServerAndTick([this, &bStayedNull]()
		{
			bStayedNull = bStayedNull && ReadReference(ClientProbe, "Target") == nullptr && ReadReference(ClientProbe, "Other") == ClientOther && ReadReference(ClientProbe, "Decoy") == ClientDecoy;
		});
		TestTrue(TEXT("Target stayed null, and Other and Decoy kept their objects, on the client after every later frame"), bStayedNull);
	}

	void TearDownWorlds()
	{
		UE::Cadence::Reports::OnResim().Remove(ResimHandle);
		ResimHandle.Reset();
		/** Shutting the worlds down cancels the probe's subscription outside a server GWorld scope, which Predicts ensures on (see PredictsInputDispatchTest). */
		FEnsureScope IgnoreTeardownUnregisterEnsure([](const FEnsureHandlerArgs& Args)
		{
			return FCStringAnsi::Strstr(Args.Expression, "IsServerWorld(GWorld)") != nullptr;
		});
		ServerEntity = nullptr;
		ServerProbe = nullptr;
		ClientProbe = nullptr;
		ServerTarget = nullptr;
		ClientTarget = nullptr;
		ClientOther = nullptr;
		ClientDecoy = nullptr;
		Fixture.TearDown();
		/** Predicts keeps per-client state with no per-world cleanup, so drop it or the destroyed test worlds leak. */
		VersePredicts().ResetAllDataAndCallbacks();
		SetupNetTests.AfterEach();
	}

END_DEFINE_CADENCE_SPEC(FPredictsObjectVarTest)

void FPredictsObjectVarTest::Define()
{
	AfterEach([this]()
	{
		TearDownWorlds();
	});

	DefineForEachCadenceMode([this]()
	{
		It("a reference in sync is captured and keeps its object while the client replays", [this]()
		{
			ClientReplays = 0;
			bool bReferencesHeld = true;
			NudgeServerAndTick([this, &bReferencesHeld]()
			{
				bReferencesHeld = bReferencesHeld && ReadReference(ClientProbe, "Target") == ClientTarget && ReadReference(ClientProbe, "Other") == ClientOther && ReadReference(ClientProbe, "Decoy") == ClientDecoy;
			});
			TestTrue(TEXT("Target, Other and Decoy referenced the same three objects on the client after every frame"), bReferencesHeld);
			TestTrue(TEXT("the client rewound and replayed frames while the references were watched"), ClientReplays > 0);

#if WITH_CHAOS_VISUAL_DEBUGGER
			/** The capture a rewind restores from holds the references themselves, read here the way the visual debugger reads a capture. */
			const FString CapturedTarget = ReadCapturedVarText(TEXT("Target"));
			const FString CapturedOther = ReadCapturedVarText(TEXT("Other"));
			TestTrue(FString::Printf(TEXT("the client's newest capture of the probe holds Target's object (read \"%s\", the object is %s)"), *CapturedTarget, *ClientTarget->GetName()),
				!CapturedTarget.IsEmpty() && CapturedTarget != TEXT("None") && ClientTarget->GetName().EndsWith(CapturedTarget));
			TestTrue(FString::Printf(TEXT("and Other's object (read \"%s\", the object is %s)"), *CapturedOther, *ClientOther->GetName()),
				!CapturedOther.IsEmpty() && CapturedOther != TEXT("None") && ClientOther->GetName().EndsWith(CapturedOther));
			TestTrue(TEXT("and the two captured references differ"), CapturedTarget != CapturedOther);
#endif // WITH_CHAOS_VISUAL_DEBUGGER
		});

		It("a reference the server changes reaches the client and is what a correction restores", [this]()
		{
			/** The server's payload carries Target itself. */
			CallOn(Fixture.ServerContext.World, [this]() { ServerProbe->SwapOnServer(verse::FExecutionContext::GetActiveContext()); });
			const bool bFollowed = Fixture.TickUntil([this]() { return ReadReference(ClientProbe, "Target") == ClientOther; }, MaxCorrectionTicks);
			if (!TestTrue(FString::Printf(TEXT("the client's Target references Other's object within %d frames of the server's change"), MaxCorrectionTicks), bFollowed))
			{
				return;
			}

			/** A correction puts back the server state the client's var source holds. Had the source not taken the received reference into it, undoing the client's own change would bring back Target's first object. */
			if (!SwapTargetOnClient())
			{
				return;
			}
			SetSwapOnClient(false);
			const bool bCorrected = Fixture.TickUntil([this]() { return ReadReference(ClientProbe, "Target") != ClientDecoy; }, MaxCorrectionTicks);
			TestTrue(FString::Printf(TEXT("the client's own change to Target was undone within %d frames"), MaxCorrectionTicks), bCorrected);
			TestTrue(TEXT("and Target went back to Other's object, where the server had pointed it"), ReadReference(ClientProbe, "Target") == ClientOther);

			bool bReferencesHeld = true;
			NudgeServerAndTick([this, &bReferencesHeld]()
			{
				bReferencesHeld = bReferencesHeld && ReadReference(ClientProbe, "Target") == ClientOther && ReadReference(ClientProbe, "Other") == ClientOther && ReadReference(ClientProbe, "Decoy") == ClientDecoy;
			});
			TestTrue(TEXT("Target and Other referenced Other's object on the client after every later frame"), bReferencesHeld);
			TestTrue(TEXT("the server's Target references the server's Other, not its first object"), ReadReference(ServerProbe, "Target") == ReadReference(ServerProbe, "Other") && ReadReference(ServerProbe, "Target") != ServerTarget);
		});

		It("a reference only the client changes goes back to the server's object", [this]()
		{
			if (!SwapTargetOnClient())
			{
				return;
			}

			/** The server's payload carries the cleared flag alone; Target comes back from the server state the client's var source holds. */
			SetSwapOnClient(false);
			const bool bCorrected = Fixture.TickUntil([this]() { return ReadReference(ClientProbe, "Target") == ClientTarget; }, MaxCorrectionTicks);
			TestTrue(FString::Printf(TEXT("the client's Target references the server's object again within %d frames"), MaxCorrectionTicks), bCorrected);
			TestTrue(TEXT("the server's Target never changed"), ReadReference(ServerProbe, "Target") == ServerTarget);
		});

		It("a reference whose object is garbage is restored as null and stays null", [this]()
		{
			TestGarbageTargetRestoresNull(/*bCollectGarbage*/ false);
		});

		It("a reference whose object is collected is restored as null and stays null", [this]()
		{
			TestGarbageTargetRestoresNull(/*bCollectGarbage*/ true);
		});
	});
}

} // namespace CadenceSceneGraphTests

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
