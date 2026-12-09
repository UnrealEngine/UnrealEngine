// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "E2E/MTFInProcessRoles.h"

#include "E2E/MTFDeferredReply.h"
#include "E2E/MTFEnv.h"
#include "E2E/MTFHandleResolveCache.h"
#include "E2E/MTFInProcessTestHook.h"
#include "E2E/MTFLocalOpScope.h"
#include "E2E/MTFOpDispatcher.h"
#include "E2E/MTFWaitHeartbeat.h"
#include "E2E/MTFWorkerStateChannels.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/EditorEngineDelegates.h"
#include "Editor/UnrealEdEngine.h"
#include "Interfaces/IMainFrameModule.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "GameFramework/GameModeBase.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#if WITH_MODULAR_TEST_RUNNER
#include "IAutomationControllerModule.h"
#endif
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Timespan.h"
#include "Modules/ModuleManager.h"
#include "MTFScopedSuspendErrorCapture.h"
#include "MTFTimeoutSettings.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Tickable.h"
#include "UnrealEngine.h"
#include "UObject/ObjectKey.h"
#include "HAL/ThreadSafeBool.h"
#include "LevelEditor.h"
#include "UnrealEdGlobals.h"
#include "WorldTickDriver.h"

DEFINE_LOG_CATEGORY_STATIC(LogMTFE2EInProc, Log, All);

static TAutoConsoleVariable<int32> CVarMTFInProcessAttachToPIE(
	TEXT("MTF.InProcess.AttachToPIE"),
	0,
	TEXT("InProcess backend with a PIE session already running. 0: wait for it to end, then start our own. ")
	TEXT("1: adopt it if one is running, else start our own. 2: adopt it, skip the suite if none is running. Adopts Play As Client sessions only; an adopted session is left running. ")
	TEXT("Clients beyond the suite's stay connected, so server-side client counts include them. ")
	TEXT("Start runs with ModularTest.Run or Session Frontend; a plain Automation RunTests ends the PIE before the run starts."));

static TAutoConsoleVariable<float> CVarMTFInProcessTickDeltaSeconds(
	TEXT("MTF.InProcess.TickDeltaSeconds"),
	1.0f / 60.0f,
	TEXT("InProcess backend: the world delta time of each tick while a test waits, in seconds. The default 1/60 gives fixed 60 Hz steps whatever the real speed of the loop. ")
	TEXT("0: the real elapsed time since the previous tick (kept between 0.0001 and 1 s), so timers and movement run at the speed the host manages."));

namespace UE::MTF::Internal
{
	using FLocalTickUntil = TFunctionRef<bool(FStringView Label, TFunctionRef<bool()> Predicate, double CapSeconds)>;

	static float ResolveInProcessTickDelta(float ConfiguredSeconds, double RealElapsedSeconds);
	static float AdvanceInProcessTickClock(double& LastTickSeconds, float ConfiguredSeconds, double NowSeconds);
	static bool ShouldKeepWaiting(bool bFirstPass, bool bSuppressed, double NowSeconds, double DeadlineSeconds);
	static bool WaitLocalDefer(FLocalTickUntil TickUntil, double CapSeconds, TFunctionRef<bool()> Predicate, const FMTFDeferOptions& Options, FString& OutTimeoutText);
	static bool WaitLocalFrame(FLocalTickUntil TickUntil, double CapSeconds, int64 TargetFrame, FString& OutFailureText);
	static EAdoptedSessionStagingVerdict EvaluateAdoptedSessionStaging(const FAdoptedSessionStagingInputs& Inputs);
}

static TAutoConsoleVariable<bool> CVarMTFInProcessPlayInViewport(
	TEXT("MTF.InProcess.PlayInViewport"),
	false,
	TEXT("InProcess backend in an editor that renders: play the first PIE client in the level viewport instead of a new window."));

namespace UE::MTF::Internal
{
	// AddPendingLateJoinClient and PlayInEditorSessionInfo are protected on UEditorEngine. Explicit template
	// instantiation grants access without an engine API touch (CWG141 resolution; standards-compliant).
	template <auto MemberPtr>
	struct TAddPendingLateJoinClientPtrCarrier
	{
		friend constexpr auto GetAddPendingLateJoinClientMemberPtr() { return MemberPtr; }
	};
	constexpr auto GetAddPendingLateJoinClientMemberPtr();
	template struct TAddPendingLateJoinClientPtrCarrier<&UEditorEngine::AddPendingLateJoinClient>;

	template <auto MemberPtr>
	struct TPlayInEditorSessionInfoPtrCarrier
	{
		friend constexpr auto GetPlayInEditorSessionInfoMemberPtr() { return MemberPtr; }
	};
	constexpr auto GetPlayInEditorSessionInfoMemberPtr();
	template struct TPlayInEditorSessionInfoPtrCarrier<&UEditorEngine::PlayInEditorSessionInfo>;

	template <auto MemberPtr>
	struct TCancelPendingPtrCarrier
	{
		friend constexpr auto GetCancelPendingMemberPtr() { return MemberPtr; }
	};
	constexpr auto GetCancelPendingMemberPtr();
	template struct TCancelPendingPtrCarrier<static_cast<void (UEngine::*)(FWorldContext&)>(&UEngine::CancelPending)>;

	// PlayOnLocalPCSessions is protected; its entries outlive exited processes until the next PIE start.
	template <auto MemberPtr>
	struct TPlayOnLocalPCSessionsPtrCarrier
	{
		friend constexpr auto GetPlayOnLocalPCSessionsMemberPtr() { return MemberPtr; }
	};
	constexpr auto GetPlayOnLocalPCSessionsMemberPtr();
	template struct TPlayOnLocalPCSessionsPtrCarrier<&UEditorEngine::PlayOnLocalPCSessions>;

	static bool IsNewProcessSessionRunning();
}

// RequestPlaySession queues for next editor tick and fires PostPIEStarted when ready.
// SOverlay attaches and project GameInstance hooks run in their normal order.
class FMTFInProcessBackend : public IMTFBackendState
{
public:
	enum class EStartupPhase : uint8
	{
		Queued,     // prior InProcess session still tearing down; requesting now would race CancelRequestPlaySession
		Pending,    // our RequestPlaySession is in flight; waiting for PostPIEStarted
		Ready,
		Failed,
		Skipped,    // host cannot run PIE (no level editor viewport); world test skips
		Finalized
	};

	TWeakObjectPtr<UMTFEnv> OwningEnv;
	int32 RequestedClientCount = 0;
	EStartupPhase Phase = EStartupPhase::Queued;
	bool bRequestedOwnPIE = false;
	// The queued request's own copy of PlaySettings; a later RequestPlaySession replaces the request and its copy.
	TWeakObjectPtr<ULevelEditorPlaySettings> OwnRequestPlaySettings;
	TWeakObjectPtr<UGameInstance> OwnServerGameInstance;
	FString FailureReason;
	FString SkipReason;
	double StartTimeSeconds = 0.0;

	// Kept across TickUntilLambda calls so the first tick of a wait, and the loop after a nested wait, see the real time since the last tick.
	double LastTickSeconds = FPlatformTime::Seconds();

	static constexpr double LocalFrameWaitSeconds = 30.0;

	FDelegateHandle PostStartedHandle;
	FDelegateHandle CancelledHandle;
	FDelegateHandle NetworkFailureHandle;
	FDelegateHandle TravelFailureHandle;

	FString ClientConnectFailureReason;
	FString LastStagingShortfall;
	bool bConnectWindowClosed = false;
	bool bAwaitingDeferredPIEInstances = false;

	// Held through pre-start; PlaySettings rooted via AddReferencedObjects below.
	FRequestPlaySessionParams Params;
	TObjectPtr<ULevelEditorPlaySettings> PlaySettings;

	TObjectPtr<UMTFServerRole_InProcess> StagedServer;
	TArray<TObjectPtr<UMTFClientRole_InProcess>> StagedClients;

	// Test-only injection point; null = default in-process roles.
	TSubclassOf<UMTFServerRole> ServerRoleClassOverride;
	TSubclassOf<UMTFClientRole> ClientRoleClassOverride;

	TArray<FString> AppliedCVarOverrideNames;

	// Late-dispatched Slate lambdas may outlive us; dtor flips *Alive=false first, lambdas check before touching `this`.
	TSharedRef<FThreadSafeBool, ESPMode::ThreadSafe> Alive = MakeShared<FThreadSafeBool, ESPMode::ThreadSafe>(true);

	// Guards reentrant TickAllStagedWorlds: timer / replication / gameplay code firing inside
	// World->Tick may call back into Env::TickUntil. UWorld::bInTick fires its own ensure on
	// reentrant World->Tick, so we drop reentrant invocations here before reaching that path.
	bool bInTickAllStagedWorlds = false;

	TArray<TWeakObjectPtr<UGameInstance>> KnownClientGameInstances;
	TOptional<int32> PendingAdditionalClientIdx;
	double AdditionalClientStartTime = 0.0;

	// Terminal late-join failures, keyed by slot index. Outlives the pending state (which AbandonPendingAdditionalClient resets) so the waiter can report the reason; cleared per-It in ResetPerTestState.
	TMap<int32, FString> FailedAdditionalClients;

	FMTFRoleSetupOp StoredCleanupOp;
	bool bHasStoredCleanupOp = false;
	bool bAdditionalClientStaged = false;

	// PIE has no single-instance teardown, so abandoned late-join instances idle on ParkMapURL until suite EndPlayMap.
	TArray<TObjectPtr<UMTFClientRole_InProcess>> ParkedClients;
	// Parked worlds seen settled, or given up on after one settle cap; the reset waits on each world at most once.
	TSet<TObjectKey<UWorld>> SettledParkedWorlds;
	FString ParkMapURL;
	FString ServerConnectURL;
	TWeakObjectPtr<UNetConnection> PendingReclaimOldConnection;

	// RequestLateJoin has no cancel: an abandoned-while-pending spawn still materializes, so gate fresh drains to avoid double-spawning a ghost.
	int32 OutstandingLateJoinSpawns = 0;

	// MTF.InProcess.AttachToPIE, read at Create. Adopted sessions are the user's: never end, park or late-join.
	int32 AttachMode = 0;
	bool bAttached = false;

	// The suite's own declarations; the resolved config's framework fallbacks would never match a user's session.
	FString DeclaredServerMap;
	TSubclassOf<AGameModeBase> DeclaredServerGameMode;

	// Adopted session's clients beyond the topology; ticked through our waits so they stay connected.
	TArray<TWeakObjectPtr<UGameInstance>> UnadoptedClientInstances;

	void AdoptRunningPIESession();
	bool IsAdoptedSessionFullyStarted() const;
	bool CanStageAdoptedSession(UGameInstance* ServerGameInstance, const TArray<UGameInstance*>& ClientGameInstances);

	void ResetPendingAdditionalClient()
	{
		PendingAdditionalClientIdx.Reset();
		bAdditionalClientStaged = false;
		PendingReclaimOldConnection.Reset();

		// The snapshot must outlive an uncancelable in-flight spawn, or the next request's adoption scan reads every existing client as unknown and adopts the baseline client.
		if (OutstandingLateJoinSpawns == 0)
		{
			KnownClientGameInstances.Reset();
		}
	}

	// The role a client cleanup op runs as on abandon, so SetStateChannel inside it uses that role's channels as on a worker. Null before the joining client is staged.
	// No scope for server ops (the public API makes client setup ops only) and none for init ops (they run before the client exists).
	UObject* GetPendingClientRole() const
	{
		const bool bJoiningClientStaged = PendingAdditionalClientIdx.IsSet() && StagedClients.IsValidIndex(PendingAdditionalClientIdx.GetValue());
		return bJoiningClientStaged ? StagedClients[PendingAdditionalClientIdx.GetValue()].Get() : nullptr;
	}

	void DispatchStoredCleanupOpIfPresent()
	{
		if (!bHasStoredCleanupOp || !StoredCleanupOp.IsSet())
		{
			return;
		}

		TMap<uint64, UE::MTF::FOpHandler>& CleanupRegistry = StoredCleanupOp.bServerSide
			? UE::MTF::GetServerOpRegistry()
			: UE::MTF::GetClientOpRegistry();
		UE::MTF::FOpHandler* CleanupHandler = CleanupRegistry.Find(static_cast<uint64>(StoredCleanupOp.OpHash));

		if (CleanupHandler == nullptr || CleanupHandler->TrampolineFn == nullptr)
		{
			UE_LOGF(LogMTFE2EInProc, Error, "DispatchStoredCleanupOpIfPresent: CleanupOp hash=%llu not registered in %ls registry", static_cast<uint64>(StoredCleanupOp.OpHash), StoredCleanupOp.bServerSide ? TEXT("server") : TEXT("client"));
		}
		else
		{
			UWorld* CleanupWorld = GEditor != nullptr ? GEditor->GetEditorWorldContext().World() : nullptr;
			FString CleanupErrorText;
			TArray<uint8> CleanupReplyBytes;
			{
				const UE::MTF::Private::FMTFLocalOpScope LocalOpScope(StoredCleanupOp.bServerSide ? nullptr : GetPendingClientRole());
				CleanupHandler->TrampolineFn(CleanupWorld, StoredCleanupOp.MarshalledArgs, CleanupReplyBytes, CleanupErrorText);
			}

			if (!CleanupErrorText.IsEmpty())
			{
				UE_LOGF(LogMTFE2EInProc, Error, "DispatchStoredCleanupOpIfPresent: CleanupOp hash=%llu failed: %ls", static_cast<uint64>(StoredCleanupOp.OpHash), *CleanupErrorText);
			}
		}

		StoredCleanupOp = FMTFRoleSetupOp{};
		bHasStoredCleanupOp = false;
	}

	void AbandonPendingAdditionalClient()
	{
		DispatchStoredCleanupOpIfPresent();

		if (PendingAdditionalClientIdx.IsSet())
		{
			const int32 PendingIdx = PendingAdditionalClientIdx.GetValue();

			if (UMTFEnv* Env = OwningEnv.Get())
			{
				Env->AbandonAdditionalClientSlot(PendingIdx);
			}
		}

		ResetPendingAdditionalClient();
	}

	void ParkAdditionalClient(int32 Index)
	{
		if (!StagedClients.IsValidIndex(Index) || StagedClients[Index] == nullptr)
		{
			return;
		}

		UMTFClientRole_InProcess* ParkingClient = StagedClients[Index];
		// The parked role leaves StagedClients, so ResetPerTestState no longer reaches it.
		ParkingClient->ClearLocalStateChannels();
		UWorld* ParkingWorld = ParkingClient->GetHandlerWorld();

		if (ParkingWorld == nullptr)
		{
			StagedClients[Index] = nullptr;
			return;
		}

		// Client travel is the orderly session-leave flow; a deliberate travel never enters the network-failure fallback path.
		// Assumes the park map package is resident (it booted the session); if LoadMap ever failed, engine travel-failure handling would fall back to the game default map.
		if (!ParkMapURL.IsEmpty() && GEngine != nullptr)
		{
			GEngine->SetClientTravel(ParkingWorld, *ParkMapURL, TRAVEL_Absolute);
		}

		ParkedClients.Add(ParkingClient);
		StagedClients[Index] = nullptr;

		UE_LOGF(LogMTFE2EInProc, Display, "ParkAdditionalClient: slot %d parked for re-claim via travel to '%ls'", Index, *ParkMapURL);
	}

	bool IsGameInstanceTracked(const UGameInstance* GameInst) const
	{
		if (StagedServer != nullptr && StagedServer->GameInstance.Get() == GameInst)
		{
			return true;
		}

		for (const UMTFClientRole_InProcess* Staged : StagedClients)
		{
			if (Staged != nullptr && Staged->GameInstance.Get() == GameInst)
			{
				return true;
			}
		}

		for (const UMTFClientRole_InProcess* Parked : ParkedClients)
		{
			if (Parked != nullptr && Parked->GameInstance.Get() == GameInst)
			{
				return true;
			}
		}

		return false;
	}

	void ParkUntrackedClientInstances()
	{
		if (GEngine == nullptr)
		{
			return;
		}

		for (const FWorldContext& Ctx : GEngine->GetWorldContexts())
		{
			if (Ctx.WorldType != EWorldType::PIE || Ctx.OwningGameInstance == nullptr || Ctx.World() == nullptr)
			{
				continue;
			}

			const ENetMode CtxNetMode = Ctx.World()->GetNetMode();
			if (CtxNetMode == NM_DedicatedServer || CtxNetMode == NM_ListenServer)
			{
				continue;
			}
			if (IsGameInstanceTracked(Ctx.OwningGameInstance))
			{
				continue;
			}

			// An unadopted late-join may still be mid-connect; cancel it so the park settles instead of racing a doomed travel.
			if (Ctx.PendingNetGame != nullptr)
			{
				if (FWorldContext* MutableCtx = GEngine->GetWorldContextFromWorld(Ctx.World()))
				{
					(GEngine->*UE::MTF::Internal::GetCancelPendingMemberPtr())(*MutableCtx);
				}
			}

			UMTFClientRole_InProcess* OrphanRole = NewObject<UMTFClientRole_InProcess>(OwningEnv.IsValid() ? static_cast<UObject*>(OwningEnv.Get()) : GetTransientPackage());
			OrphanRole->GameInstance = Ctx.OwningGameInstance;

			UWorld* OrphanWorld = OrphanRole->GetHandlerWorld();
			if (OrphanWorld != nullptr && !ParkMapURL.IsEmpty())
			{
				GEngine->SetClientTravel(OrphanWorld, *ParkMapURL, TRAVEL_Absolute);
			}

			ParkedClients.Add(OrphanRole);
			UE_LOGF(LogMTFE2EInProc, Warning, "ResetPerTestState: parked an untracked late-join client instance left behind by the previous test");
		}
	}

	bool IsParkedWorldSettled(UWorld* ParkedWorld) const
	{
		UNetDriver* ParkedNetDriver = ParkedWorld->GetNetDriver();
		if (ParkedNetDriver != nullptr && ParkedNetDriver->ServerConnection != nullptr)
		{
			return false;
		}

		FWorldContext* ParkedCtx = GEngine != nullptr ? GEngine->GetWorldContextFromWorld(ParkedWorld) : nullptr;
		if (ParkedCtx != nullptr && (ParkedCtx->PendingNetGame != nullptr || !ParkedCtx->TravelURL.IsEmpty()))
		{
			return false;
		}

		return true;
	}

	// A world seen settled once stays settled: later resets do not wait on it again.
	bool AreParkedClientsSettled()
	{
		for (const UMTFClientRole_InProcess* Parked : ParkedClients)
		{
			UWorld* ParkedWorld = Parked != nullptr ? Parked->GetHandlerWorld() : nullptr;
			if (ParkedWorld == nullptr || SettledParkedWorlds.Contains(ParkedWorld))
			{
				continue;
			}

			if (!IsParkedWorldSettled(ParkedWorld))
			{
				return false;
			}
			SettledParkedWorlds.Add(ParkedWorld);
		}

		// The server runs its close handling (logout, player controller teardown) a tick after the departing client releases its connection; settling on the client side alone leaks that handling's log spew into the next test's capture window.
		UWorld* ServerWorld = StagedServer != nullptr ? StagedServer->GetHandlerWorld() : nullptr;
		UNetDriver* ServerNetDriver = ServerWorld != nullptr ? ServerWorld->GetNetDriver() : nullptr;

		if (ServerNetDriver != nullptr)
		{
			int32 ConnectedStagedClients = 0;

			for (const UMTFClientRole_InProcess* Staged : StagedClients)
			{
				UWorld* StagedWorld = Staged != nullptr ? Staged->GetHandlerWorld() : nullptr;
				UNetDriver* StagedNetDriver = StagedWorld != nullptr ? StagedWorld->GetNetDriver() : nullptr;

				if (StagedNetDriver != nullptr && StagedNetDriver->ServerConnection != nullptr)
				{
					++ConnectedStagedClients;
				}
			}

			if (ServerNetDriver->ClientConnections.Num() > ConnectedStagedClients)
			{
				return false;
			}
		}

		return true;
	}

	// After a failed settle: one error per parked world still unsettled, and no later reset waits on it again (a client that never finishes its travel costs the cap once). Returns the count.
	// No test: needs a parked client whose travel never finishes.
	int32 GiveUpOnUnsettledParkedWorlds(double SettleCap)
	{
		int32 GivenUp = 0;
		for (const UMTFClientRole_InProcess* Parked : ParkedClients)
		{
			UWorld* ParkedWorld = Parked != nullptr ? Parked->GetHandlerWorld() : nullptr;
			if (ParkedWorld == nullptr || SettledParkedWorlds.Contains(ParkedWorld))
			{
				continue;
			}

			if (!IsParkedWorldSettled(ParkedWorld))
			{
				UE_LOGF(LogMTFE2EInProc, Error, "ResetPerTestState: parked client world '%ls' did not settle within %.0fs (still connected or still travelling); later tests do not wait on it", *ParkedWorld->GetName(), SettleCap);
				++GivenUp;
			}
			SettledParkedWorlds.Add(ParkedWorld);
		}
		return GivenUp;
	}

	virtual void AbandonAdditionalClient(int32 ReservedIdx) override
	{
		if (PendingAdditionalClientIdx.IsSet() && PendingAdditionalClientIdx.GetValue() == ReservedIdx)
		{
			DispatchStoredCleanupOpIfPresent();
			ParkAdditionalClient(ReservedIdx);
			ResetPendingAdditionalClient();
			return;
		}

		ParkAdditionalClient(ReservedIdx);
	}

	virtual void ResetPerTestState() override
	{
		// First, as the MP reset does: the finished test's Fills must not run on the settle ticks below.
		ClearStagedStateChannels();

		AbandonPendingAdditionalClient();

		for (int32 Index = RequestedClientCount; Index < StagedClients.Num(); ++Index)
		{
			ParkAdditionalClient(Index);
		}

		// Adopted sessions' extra clients are the user's: parking would travel them away.
		if (!bAttached)
		{
			ParkUntrackedClientInstances();
		}

		// A drain abandoned mid-flight must not gate the next test's fresh drain; anything it spawned is tracked by now or gets swept on a later reset.
		OutstandingLateJoinSpawns = 0;

		if (!bAttached && !UE::MTF::AreTimeoutsSuppressed() && !AreParkedClientsSettled())
		{
			const UMTFTimeoutSettings* Settings = UMTFTimeoutSettings::Get();
			const double SettleCap = Settings->InProcessStartupSeconds * UE::MTF::GetEffectiveTimeoutScale();

			bool bSettled = false;

			{
				// The server's departure handling (logout, player controller teardown) spews during the drain.
				[[maybe_unused]] FMTFScopedSuspendErrorCapture SuppressDepartureNoise;

				// Runs inside the owning test's EndTest phase: drain noise and a failed settle land on the leaking test's window, never the next test's.
				bSettled = TickUntilLambda(TEXT("parked clients settle"), [this]() -> bool { return AreParkedClientsSettled(); }, SettleCap);
			}

			if (!bSettled && (GiveUpOnUnsettledParkedWorlds(SettleCap) == 0))
			{
				UE_LOGF(LogMTFE2EInProc, Error, "ResetPerTestState: parked clients did not settle within %.0fs; leaked state may bleed into the next test", SettleCap);
			}
		}

		FailedAdditionalClients.Reset();
		ClientConnectFailureReason.Reset();
		bConnectWindowClosed = true;
		UE::MTF::Private::FMTFHandleResolveCache::Get().Clear();
	}

#if !UE_BUILD_SHIPPING
	virtual void ResetWorkerMetricValuesForTest() override
	{
		ClearStagedStateChannels();
	}
#endif

	// A test never inherits the previous test's channels or undrained states (the worker does the same through the ResetMetrics op).
	void ClearStagedStateChannels()
	{
		if (StagedServer != nullptr)
		{
			StagedServer->ClearLocalStateChannels();
		}
		for (UMTFClientRole_InProcess* StagedClient : StagedClients)
		{
			if (StagedClient != nullptr)
			{
				StagedClient->ClearLocalStateChannels();
			}
		}
	}

	// Suites that connect clients themselves never trip the all-connected close, so the test-start edge bounds the watch to suite setup.
	virtual void NotifyTestStarting() override
	{
		bConnectWindowClosed = true;
	}

	virtual bool IsShutdownComplete() const override
	{
		if (IsEngineExitRequested())
		{
			return true;
		}

		return bAttached || GEditor == nullptr || GEditor->PlayWorld == nullptr;
	}

	virtual void AddReferencedObjects(FReferenceCollector& Collector) override
	{
		Collector.AddReferencedObject(PlaySettings);
		Collector.AddReferencedObject(StagedServer);
		Collector.AddReferencedObjects(StagedClients);
		Collector.AddReferencedObjects(ParkedClients);
	}
	virtual FString GetReferencerName() const override { return TEXT("FMTFInProcessBackend"); }
	virtual bool IsInitFailed() const override { return Phase == EStartupPhase::Failed || !ClientConnectFailureReason.IsEmpty(); }
	virtual FString GetInitFailureReason() const override { return FailureReason.IsEmpty() ? ClientConnectFailureReason : FailureReason; }
	virtual bool IsInitSkipped() const override { return Phase == EStartupPhase::Skipped; }
	virtual FString GetInitSkipReason() const override { return SkipReason; }
	virtual double GetCostMultiplier() const override { return 1.0; }

	virtual bool RequestAdditionalClient(int32 ReservedIdx, const FMTFRoleSetupOp& InInitOp, const FMTFRoleSetupOp& InCleanupOp) override
	{
		// Refuse before the init op runs.
		if (bAttached)
		{
			return RequestAdditionalClient(ReservedIdx);
		}

		if (InInitOp.IsSet())
		{
			TMap<uint64, UE::MTF::FOpHandler>& InitRegistry = InInitOp.bServerSide
				? UE::MTF::GetServerOpRegistry()
				: UE::MTF::GetClientOpRegistry();
			UE::MTF::FOpHandler* InitHandler = InitRegistry.Find(static_cast<uint64>(InInitOp.OpHash));

			if (InitHandler == nullptr || InitHandler->TrampolineFn == nullptr)
			{
				UE_LOGF(LogMTFE2EInProc, Error, "RequestAdditionalClient: InitOp hash=%llu not registered in %ls registry", static_cast<uint64>(InInitOp.OpHash), InInitOp.bServerSide ? TEXT("server") : TEXT("client"));
				return false;
			}

			UWorld* InitWorld = GEditor != nullptr ? GEditor->GetEditorWorldContext().World() : nullptr;
			FString InitErrorText;
			TArray<uint8> InitReplyBytes;
			InitHandler->TrampolineFn(InitWorld, InInitOp.MarshalledArgs, InitReplyBytes, InitErrorText);

			if (!InitErrorText.IsEmpty())
			{
				UE_LOGF(LogMTFE2EInProc, Error, "RequestAdditionalClient: InitOp hash=%llu failed: %ls", static_cast<uint64>(InInitOp.OpHash), *InitErrorText);
				return false;
			}

			UE_LOGF(LogMTFE2EInProc, Display, "RequestAdditionalClient: InitOp hash=%llu dispatched OK", static_cast<uint64>(InInitOp.OpHash));
		}

		DispatchStoredCleanupOpIfPresent();

		StoredCleanupOp = InCleanupOp;
		bHasStoredCleanupOp = InCleanupOp.IsSet();

		return RequestAdditionalClient(ReservedIdx);
	}

	virtual bool RequestAdditionalClient(int32 ReservedIdx) override
	{
		if (bAttached)
		{
			UE_LOGF(LogMTFE2EInProc, Error, "RequestAdditionalClient: late join is not supported in an adopted PIE session; the extra PIE client would stay after the run");
			return false;
		}
		if (Phase != EStartupPhase::Finalized)
		{
			UE_LOGF(LogMTFE2EInProc, Error, "RequestAdditionalClient: backend not finalized (phase=%d)", static_cast<int32>(Phase));
			return false;
		}
		if (PendingAdditionalClientIdx.IsSet())
		{
			UE_LOGF(LogMTFE2EInProc, Error, "RequestAdditionalClient: a previous request is still pending at idx %d", PendingAdditionalClientIdx.GetValue());
			return false;
		}
		if (GEditor == nullptr)
		{
			UE_LOGF(LogMTFE2EInProc, Error, "RequestAdditionalClient: GEditor unavailable");
			return false;
		}

		TOptional<FPlayInEditorSessionInfo>& SessionInfoRef = GEditor->*UE::MTF::Internal::GetPlayInEditorSessionInfoMemberPtr();
		if (!SessionInfoRef.IsSet())
		{
			UE_LOGF(LogMTFE2EInProc, Error, "RequestAdditionalClient: PlayInEditorSessionInfo not set; cannot late-join without an active InProcess session");
			return false;
		}

		while (ParkedClients.Num() > 0)
		{
			UMTFClientRole_InProcess* Candidate = ParkedClients.Pop();
			if (Candidate == nullptr || Candidate->GetHandlerWorld() == nullptr)
			{
				continue;
			}
			if (ServerConnectURL.IsEmpty())
			{
				ParkedClients.Add(Candidate);
				break;
			}

			UWorld* CandidateWorld = Candidate->GetHandlerWorld();
			UNetDriver* CandidateNetDriver = CandidateWorld->GetNetDriver();
			PendingReclaimOldConnection.Reset();
			if (CandidateNetDriver != nullptr)
			{
				PendingReclaimOldConnection = CandidateNetDriver->ServerConnection;
			}

			CandidateWorld->SetShouldTick(true);
			GEngine->SetClientTravel(CandidateWorld, *ServerConnectURL, TRAVEL_Absolute);

			Candidate->SetIndex(ReservedIdx);
			if (StagedClients.Num() <= ReservedIdx)
			{
				StagedClients.SetNum(ReservedIdx + 1);
			}
			StagedClients[ReservedIdx] = Candidate;

			AdditionalClientStartTime = FPlatformTime::Seconds();
			PendingAdditionalClientIdx = ReservedIdx;
			bAdditionalClientStaged = true;

			UE_LOGF(LogMTFE2EInProc, Display, "RequestAdditionalClient: re-claimed a parked client for slot %d", ReservedIdx);
			return true;
		}

		if (OutstandingLateJoinSpawns == 0)
		{
			TArray<TWeakObjectPtr<UGameInstance>> LocalKnownClientGameInstances;
			for (const FWorldContext& Ctx : GEngine->GetWorldContexts())
			{
				if (Ctx.WorldType != EWorldType::PIE)
				{
					continue;
				}
				UWorld* World = Ctx.World();
				UGameInstance* GameInst = Ctx.OwningGameInstance;
				if (World == nullptr || GameInst == nullptr)
				{
					continue;
				}
				if (World->GetNetMode() == NM_Client)
				{
					LocalKnownClientGameInstances.Add(GameInst);
				}
			}

			// RequestLateJoin sets PlayInEditorSessionInfo->bLateJoinRequested; UEditorEngine::Tick drains it next frame.
			// We cannot drive GEditor->Tick from inside FEngineLoop::Tick (re-enters EmitDynamicResolutionEvent), so run
			// the drain block ourselves via the CWG141 carrier.
			GEditor->RequestLateJoin();
			if (SessionInfoRef->bLateJoinRequested)
			{
				(GEditor->*UE::MTF::Internal::GetAddPendingLateJoinClientMemberPtr())();
			}

			KnownClientGameInstances = MoveTemp(LocalKnownClientGameInstances);
			++OutstandingLateJoinSpawns;

			UE_LOGF(LogMTFE2EInProc, Display, "RequestAdditionalClient: InProcess late-join requested at slot %d", ReservedIdx);
		}
		else
		{
			UE_LOGF(LogMTFE2EInProc, Display, "RequestAdditionalClient: reusing in-flight late-join spawn for slot %d", ReservedIdx);
		}

		AdditionalClientStartTime = FPlatformTime::Seconds();
		PendingAdditionalClientIdx = ReservedIdx;
		bAdditionalClientStaged = false;

		return true;
	}

	virtual bool TryFinalizeAdditionalClient(int32 Index, TObjectPtr<UMTFClientRole>& OutClient) override
	{
		if (!PendingAdditionalClientIdx.IsSet() || PendingAdditionalClientIdx.GetValue() != Index)
		{
			return false;
		}

		UMTFEnv* Env = OwningEnv.Get();
		if (Env == nullptr)
		{
			UE_LOGF(LogMTFE2EInProc, Error, "TryFinalizeAdditionalClient: env null");
			AbandonPendingAdditionalClient();
			return false;
		}

		const UMTFTimeoutSettings* Settings = UMTFTimeoutSettings::Get();
		const double LateJoinCap = Settings->InProcessStartupSeconds * UE::MTF::GetEffectiveTimeoutScale();
		if (!UE::MTF::AreTimeoutsSuppressed() && FPlatformTime::Seconds() - AdditionalClientStartTime > LateJoinCap)
		{
			const FString LateJoinFailureReason = bAdditionalClientStaged
				? FString::Printf(TEXT("late-join client staged but never connected within %.0fs; the server rejected the join (e.g. the match has already started)"), LateJoinCap)
				: FString::Printf(TEXT("no new client world appeared within %.0fs"), LateJoinCap);

			UE_LOGF(LogMTFE2EInProc, Error, "TryFinalizeAdditionalClient: late-join slot %d failed: %ls", Index, *LateJoinFailureReason);

			FailedAdditionalClients.Add(Index, LateJoinFailureReason);
			OutstandingLateJoinSpawns = 0;
			AbandonPendingAdditionalClient();
			return false;
		}

		if (!bAdditionalClientStaged)
		{
			UGameInstance* NewGameInstance = nullptr;
			for (const FWorldContext& Ctx : GEngine->GetWorldContexts())
			{
				if (Ctx.WorldType != EWorldType::PIE)
				{
					continue;
				}
				UWorld* World = Ctx.World();
				UGameInstance* GameInst = Ctx.OwningGameInstance;
				if (World == nullptr || GameInst == nullptr)
				{
					continue;
				}
				if (World->GetNetMode() != NM_Client)
				{
					continue;
				}

				bool bAlreadyKnown = false;
				for (const TWeakObjectPtr<UGameInstance>& Known : KnownClientGameInstances)
				{
					if (Known.Get() == GameInst)
					{
						bAlreadyKnown = true;
						break;
					}
				}
				if (!bAlreadyKnown)
				{
					NewGameInstance = GameInst;
					break;
				}
			}

			if (NewGameInstance == nullptr)
			{
				return false;
			}

			UClass* LateJoinClientClass = ClientRoleClassOverride != nullptr ? ClientRoleClassOverride.Get() : UMTFClientRole_InProcess::StaticClass();
			UMTFClientRole_InProcess* NewClient = NewObject<UMTFClientRole_InProcess>(Env, LateJoinClientClass);
			NewClient->GameInstance = NewGameInstance;
			NewClient->SetIndex(Index);
			if (StagedClients.Num() <= Index)
			{
				StagedClients.SetNum(Index + 1);
			}
			StagedClients[Index] = NewClient;
			bAdditionalClientStaged = true;
			OutstandingLateJoinSpawns = FMath::Max(0, OutstandingLateJoinSpawns - 1);
			UE_LOGF(LogMTFE2EInProc, Display, "TryFinalizeAdditionalClient: new InProcess client GameInstance staged at slot %d", Index);
		}

		UMTFClientRole_InProcess* StagedClient = StagedClients[Index];
		if (StagedClient == nullptr || !StagedClient->IsConnected())
		{
			return false;
		}

		if (PendingReclaimOldConnection.IsValid())
		{
			UWorld* CandidateWorld = StagedClient->GetHandlerWorld();
			UNetDriver* CandidateNetDriver = CandidateWorld != nullptr ? CandidateWorld->GetNetDriver() : nullptr;
			if (CandidateNetDriver == nullptr || CandidateNetDriver->ServerConnection == PendingReclaimOldConnection.Get())
			{
				return false;
			}
		}

		// The PIE server is stable for the suite lifetime, so the first captured connect URL stays valid for every re-claim.
		UWorld* ConnectedWorld = StagedClient->GetHandlerWorld();
		UNetDriver* ConnectedNetDriver = ConnectedWorld != nullptr ? ConnectedWorld->GetNetDriver() : nullptr;
		if (ConnectedNetDriver != nullptr && ConnectedNetDriver->ServerConnection != nullptr)
		{
			ServerConnectURL = ConnectedNetDriver->ServerConnection->URL.ToString();
		}

		OutClient = StagedClient;
		ResetPendingAdditionalClient();
		UE_LOGF(LogMTFE2EInProc, Display, "TryFinalizeAdditionalClient: late-join client at slot %d connected after %.2fs", Index, FPlatformTime::Seconds() - AdditionalClientStartTime);
		return true;
	}

	virtual bool IsAdditionalClientFailed(int32 Index, FString& OutReason) const override
	{
		if (const FString* Reason = FailedAdditionalClients.Find(Index))
		{
			OutReason = *Reason;
			return true;
		}

		return false;
	}

	// Detach on terminal transitions so late PostPIEStarted can't mutate StagedServer after the suite moved on.
	void UnregisterPIEDelegates()
	{
		if (PostStartedHandle.IsValid())
		{
			UE::Editor::PIE::OnPostStarted.Remove(PostStartedHandle);
			PostStartedHandle.Reset();
		}
		if (CancelledHandle.IsValid())
		{
			UE::Editor::PIE::OnCancel.Remove(CancelledHandle);
			CancelledHandle.Reset();
		}
	}

	void MarkFailed(const FString& Reason)
	{
		FailureReason = Reason;
		Phase = EStartupPhase::Failed;
		UnregisterPIEDelegates();
	}

	void MarkSkipped(const FString& Reason)
	{
		SkipReason = Reason;
		Phase = EStartupPhase::Skipped;
		UnregisterPIEDelegates();
	}

	FMTFInProcessBackend()
	{
		UE::MTF::Private::FLocalWaiters Waiters;
		Waiters.Owner = this;
		Waiters.Defer = [this](TFunctionRef<bool()> Predicate, const UE::MTF::FMTFDeferOptions& Options) -> bool
		{
			FString TimeoutText;
			// No snapshot here: the wait runs inside the op, so the local op scope takes the after-op snapshot once this returns, at the completion frame, like a deferred MP reply.
			const UE::MTF::Private::FMTFLocalWaitScope WaitScope;
			const bool bHeld = UE::MTF::Internal::WaitLocalDefer(
				[this](FStringView Label, TFunctionRef<bool()> WaitPredicate, double CapSeconds) -> bool { return TickUntilLambda(Label, WaitPredicate, CapSeconds); },
				GetLocalWaitCapSeconds(Options.TimeoutSeconds), [&WaitScope, &Predicate]() -> bool { return WaitScope.RunAsWaitingOp(Predicate); }, Options, TimeoutText);
			if (!bHeld)
			{
				UE_LOGF(LogMTFE2EInProc, Error, "%ls", *TimeoutText);
			}
			return bHeld;
		};
		Waiters.Frame = [this](int64 TargetFrame)
		{
			FString FailureText;
			const UE::MTF::Private::FMTFLocalWaitScope WaitScope;
			const bool bReached = UE::MTF::Internal::WaitLocalFrame(
				[this](FStringView Label, TFunctionRef<bool()> WaitPredicate, double CapSeconds) -> bool { return TickUntilLambda(Label, WaitPredicate, CapSeconds); },
				GetLocalWaitCapSeconds(LocalFrameWaitSeconds), TargetFrame, FailureText);
			if (!bReached)
			{
				UE_LOGF(LogMTFE2EInProc, Error, "%ls", *FailureText);
			}
		};
		UE::MTF::Private::ExchangeLocalWaiters(MoveTemp(Waiters));
	}

	virtual ~FMTFInProcessBackend() override
	{
		UE::MTF::Private::ClearLocalWaiters(this);

		// Sentinel flip must precede UnregisterPIEDelegates so late lambdas see `dead` first.
		*Alive = false;

		UnregisterPIEDelegates();
		UnregisterConnectFailureWatch();

		for (const FString& Name : AppliedCVarOverrideNames)
		{
			IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*Name);
			if (CVar != nullptr)
			{
				CVar->Unset(ECVF_SetByGameOverride);
			}
		}
		AppliedCVarOverrideNames.Reset();

		UE::MTF::Private::FMTFHandleResolveCache::Get().Clear();

		// With attach on, end only our own PIE: still starting, or the server GameInstance we staged is still alive. Any other session is
		// the user's (e.g. a cancel before adoption, PIE started after an attach-only skip, or one that replaced ours).
		// Not a world: PlayWorld is reassigned per PIE instance and tick, and client worlds are replaced on travel.
		const bool bStagedOwnSession = !OwnServerGameInstance.IsExplicitlyNull();
		const bool bPlayWorldIsOurs = bRequestedOwnPIE && (!bStagedOwnSession || OwnServerGameInstance.IsValid());
		const bool bUserSession = AttachMode != 0 && !bPlayWorldIsOurs;

		// Our request has not started, so ending play below can't reach it; left queued, an attaching suite would adopt it and never end it.
		const TOptional<FRequestPlaySessionParams> QueuedRequest = GEditor != nullptr ? GEditor->GetPlaySessionRequest() : TOptional<FRequestPlaySessionParams>();
		const bool bOwnRequestQueued = bRequestedOwnPIE && QueuedRequest.IsSet() && OwnRequestPlaySettings.IsValid() && QueuedRequest->EditorPlaySettings == OwnRequestPlaySettings.Get();
		if (AttachMode != 0 && bOwnRequestQueued && GEditor != nullptr)
		{
			UE_LOGF(LogMTFE2EInProc, Display, "Cancelling the PIE request this backend queued; the backend is going away before the session started");
			GEditor->CancelRequestPlaySession();
		}

		if (!bAttached && !bUserSession && GEditor != nullptr && GEditor->PlayWorld != nullptr)
		{
			GEditor->RequestEndPlayMap();
		}
	}

	void TickAllStagedWorlds(float DeltaSeconds)
	{
		// GEditor->Tick from a test re-enters the outer engine tick; tick worlds directly instead.
		if (bInTickAllStagedWorlds)
		{
			return;
		}
		TGuardValue<bool> TickGuard(bInTickAllStagedWorlds, true);

		// UEngine::TickWorldTravel drives PendingNetGame::Tick which advances the connect handshake; without
		// it late-join clients stall forever in our test loop. Each per-role tick is wrapped in
		// FScopedConditionalWorldSwitcher so GWorld is set during tick and restored on scope exit (mirrors
		// the engine's own viewport tick pattern). Worlds tick through TickWorldForContext, as the engine
		// loops do, so an installed world tick driver runs them and sees each frame.
		TSet<const UWorld*> PumpedWorlds;

		if (StagedServer != nullptr)
		{
			if (UGameInstance* ServerGI = StagedServer->GameInstance.Get())
			{
				if (FWorldContext* ServerCtx = ServerGI->GetWorldContext())
				{
					if (UWorld* ServerWorld = ServerCtx->World())
					{
						FScopedConditionalWorldSwitcher ServerSwitcher(ServerWorld);
						GEngine->TickWorldTravel(*ServerCtx, DeltaSeconds);
						if (UWorld* CurrentServerWorld = ServerCtx->World())
						{
							UE::WorldTickDriver::TickWorldForContext(*ServerCtx, LEVELTICK_All, DeltaSeconds);
							CurrentServerWorld->UpdateLevelStreaming();
							PumpedWorlds.Add(CurrentServerWorld);
						}
					}
				}
			}
		}

		for (UMTFClientRole_InProcess* Client : StagedClients)
		{
			if (Client == nullptr)
			{
				continue;
			}
			UGameInstance* ClientGI = Client->GameInstance.Get();
			if (ClientGI == nullptr)
			{
				continue;
			}
			FWorldContext* ClientCtx = ClientGI->GetWorldContext();
			if (ClientCtx == nullptr)
			{
				continue;
			}
			UWorld* ClientWorld = ClientCtx->World();
			if (ClientWorld == nullptr)
			{
				continue;
			}

			FScopedConditionalWorldSwitcher ClientSwitcher(ClientWorld);
			GEngine->TickWorldTravel(*ClientCtx, DeltaSeconds);
			if (UWorld* CurrentClientWorld = ClientCtx->World())
			{
				UE::WorldTickDriver::TickWorldForContext(*ClientCtx, LEVELTICK_All, DeltaSeconds);
				CurrentClientWorld->UpdateLevelStreaming();
				PumpedWorlds.Add(CurrentClientWorld);
			}
		}

		{
			// Parked worlds outlive test boundaries and this pump runs every tick, so their noise cannot attribute to whichever test happens to be running.
			[[maybe_unused]] FMTFScopedSuspendErrorCapture SuppressParkedNoise(EMTFSuppressionOwner::Framework);

			// Parked clients left StagedClients, so this is the only site that pumps their travel; without it AreParkedClientsSettled never flips.
			for (UMTFClientRole_InProcess* Parked : ParkedClients)
			{
				if (Parked == nullptr)
				{
					continue;
				}
				UWorld* ParkedWorld = Parked->GetHandlerWorld();
				if (ParkedWorld == nullptr || PumpedWorlds.Contains(ParkedWorld))
				{
					continue;
				}
				FWorldContext* ParkedCtx = GEngine->GetWorldContextFromWorld(ParkedWorld);
				if (ParkedCtx == nullptr)
				{
					continue;
				}

				FScopedConditionalWorldSwitcher ParkedSwitcher(ParkedWorld);
				GEngine->TickWorldTravel(*ParkedCtx, DeltaSeconds);
				if (UWorld* CurrentParkedWorld = ParkedCtx->World())
				{
					// A settled parked world idles until re-claim: ticking it would run the project's game code (match start) in a world without a server.
					// SetShouldTick also keeps the editor's own PIE tick off it; a re-claim travels into a new world, which ticks.
					// Not SettledParkedWorlds: a world given up as unsettled keeps ticking so its disconnect can finish.
					const bool bParkedSettled = IsParkedWorldSettled(CurrentParkedWorld);
					if (bParkedSettled)
					{
						CurrentParkedWorld->SetShouldTick(false);
					}
					else
					{
						UE::WorldTickDriver::TickWorldForContext(*ParkedCtx, LEVELTICK_All, DeltaSeconds);
						CurrentParkedWorld->UpdateLevelStreaming();
					}
					PumpedWorlds.Add(CurrentParkedWorld);
				}
			}

			// Adopted extra clients have no role: tick them here (noise suppressed above) or they time out during our waits.
			for (const TWeakObjectPtr<UGameInstance>& UnadoptedGI : UnadoptedClientInstances)
			{
				FWorldContext* UnadoptedCtx = UnadoptedGI.IsValid() ? UnadoptedGI->GetWorldContext() : nullptr;
				UWorld* UnadoptedWorld = UnadoptedCtx != nullptr ? UnadoptedCtx->World() : nullptr;
				if (UnadoptedWorld == nullptr || PumpedWorlds.Contains(UnadoptedWorld))
				{
					continue;
				}

				FScopedConditionalWorldSwitcher UnadoptedSwitcher(UnadoptedWorld);
				GEngine->TickWorldTravel(*UnadoptedCtx, DeltaSeconds);
				if (UWorld* CurrentUnadoptedWorld = UnadoptedCtx->World())
				{
					UE::WorldTickDriver::TickWorldForContext(*UnadoptedCtx, LEVELTICK_All, DeltaSeconds);
					CurrentUnadoptedWorld->UpdateLevelStreaming();
					PumpedWorlds.Add(CurrentUnadoptedWorld);
				}
			}
		}

		// UWorld::Tick only ticks world-bound tickables. World-less ones, such as the StreamableManager's deferred completion delegates, would otherwise stall for the whole wait.
		if (!PumpedWorlds.IsEmpty())
		{
			FTickableGameObject::TickObjects(nullptr, LEVELTICK_All, /*bIsPaused=*/false, DeltaSeconds);
		}

		// The wait ticks never reach OnEndFrame: take the role pushes here, as a frame end, stamped with the frame this tick was.
		UE::MTF::Private::RunLocalStatePushFrameEnd();

		// FTimerManager bucket selection, AsyncTrace eviction, and ~200 (GFrameCounter & N) heuristics
		// rely on this advancing; without it timers / async traces stall in our world-tick loop.
		++GFrameCounter;
	}

	// The TickUntilLambda cap of a DeferReplyUntil or op schedule wait: the timeout scale, backend cost and test deadline apply as for UMTFEnv::TickUntil.
	// 0 or less requests no cap of its own; the test deadline (or an enclosing FMTFDeadlineScope) still ends the wait.
	double GetLocalWaitCapSeconds(double RequestedSeconds) const
	{
		if (UE::MTF::AreTimeoutsSuppressed())
		{
			return FTimespan::MaxValue().GetTotalSeconds();
		}

		const UMTFEnv* Env = OwningEnv.Get();
		if (RequestedSeconds <= 0.0)
		{
			return (Env != nullptr) ? Env->Deadline().Remaining() : FTimespan::MaxValue().GetTotalSeconds();
		}

		if (Env == nullptr)
		{
			return RequestedSeconds * UE::MTF::GetEffectiveTimeoutScale();
		}

		FMTFWaitOptions WaitOptions;
		WaitOptions.MaxSeconds = RequestedSeconds;
		return Env->GetTickUntilCapSeconds(WaitOptions);
	}

	// FTSTicker / FAsyncLoading not pumped (reentrancy risk: EndPIE, Slate, async-load callbacks mid-test); for waits depending on those, override UModularTest::IsTestComplete on a UModularTest subclass instead.
	virtual bool TickUntilLambda(FStringView WaitLabel, TFunctionRef<bool()> Predicate, double TimeoutSeconds) override
	{
		UE_LOGF(LogMTFE2EInProc, Verbose, "TickUntil enter: %.*ls (cap %.2fs)", WaitLabel.Len(), WaitLabel.GetData(), TimeoutSeconds);

		// A Python-driven test drives this wait inside FEditorScriptExecutionGuard (GAllowActorScriptExecutionInEditor=true), which makes
		// GetFunctionCallspace route every RPC Local; a client pawn's ServerMove would then run its server handler on a non-authority copy.
		TGuardValue<bool> DisallowScriptExecutionGuard(GAllowActorScriptExecutionInEditor, false);

		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		double LastHeartbeat = FPlatformTime::Seconds();
		bool bFirstPass = true;

		// Map this site's unbounded-wait sentinel onto the heartbeat's non-positive cap.
		FMTFWaitHeartbeat WaitHeartbeat(WaitLabel, UE::MTF::AreTimeoutsSuppressed() ? 0.0 : TimeoutSeconds, FPlatformTime::Seconds());

		while (UE::MTF::Internal::ShouldKeepWaiting(bFirstPass, UE::MTF::AreTimeoutsSuppressed(), FPlatformTime::Seconds(), Deadline))
		{
			bFirstPass = false;
			if (GEngine != nullptr)
			{
				GEngine->DelayGarbageCollection();
			}

			bool bPredicateHeld = false;
			{
				const UE::MTF::Private::FScopedLocalWaitPredicate InsidePredicate;
				bPredicateHeld = Predicate();
			}
			if (bPredicateHeld)
			{
				return true;
			}
			const float TickDeltaSeconds = UE::MTF::Internal::AdvanceInProcessTickClock(LastTickSeconds, CVarMTFInProcessTickDeltaSeconds.GetValueOnGameThread(), FPlatformTime::Seconds());
			TickAllStagedWorlds(TickDeltaSeconds);
			if (UMTFEnv* Env = OwningEnv.Get())
			{
				Env->OnPostWorldsTicked.Broadcast();
			}

			const double Now = FPlatformTime::Seconds();
			if (Now - LastHeartbeat >= 1.0)
			{
#if WITH_MODULAR_TEST_RUNNER
				// Ping replies cannot arrive while this loop holds the game thread, so restart the lost-ping clock.
				// Do not tick the controller here: its pings go unanswered until the loop ends, and FAutomationControllerManager::HandlePongMessage can count the late replies against the next test (UE-405290).
				IAutomationControllerModule& AutomationControllerModule = IAutomationControllerModule::Get();
				AutomationControllerModule.GetAutomationController()->ResetDevicePingTimes();
#endif
				LastHeartbeat = Now;

				WaitHeartbeat.Tick(Now);
			}
		}
		return false;
	}

	virtual bool TryFinalize(TObjectPtr<UMTFServerRole>& OutServer, TArray<TObjectPtr<UMTFClientRole>>& OutClients) override
	{
		if (Phase == EStartupPhase::Finalized)
		{
			if (!bConnectWindowClosed && AreAllRequestedClientsConnected())
			{
				bConnectWindowClosed = true;
			}

			return true;
		}

		const UMTFTimeoutSettings* Settings = UMTFTimeoutSettings::Get();
		const double StartupCap = Settings->InProcessStartupSeconds * UE::MTF::GetEffectiveTimeoutScale();

		if (Phase == EStartupPhase::Queued)
		{
			IMainFrameModule* MainFrame = FModuleManager::GetModulePtr<IMainFrameModule>(TEXT("MainFrame"));
			if (MainFrame == nullptr || !MainFrame->GetParentWindow().IsValid())
			{
				const FString Reason = TEXT("InProcess PIE backend needs the editor main window; run world tests via a child editor");
				UE_LOGF(LogMTFE2EInProc, Display, "%ls", *Reason);
				MarkSkipped(Reason);
				return false;
			}

			// A session that is ending is not adoptable; wait it out below like any prior session.
			const bool bPlaySessionUp = GEditor != nullptr && GEditor->IsPlaySessionInProgress();
			if (AttachMode != 0 && bPlaySessionUp && !GEditor->ShouldEndPlayMap())
			{
				AdoptRunningPIESession();
				return false;
			}
			if (AttachMode == 2 && !bPlaySessionUp)
			{
				const FString Reason = TEXT("MTF.InProcess.AttachToPIE=2 and no PIE session is running; start PIE, then run again");
				UE_LOGF(LogMTFE2EInProc, Display, "%ls", *Reason);
				MarkSkipped(Reason);
				return false;
			}

			// Starting our PIE ends Play in New Process sessions (EndPlayOnLocalPc), and those can't be adopted.
			const bool bNewProcessSessionRunning = UE::MTF::Internal::IsNewProcessSessionRunning();
			if (AttachMode != 0 && bNewProcessSessionRunning)
			{
				const FString Reason = TEXT("A Play in New Process session is running; MTF.InProcess.AttachToPIE adopts Play As Client sessions in this editor only, and starting PIE would end it");
				UE_LOGF(LogMTFE2EInProc, Error, "%ls", *Reason);
				MarkFailed(Reason);
				return false;
			}

			// Prior session's async CancelRequestPlaySession would kill our RequestPlaySession.
			if (GEditor == nullptr || GEditor->PlayWorld != nullptr)
			{
				if (!UE::MTF::AreTimeoutsSuppressed() && FPlatformTime::Seconds() - StartTimeSeconds > StartupCap)
				{
					const FString Reason = FString::Printf(TEXT("Pre-start timeout (%.0fs): prior InProcess session did not tear down"), StartupCap);
					UE_LOGF(LogMTFE2EInProc, Error, "%ls", *Reason);
					MarkFailed(Reason);
				}
				return false;
			}

			if (GUnrealEd == nullptr)
			{
				const FString Reason = TEXT("GUnrealEd went null between Create and request");
				UE_LOGF(LogMTFE2EInProc, Error, "%ls", *Reason);
				MarkFailed(Reason);
				return false;
			}
			RegisterPIEDelegates();
			RegisterConnectFailureWatch();
			StartTimeSeconds = FPlatformTime::Seconds();
			GUnrealEd->RequestPlaySession(Params);
			bRequestedOwnPIE = true;
			const TOptional<FRequestPlaySessionParams> QueuedRequest = GUnrealEd->GetPlaySessionRequest();
			OwnRequestPlaySettings = QueuedRequest.IsSet() ? QueuedRequest->EditorPlaySettings.Get() : nullptr;
			Phase = EStartupPhase::Pending;
			return false;
		}
		if (Phase == EStartupPhase::Pending)
		{
			if (bAwaitingDeferredPIEInstances)
			{
				if (TryStagePIEInstances())
				{
					bAwaitingDeferredPIEInstances = false;
				}

				if (Phase == EStartupPhase::Failed)
				{
					return false;
				}
			}

			if (Phase == EStartupPhase::Pending && !UE::MTF::AreTimeoutsSuppressed() && FPlatformTime::Seconds() - StartTimeSeconds > StartupCap)
			{
				const FString WaitingOn = bAwaitingDeferredPIEInstances ? FString::Printf(TEXT("deferred PIE instances (%ls)"), *LastStagingShortfall) : FString(TEXT("PostPIEStarted"));
				const FString Reason = FString::Printf(TEXT("RequestPlaySession timeout (%.0fs) waiting for %ls"), StartupCap, *WaitingOn);
				UE_LOGF(LogMTFE2EInProc, Error, "%ls", *Reason);
				MarkFailed(Reason);
			}
			return false;
		}
		if (Phase == EStartupPhase::Failed || Phase == EStartupPhase::Skipped)
		{
			return false;
		}

		// AddReferencedObjects keeps staged refs rooted through in-test TickUntil loops.
		OutServer = StagedServer;
		OutClients.Reset();
		for (UMTFClientRole_InProcess* Client : StagedClients)
		{
			OutClients.Add(Client);
		}
		Phase = EStartupPhase::Finalized;
		UnregisterPIEDelegates();
		return true;
	}

	void OnPostPIEStarted(bool /*bSimulateInEditor*/)
	{
		// Late Slate dispatch after Unregister: Alive guards lifetime, Phase guards mid-session state.
		if (Phase != EStartupPhase::Pending)
		{
			return;
		}

		// Online PIE creates game instances as each login completes, so the full topology may not exist yet; TryFinalize keeps rescanning.
		if (!TryStagePIEInstances())
		{
			bAwaitingDeferredPIEInstances = Phase == EStartupPhase::Pending;
		}
	}

	bool TryStagePIEInstances()
	{
		UMTFEnv* Env = OwningEnv.Get();
		if (Env == nullptr)
		{
			const FString Reason = TEXT("OwningEnv became null during PIE startup");
			UE_LOGF(LogMTFE2EInProc, Error, "%ls", *Reason);
			MarkFailed(Reason);
			return false;
		}

		UGameInstance* FoundServerGI = nullptr;
		TArray<UGameInstance*> FoundClientGIs;
		for (const FWorldContext& Ctx : GEngine->GetWorldContexts())
		{
			if (Ctx.WorldType != EWorldType::PIE)
			{
				continue;
			}
			UWorld* W = Ctx.World();
			UGameInstance* GI = Ctx.OwningGameInstance;
			if (W == nullptr || GI == nullptr)
			{
				continue;
			}
			// GameInstance is the stable handle; client UWorld may seamless-travel but GameInstance persists.
			const ENetMode NetMode = W->GetNetMode();
			if (NetMode == NM_ListenServer || NetMode == NM_Standalone || NetMode == NM_DedicatedServer)
			{
				// Second server-netmode world means topology is ambiguous (stale prior-InProcess context, leaked state, etc.).
				if (FoundServerGI != nullptr)
				{
					const FString Reason = FString::Printf(TEXT("PostPIEStarted: multiple server-netmode worlds found (first=%ls, second=%ls)"), *FoundServerGI->GetName(), *GI->GetName());
					UE_LOGF(LogMTFE2EInProc, Error, "%ls", *Reason);
					MarkFailed(Reason);
					return false;
				}
				FoundServerGI = GI;
			}
			else if (NetMode == NM_Client)
			{
				FoundClientGIs.Add(GI);
			}
		}

		if (bAttached && !CanStageAdoptedSession(FoundServerGI, FoundClientGIs))
		{
			return false;
		}

		if (FoundServerGI == nullptr)
		{
			LastStagingShortfall = FString::Printf(TEXT("no server GameInstance, %d client(s) present"), FoundClientGIs.Num());
			UE_LOGF(LogMTFE2EInProc, Verbose, "TryStagePIEInstances: %ls", *LastStagingShortfall);
			return false;
		}

		// Engine clamps client instances to min 1, so a 0-client topology produces one spurious client world we don't bind.
		const int32 ExpectedPIEClientCount = FMath::Max(RequestedClientCount, 1);
		if (!bAttached && FoundClientGIs.Num() > ExpectedPIEClientCount)
		{
			const FString Reason = FString::Printf(TEXT("InProcess produced %d client GameInstance(s); expected %d (topology=%d)"), FoundClientGIs.Num(), ExpectedPIEClientCount, RequestedClientCount);
			UE_LOGF(LogMTFE2EInProc, Error, "%ls", *Reason);
			MarkFailed(Reason);
			return false;
		}

		if (!bAttached && FoundClientGIs.Num() < ExpectedPIEClientCount)
		{
			LastStagingShortfall = FString::Printf(TEXT("%d/%d client GameInstance(s) present"), FoundClientGIs.Num(), ExpectedPIEClientCount);
			UE_LOGF(LogMTFE2EInProc, Verbose, "TryStagePIEInstances: %ls", *LastStagingShortfall);
			return false;
		}

		UE_LOGF(LogMTFE2EInProc, Display, "PostPIEStarted: server GameInstance=%ls, found %d client GameInstance(s) (topology=%d) after %.2fs",
			*FoundServerGI->GetName(), FoundClientGIs.Num(), RequestedClientCount, FPlatformTime::Seconds() - StartTimeSeconds);

		UClass* ServerClass = ServerRoleClassOverride != nullptr ? ServerRoleClassOverride.Get() : UMTFServerRole_InProcess::StaticClass();
		StagedServer = NewObject<UMTFServerRole_InProcess>(Env, ServerClass);
		StagedServer->GameInstance = FoundServerGI;

		UClass* ClientClass = ClientRoleClassOverride != nullptr ? ClientRoleClassOverride.Get() : UMTFClientRole_InProcess::StaticClass();
		StagedClients.Reset();
		for (int32 Index = 0; Index < RequestedClientCount; ++Index)
		{
			UMTFClientRole_InProcess* ClientRole = NewObject<UMTFClientRole_InProcess>(Env, ClientClass);
			ClientRole->GameInstance = FoundClientGIs[Index];
			ClientRole->SetIndex(Index);
			StagedClients.Add(ClientRole);
		}

		if (!bAttached)
		{
			OwnServerGameInstance = FoundServerGI;
		}

		Phase = EStartupPhase::Ready;
		return true;
	}

	void OnCancelPIE()
	{
		const FString Reason = TEXT("Failed to set up PIE (Play-In-Editor cancelled during InProcess backend startup)");
		UE_LOGF(LogMTFE2EInProc, Error, "%ls", *Reason);
		MarkFailed(Reason);

		// Our request is gone, so a PIE running at teardown is the user's
		bRequestedOwnPIE = false;
	}

	// Registered post-drain so prior suites' async CancelPIE broadcasts can't reach us.
	void RegisterPIEDelegates()
	{
		FMTFInProcessBackend* SelfPtr = this;
		TSharedRef<FThreadSafeBool, ESPMode::ThreadSafe> AliveRef = Alive;
		PostStartedHandle = UE::Editor::PIE::OnPostStarted.AddLambda(
			[SelfPtr, AliveRef](const bool bSimulateInEditor)
			{
				if (!*AliveRef)
				{
					return;
				}
				SelfPtr->OnPostPIEStarted(bSimulateInEditor);
			});
		CancelledHandle = UE::Editor::PIE::OnCancel.AddLambda(
			[SelfPtr, AliveRef]()
			{
				if (!*AliveRef)
				{
					return;
				}
				SelfPtr->OnCancelPIE();
			});
	}

	bool AreAllRequestedClientsConnected() const
	{
		if (Phase != EStartupPhase::Finalized || StagedClients.Num() < RequestedClientCount)
		{
			return false;
		}

		for (UMTFClientRole_InProcess* StagedClient : StagedClients)
		{
			if (StagedClient != nullptr && !StagedClient->IsConnected())
			{
				return false;
			}
		}

		return true;
	}

	// Pending-connection failures broadcast with a null World (UEngine::TickWorldTravel), so a null World must not disqualify.
	void HandleConnectFailure(const UWorld* World, const TCHAR* FailureKind, const FString& ErrorString)
	{
		if (bConnectWindowClosed || Phase == EStartupPhase::Failed || !ClientConnectFailureReason.IsEmpty())
		{
			return;
		}

		if (AreAllRequestedClientsConnected())
		{
			bConnectWindowClosed = true;
			return;
		}

		if (World != nullptr && World->WorldType != EWorldType::PIE)
		{
			return;
		}

		ClientConnectFailureReason = FString::Printf(TEXT("client connection failed during suite setup: %ls: %ls"), FailureKind, *ErrorString);
		UE_LOGF(LogMTFE2EInProc, Error, "%ls", *ClientConnectFailureReason);
	}

	void RegisterConnectFailureWatch()
	{
		FMTFInProcessBackend* SelfPtr = this;
		TSharedRef<FThreadSafeBool, ESPMode::ThreadSafe> AliveRef = Alive;
		NetworkFailureHandle = GEngine->OnNetworkFailure().AddLambda(
			[SelfPtr, AliveRef](UWorld* World, UNetDriver* NetDriver, ENetworkFailure::Type FailureType, const FString& ErrorString)
			{
				if (!*AliveRef)
				{
					return;
				}
				SelfPtr->HandleConnectFailure(World, ENetworkFailure::ToString(FailureType), ErrorString);
			});
		TravelFailureHandle = GEngine->OnTravelFailure().AddLambda(
			[SelfPtr, AliveRef](UWorld* World, ETravelFailure::Type FailureType, const FString& ErrorString)
			{
				if (!*AliveRef)
				{
					return;
				}
				SelfPtr->HandleConnectFailure(World, ETravelFailure::ToString(FailureType), ErrorString);
			});
	}

	void UnregisterConnectFailureWatch()
	{
		if (GEngine == nullptr)
		{
			return;
		}

		if (NetworkFailureHandle.IsValid())
		{
			GEngine->OnNetworkFailure().Remove(NetworkFailureHandle);
			NetworkFailureHandle.Reset();
		}

		if (TravelFailureHandle.IsValid())
		{
			GEngine->OnTravelFailure().Remove(TravelFailureHandle);
			TravelFailureHandle.Reset();
		}
	}

	static TUniquePtr<IMTFBackendState> Create(UMTFEnv& Env, FMTFEnvBuilder& Builder)
	{
		if (GEditor == nullptr || GUnrealEd == nullptr)
		{
			UE_LOGF(LogMTFE2EInProc, Error, "InProcess backend requires editor (GEditor/GUnrealEd null)");
			return nullptr;
		}

		const TSubclassOf<UMTFServerRole> ServerOverride = Builder.GetServerRoleClass();
		if (ServerOverride != nullptr && !ServerOverride->IsChildOf(UMTFServerRole_InProcess::StaticClass()))
		{
			UE_LOGF(LogMTFE2EInProc, Error, "WithServerRoleClass(%ls) is not a UMTFServerRole_InProcess subclass; InProcess backend requires backend-matching role classes", *ServerOverride->GetName());
			return nullptr;
		}

		const TSubclassOf<UMTFClientRole> ClientOverride = Builder.GetClientRoleClass();
		if (ClientOverride != nullptr && !ClientOverride->IsChildOf(UMTFClientRole_InProcess::StaticClass()))
		{
			UE_LOGF(LogMTFE2EInProc, Error, "WithClientRoleClass(%ls) is not a UMTFClientRole_InProcess subclass; InProcess backend requires backend-matching role classes", *ClientOverride->GetName());
			return nullptr;
		}

		int32 NumClients = 0;
		for (const FMTFRoleSpec& Spec : Builder.GetRoles())
		{
			if (!Spec.IsServer())
			{
				++NumClients;
			}
		}

		TUniquePtr<FMTFInProcessBackend> Self = MakeUnique<FMTFInProcessBackend>();
		Self->OwningEnv = &Env;
		Self->RequestedClientCount = NumClients;
		Self->StartTimeSeconds = FPlatformTime::Seconds();
		Self->ServerRoleClassOverride = Builder.GetServerRoleClass();
		Self->ClientRoleClassOverride = Builder.GetClientRoleClass();
		Self->AttachMode = CVarMTFInProcessAttachToPIE.GetValueOnGameThread();

		Self->PlaySettings = NewObject<ULevelEditorPlaySettings>();

		const int32 EffectivePlayClientCount = FMath::Max(NumClients, 1);
		Self->PlaySettings->SetPlayNetMode(PIE_Client);
		Self->PlaySettings->SetPlayNumberOfClients(EffectivePlayClientCount);
		Self->PlaySettings->SetRunUnderOneProcess(true);
		Self->PlaySettings->bLaunchSeparateServer = false;

		TSubclassOf<AGameModeBase> GameModeOverride = AGameModeBase::StaticClass();
		FString MapOverride = TEXT("/Engine/Maps/Entry");
		const TArray<FMTFRoleSpec>& Roles = Builder.GetRoles();
		for (int32 RoleIdx = 0; RoleIdx < Roles.Num(); ++RoleIdx)
		{
			if (!Roles[RoleIdx].IsServer())
			{
				continue;
			}

			const FMTFResolvedRoleConfig& Resolved = Env.GetResolvedRoleConfig(RoleIdx);
			GameModeOverride = Resolved.GameMode;
			MapOverride = Resolved.Map;
			Self->DeclaredServerMap = Roles[RoleIdx].GetInitialMap();
			Self->DeclaredServerGameMode = Roles[RoleIdx].GetGameMode();
			break;
		}

		if (!MapOverride.IsEmpty() && GameModeOverride != nullptr)
		{
			Self->ParkMapURL = FString::Printf(TEXT("%s?Game=%s"), *MapOverride, *GameModeOverride->GetPathName());
		}

		Self->Params.EditorPlaySettings = Self->PlaySettings;
		Self->Params.WorldType = EPlaySessionWorldType::PlayInEditor;
		Self->Params.GlobalMapOverride = MapOverride;
		// OSS login callbacks never fire headless without credentials; tests would hang SuiteSetup.
		Self->Params.bAllowOnlineSubsystem = false;
		Self->Params.GameModeOverride = GameModeOverride;

		// PIE gives the viewport to the first client and new windows to the rest
		if (CVarMTFInProcessPlayInViewport.GetValueOnGameThread() && FApp::CanEverRender())
		{
			if (FLevelEditorModule* LevelEditorModule = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor")))
			{
				Self->Params.DestinationSlateViewport = LevelEditorModule->GetFirstActiveViewport();
			}
		}

		// Controller and worker share this process; apply cvars now so OnGameStateSet sees the override when InProcess worlds spawn.
		for (const FMTFRoleSpec& Spec : Builder.GetRoles())
		{
			for (const TPair<FString, FString>& Override : Spec.GetCVarOverrides())
			{
				IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*Override.Key);
				if (CVar == nullptr)
				{
					UE_LOGF(LogMTFE2EInProc, Warning, "InProcess WithCVar: cvar '%ls' not found; skipping", *Override.Key);
					continue;
				}

				CVar->Set(*Override.Value, ECVF_SetByGameOverride);

				const uint32 OwnerPriority = CVar->GetFlags() & ECVF_SetByMask;
				if (OwnerPriority > static_cast<uint32>(ECVF_SetByGameOverride))
				{
					UE_LOGF(LogMTFE2EInProc, Error, "InProcess WithCVar: cvar '%ls' Set outranked by higher-priority source; wanted='%ls' (try unsetting cmdline / console override)", *Override.Key, *Override.Value);
					continue;
				}

				Self->AppliedCVarOverrideNames.AddUnique(Override.Key);
				UE_LOGF(LogMTFE2EInProc, Log, "InProcess WithCVar: applied cvar '%ls'='%ls'", *Override.Key, *Override.Value);
			}
		}

		return TUniquePtr<IMTFBackendState>(Self.Release());
	}
};

namespace UE::MTF::InProcess
{
	MODULARTESTFRAMEWORK_API TUniquePtr<IMTFBackendState> CreateBackendState(UMTFEnv& Env, FMTFEnvBuilder& Builder, TObjectPtr<UMTFServerRole>& /*OutServer*/, TArray<TObjectPtr<UMTFClientRole>>& /*OutClients*/)
	{
		// Without -nomcp, online-services log noise drowns real failures in the log. Not for an adopted PIE: it keeps the user's online setup.
		const bool bAdoptablePlaySession = GEditor != nullptr && GEditor->IsPlaySessionInProgress() && !GEditor->ShouldEndPlayMap();
		const bool bWillAdoptPIE = CVarMTFInProcessAttachToPIE.GetValueOnGameThread() != 0 && bAdoptablePlaySession;
		if (!bWillAdoptPIE && !FParse::Param(FCommandLine::Get(), TEXT("nomcp")))
		{
			UE_LOGF(LogMTFE2EInProc, Warning,
				"Running MTF E2E without -nomcp. Online services may reject identity-less PIE clients and the log will contain online-services errors. Add -nomcp for a clean run.");
		}
		return FMTFInProcessBackend::Create(Env, Builder);
	}
}

void FMTFInProcessBackend::AdoptRunningPIESession()
{
	// Set before any failure so the destructor never ends a session we did not start.
	bAttached = true;

	if (GEditor->IsSimulateInEditorInProgress())
	{
		const FString Reason = TEXT("The running session is Simulate In Editor; MTF.InProcess.AttachToPIE needs Play In Editor");
		UE_LOGF(LogMTFE2EInProc, Error, "%ls", *Reason);
		MarkFailed(Reason);
		return;
	}

	UE_LOGF(LogMTFE2EInProc, Display, "Adopting the running PIE session (MTF.InProcess.AttachToPIE=%d); it stays running after the suite", AttachMode);

	if (!AppliedCVarOverrideNames.IsEmpty())
	{
		UE_LOGF(LogMTFE2EInProc, Warning, "InProcess WithCVar: %d override(s) applied to a PIE session that was already running; values read when its worlds spawned are not affected", AppliedCVarOverrideNames.Num());
	}

	// No RequestPlaySession and no PIE delegates: the Pending rescan stages the worlds that already exist.
	RegisterConnectFailureWatch();
	StartTimeSeconds = FPlatformTime::Seconds();
	bAwaitingDeferredPIEInstances = true;
	Phase = EStartupPhase::Pending;
}

bool FMTFInProcessBackend::IsAdoptedSessionFullyStarted() const
{
	if (GEditor == nullptr || GEditor->PlayWorld == nullptr || GEditor->IsPlaySessionRequestQueued())
	{
		return false;
	}

	// Online PIE creates each instance as its login completes, after PlayWorld already exists.
	const TOptional<FPlayInEditorSessionInfo>& SessionInfo = GEditor->*UE::MTF::Internal::GetPlayInEditorSessionInfoMemberPtr();
	return SessionInfo.IsSet() && SessionInfo->NumOutstandingPIELogins == 0;
}

bool FMTFInProcessBackend::CanStageAdoptedSession(UGameInstance* ServerGameInstance, const TArray<UGameInstance*>& ClientGameInstances)
{
	auto FailAdoption = [this](const FString& Reason)
	{
		UE_LOGF(LogMTFE2EInProc, Error, "%ls", *Reason);
		MarkFailed(Reason);
	};

	auto NeededSetup = [this]() { return FString::Printf(TEXT("Restart PIE with Net Mode Play As Client, Run Under One Process and Number of Players >= %d."), FMath::Max(RequestedClientCount, 1)); };

	UWorld* ServerWorld = ServerGameInstance != nullptr ? ServerGameInstance->GetWorld() : nullptr;
	const AGameModeBase* RunningGameMode = nullptr;
	FString RunningMap;
	FString NeededMap;

	UE::MTF::FAdoptedSessionStagingInputs Inputs;
	Inputs.bHasServerWorld = ServerWorld != nullptr;
	Inputs.bSessionEnded = GEditor != nullptr && !GEditor->IsPlaySessionInProgress();
	Inputs.bFullyStarted = IsAdoptedSessionFullyStarted();
	Inputs.ClientCount = ClientGameInstances.Num();
	Inputs.RequestedClientCount = RequestedClientCount;

	if (ServerWorld != nullptr)
	{
		Inputs.bServerIsDedicated = ServerWorld->GetNetMode() == NM_DedicatedServer;

		Inputs.bMapRequired = !DeclaredServerMap.IsEmpty();
		if (Inputs.bMapRequired)
		{
			RunningMap = UWorld::RemovePIEPrefix(FPackageName::ObjectPathToPackageName(ServerWorld->GetPathName()));
			NeededMap = FPackageName::ObjectPathToPackageName(DeclaredServerMap);
			Inputs.bMapMatches = FPackageName::IsShortPackageName(NeededMap) ? FPackageName::GetShortName(RunningMap) == NeededMap : RunningMap == NeededMap;
		}

		Inputs.bGameModeRequired = DeclaredServerGameMode != nullptr;
		if (Inputs.bGameModeRequired)
		{
			RunningGameMode = ServerWorld->GetAuthGameMode();
			Inputs.bHasGameMode = RunningGameMode != nullptr;
			Inputs.bGameModeMatches = RunningGameMode != nullptr && RunningGameMode->IsA(DeclaredServerGameMode.Get());
		}
	}
	else
	{
		LastStagingShortfall = FString::Printf(TEXT("no server GameInstance, %d client(s) present"), ClientGameInstances.Num());
	}

	// A shortfall is final once every instance exists; before that, keep waiting.
	const UE::MTF::EAdoptedSessionStagingVerdict Verdict = UE::MTF::Internal::EvaluateAdoptedSessionStaging(Inputs);
	switch (Verdict)
	{
	case UE::MTF::EAdoptedSessionStagingVerdict::WaitNoServerWorld:
		return false;
	case UE::MTF::EAdoptedSessionStagingVerdict::FailSessionEnded:
		FailAdoption(TEXT("The adopted PIE session ended before the suite started"));
		return false;
	case UE::MTF::EAdoptedSessionStagingVerdict::FailNoServerWorld:
		FailAdoption(FString::Printf(TEXT("Running PIE has no server world in this process. %ls"), *NeededSetup()));
		return false;
	case UE::MTF::EAdoptedSessionStagingVerdict::FailNotDedicated:
		FailAdoption(FString::Printf(TEXT("Running PIE is standalone or a listen server; MTF.InProcess.AttachToPIE needs Play As Client. %ls"), *NeededSetup()));
		return false;
	case UE::MTF::EAdoptedSessionStagingVerdict::FailMapMismatch:
		FailAdoption(FString::Printf(TEXT("Running PIE plays %ls; the suite needs %ls"), *RunningMap, *NeededMap));
		return false;
	case UE::MTF::EAdoptedSessionStagingVerdict::WaitNoGameMode:
		LastStagingShortfall = TEXT("server world has no game mode yet");
		return false;
	case UE::MTF::EAdoptedSessionStagingVerdict::FailGameModeMismatch:
		FailAdoption(FString::Printf(TEXT("Running PIE's game mode is %ls; the suite needs %ls or a child"), *GetPathNameSafe(RunningGameMode != nullptr ? RunningGameMode->GetClass() : nullptr), *DeclaredServerGameMode->GetPathName()));
		return false;
	case UE::MTF::EAdoptedSessionStagingVerdict::WaitClients:
	case UE::MTF::EAdoptedSessionStagingVerdict::FailTooFewClients:
		LastStagingShortfall = FString::Printf(TEXT("%d/%d client GameInstance(s) present"), ClientGameInstances.Num(), RequestedClientCount);
		if (Verdict == UE::MTF::EAdoptedSessionStagingVerdict::FailTooFewClients)
		{
			FailAdoption(FString::Printf(TEXT("Running PIE has %d client(s); the suite needs %d. %ls"), ClientGameInstances.Num(), RequestedClientCount, *NeededSetup()));
		}
		return false;
	case UE::MTF::EAdoptedSessionStagingVerdict::WaitLogins:
		LastStagingShortfall = TEXT("PIE logins outstanding");
		return false;
	case UE::MTF::EAdoptedSessionStagingVerdict::Ready:
		break;
	}

	// Client i is the i-th client world context, the order PIE created them in.
	UnadoptedClientInstances.Reset();
	UnadoptedClientInstances.Append(MakeArrayView(ClientGameInstances).RightChop(RequestedClientCount));

	if (!UnadoptedClientInstances.IsEmpty())
	{
		UE_LOGF(LogMTFE2EInProc, Display, "Adopted PIE session: %d of %d client(s) used by the suite; the rest stay with the user and keep ticking during MTF waits", RequestedClientCount, ClientGameInstances.Num());
	}

	return true;
}

namespace UE::MTF::Internal
{
	static bool IsNewProcessSessionRunning()
	{
		if (GEditor == nullptr)
		{
			return false;
		}

		// auto: FPlayOnPCInfo is protected. Non-const: IsProcRunning takes the handle by reference
		for (auto& Session : GEditor->*GetPlayOnLocalPCSessionsMemberPtr())
		{
			if (Session.ProcessHandle.IsValid() && FPlatformProcess::IsProcRunning(Session.ProcessHandle))
			{
				return true;
			}
		}

		return false;
	}
}

namespace UE::MTF::Internal
{
	// Bounds for the real elapsed delta: a loop pass can be faster than the clock resolution, or follow a long stall.
	static constexpr double MinRealTickDeltaSeconds = 0.0001;
	static constexpr double MaxRealTickDeltaSeconds = 1.0;

	static float ResolveInProcessTickDelta(float ConfiguredSeconds, double RealElapsedSeconds)
	{
		if (ConfiguredSeconds > 0.0f)
		{
			return ConfiguredSeconds;
		}

		return static_cast<float>(FMath::Clamp(RealElapsedSeconds, MinRealTickDeltaSeconds, MaxRealTickDeltaSeconds));
	}

	// The first failed check decides, in the order the adoption checks have always run.
	static EAdoptedSessionStagingVerdict EvaluateAdoptedSessionStaging(const FAdoptedSessionStagingInputs& Inputs)
	{
		if (!Inputs.bHasServerWorld)
		{
			if (Inputs.bSessionEnded)
			{
				return EAdoptedSessionStagingVerdict::FailSessionEnded;
			}

			return Inputs.bFullyStarted ? EAdoptedSessionStagingVerdict::FailNoServerWorld : EAdoptedSessionStagingVerdict::WaitNoServerWorld;
		}

		if (!Inputs.bServerIsDedicated)
		{
			return EAdoptedSessionStagingVerdict::FailNotDedicated;
		}

		if (Inputs.bMapRequired && !Inputs.bMapMatches)
		{
			return EAdoptedSessionStagingVerdict::FailMapMismatch;
		}

		if (Inputs.bGameModeRequired)
		{
			if (!Inputs.bHasGameMode && !Inputs.bFullyStarted)
			{
				return EAdoptedSessionStagingVerdict::WaitNoGameMode;
			}

			if (!Inputs.bHasGameMode || !Inputs.bGameModeMatches)
			{
				return EAdoptedSessionStagingVerdict::FailGameModeMismatch;
			}
		}

		if (Inputs.ClientCount < Inputs.RequestedClientCount)
		{
			return Inputs.bFullyStarted ? EAdoptedSessionStagingVerdict::FailTooFewClients : EAdoptedSessionStagingVerdict::WaitClients;
		}

		// A client whose login is still outstanding would miss the unadopted list and stop ticking during MTF waits.
		return Inputs.bFullyStarted ? EAdoptedSessionStagingVerdict::Ready : EAdoptedSessionStagingVerdict::WaitLogins;
	}

	// Moves the tick clock to NowSeconds and returns the delta to tick the worlds with.
	static float AdvanceInProcessTickClock(double& LastTickSeconds, float ConfiguredSeconds, double NowSeconds)
	{
		const float DeltaSeconds = ResolveInProcessTickDelta(ConfiguredSeconds, NowSeconds - LastTickSeconds);
		LastTickSeconds = NowSeconds;
		return DeltaSeconds;
	}

	// The first pass always runs, so a wait whose cap is already spent still evaluates its predicate once.
	static bool ShouldKeepWaiting(bool bFirstPass, bool bSuppressed, double NowSeconds, double DeadlineSeconds)
	{
		return bFirstPass || bSuppressed || (NowSeconds < DeadlineSeconds);
	}

	static bool WaitLocalDefer(FLocalTickUntil TickUntil, double CapSeconds, TFunctionRef<bool()> Predicate, const FMTFDeferOptions& Options, FString& OutTimeoutText)
	{
		const FString Label = Options.Label.IsEmpty() ? FString(TEXT("DeferReplyUntil")) : Options.Label;
		const int64 StartFrame = static_cast<int64>(GFrameCounter);
		const double StartSeconds = FPlatformTime::Seconds();
		bool bHeld = false;
		TickUntil(Label, [&bHeld, &Predicate, &Options, StartFrame]() -> bool
		{
			bHeld = Predicate();
			return bHeld || ((Options.TimeoutFrames > 0) && ((static_cast<int64>(GFrameCounter) - StartFrame) >= Options.TimeoutFrames));
		}, CapSeconds);

		if (!bHeld)
		{
			// Same wording as a worker's timed out deferred reply
			OutTimeoutText = FString::Printf(TEXT("deferred reply timed out after %lld frames / %.1f s: %ls"), static_cast<int64>(GFrameCounter) - StartFrame, FPlatformTime::Seconds() - StartSeconds, *Label);
		}
		return bHeld;
	}

	static bool WaitLocalFrame(FLocalTickUntil TickUntil, double CapSeconds, int64 TargetFrame, FString& OutFailureText)
	{
		const double StartSeconds = FPlatformTime::Seconds();
		const bool bReached = TickUntil(TEXT("op schedule frame"), [TargetFrame]() -> bool { return static_cast<int64>(GFrameCounter) >= TargetFrame; }, CapSeconds);
		if (!bReached)
		{
			OutFailureText = FString::Printf(TEXT("op schedule frame %lld not reached after %.1f s (at frame %lld); the scheduled op runs early"), TargetFrame, FPlatformTime::Seconds() - StartSeconds, static_cast<int64>(GFrameCounter));
		}
		return bReached;
	}
}

#if !UE_BUILD_SHIPPING
namespace UE::MTF
{
	float ResolveInProcessTickDeltaForTest(float ConfiguredSeconds, double RealElapsedSeconds)
	{
		return Internal::ResolveInProcessTickDelta(ConfiguredSeconds, RealElapsedSeconds);
	}

	float AdvanceInProcessTickClockForTest(double& LastTickSeconds, float ConfiguredSeconds, double NowSeconds)
	{
		return Internal::AdvanceInProcessTickClock(LastTickSeconds, ConfiguredSeconds, NowSeconds);
	}

	bool ShouldKeepWaitingForTest(bool bFirstPass, bool bSuppressed, double NowSeconds, double DeadlineSeconds)
	{
		return Internal::ShouldKeepWaiting(bFirstPass, bSuppressed, NowSeconds, DeadlineSeconds);
	}

	bool WaitLocalDeferForTest(const FInProcessWaitTickUntilForTest& TickUntil, double CapSeconds, TFunctionRef<bool()> Predicate, const FMTFDeferOptions& Options, FString& OutTimeoutText)
	{
		return Internal::WaitLocalDefer(TickUntil, CapSeconds, Predicate, Options, OutTimeoutText);
	}

	bool WaitLocalFrameForTest(const FInProcessWaitTickUntilForTest& TickUntil, double CapSeconds, int64 TargetFrame, FString& OutFailureText)
	{
		return Internal::WaitLocalFrame(TickUntil, CapSeconds, TargetFrame, OutFailureText);
	}

	EAdoptedSessionStagingVerdict EvaluateAdoptedSessionStagingForTest(const FAdoptedSessionStagingInputs& Inputs)
	{
		return Internal::EvaluateAdoptedSessionStaging(Inputs);
	}
}
#endif

#endif // WITH_EDITOR
