// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cadence/CadenceInputSubsystem.h"

#include "CadenceLog.h"
#include "Cadence/CadenceClientManager.h"
#include "Cadence/CadenceSubsystem.h"
#include "CadencePlayerInput.h"
#include "InputAction.h"
#include "InputTriggers.h"
#include "EnhancedInputComponent.h"
#include "Engine/InputDelegateBinding.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Serialization/BitWriter.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadenceInputSubsystem)

namespace
{
	/** Ring depth per (source, action) must be derived from UE::Cadence::InputRingCapacity, not copied; receiver validates against it. */
	constexpr int32 CadenceInputRingCapacity = UE::Cadence::InputRingCapacity;

	/** Counters must exclude idle entries to avoid reporting thousands of false failures when nothing is wrong. */
	static bool IsEntryActive(const FCadenceInputEntry& Entry)
	{
		return Entry.TriggerEventMask != ETriggerEvent::None || Entry.Value.IsNonZero();
	}

	/** In the action asset's value type, as the receiver sanitises it to: a window carries one value type for all its entries. */
	static FCadenceNetInputEntry MakeNetEntry(uint64 Frame, const FCadenceInputEntry& Entry, const UInputAction& Action)
	{
		FCadenceNetInputEntry Net;
		Net.Frame = static_cast<uint32>(Frame);
		Net.Value = FInputActionValue(Action.ValueType, Entry.Value.Get<FVector>()).Get<FVector>();
		Net.ValueType = static_cast<uint8>(Action.ValueType);
		Net.TriggerEventMask = static_cast<uint8>(Entry.TriggerEventMask);
		Net.ElapsedProcessedTime = Entry.ElapsedProcessedTime;
		Net.ElapsedTriggeredTime = Entry.ElapsedTriggeredTime;
		return Net;
	}

	static FCadenceInputEntry MakeBufferEntry(const FCadenceNetInputEntry& Net)
	{
		FCadenceInputEntry Entry;
		Entry.Value = FInputActionValue(static_cast<EInputActionValueType>(Net.ValueType), Net.Value);
		Entry.TriggerEventMask = static_cast<ETriggerEvent>(Net.TriggerEventMask);
		Entry.ElapsedProcessedTime = Net.ElapsedProcessedTime;
		Entry.ElapsedTriggeredTime = Net.ElapsedTriggeredTime;
		return Entry;
	}

	/** Events that describe a held state and may be held forward. */
	const ETriggerEvent LevelEvents = ETriggerEvent::Triggered | ETriggerEvent::Ongoing;

	/** Events that end an activation. */
	const ETriggerEvent EndEvents = ETriggerEvent::Completed | ETriggerEvent::Canceled;

	/** Events that happen once, on their exact frame. */
	const ETriggerEvent EdgeEvents = ETriggerEvent::Started | ETriggerEvent::Completed | ETriggerEvent::Canceled;

	const ETriggerEvent AllTriggerEvents = LevelEvents | EdgeEvents;

	/** EI's declared event order, the order stock dispatch fires a frame's events in. */
	const ETriggerEvent FiringOrder[] = {
		ETriggerEvent::Started,
		ETriggerEvent::Ongoing,
		ETriggerEvent::Triggered,
		ETriggerEvent::Canceled,
		ETriggerEvent::Completed,
	};

	static FCadenceInputEntry MakeIdleEntry(const UInputAction* Action)
	{
		FCadenceInputEntry Entry;
		Entry.Value = FInputActionValue(Action ? Action->ValueType : EInputActionValueType::Boolean, FVector::ZeroVector);
		return Entry;
	}

	/** The state an entry leaves the action in, which is what a frame without its own entry holds: idle once the frame completed or canceled, else its value and level events; never an edge. */
	static FCadenceInputEntry MakeHeldEntry(const FCadenceInputEntry& Source)
	{
		FCadenceInputEntry Held = Source;
		if (EnumHasAnyFlags(Source.TriggerEventMask, ETriggerEvent::Completed | ETriggerEvent::Canceled))
		{
			Held.Value = FInputActionValue(Source.Value.GetValueType(), FVector::ZeroVector);
			Held.TriggerEventMask = ETriggerEvent::None;
			Held.ElapsedProcessedTime = 0.0f;
			Held.ElapsedTriggeredTime = 0.0f;
			return Held;
		}
		Held.TriggerEventMask = Source.TriggerEventMask & LevelEvents;
		return Held;
	}

	/** A later frame of the same step folds into one entry: edges summed, the value of the press kept over a release, as a same-tick tap is captured. */
	static void MergeInputEntry(FCadenceInputEntry& Into, const FCadenceInputEntry& Next)
	{
		const bool bHasPressValue = EnumHasAnyFlags(Into.TriggerEventMask, ETriggerEvent::Started | ETriggerEvent::Triggered);
		const bool bIsPress = EnumHasAnyFlags(Next.TriggerEventMask, ETriggerEvent::Started | ETriggerEvent::Triggered);
		Into.TriggerEventMask |= Next.TriggerEventMask;
		if (bIsPress || !bHasPressValue)
		{
			Into.Value = Next.Value;
			Into.ElapsedProcessedTime = Next.ElapsedProcessedTime;
			Into.ElapsedTriggeredTime = Next.ElapsedTriggeredTime;
		}
	}
}

namespace
{
	TAutoConsoleVariable<float> CVarCadenceInputLevelTolerance(
		TEXT("cadence.Input.LevelTolerance"),
		0.01f,
		TEXT("Per-component tolerance when comparing an axis action's value against a prediction (observer input\n")
		TEXT("mispredict, owner echo). Boolean actions compare on/off exactly. Only level state is compared (value and\n")
		TEXT("Triggered/Ongoing); Started/Completed/Canceled differences never trigger a resim."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarCadenceInputMaxAxisMagnitude(
		TEXT("cadence.Input.MaxAxisMagnitude"),
		1000.0f,
		TEXT("SERVER: received axis input is clamped to +/- this per component (boolean actions are forced to 0/1).\n")
		TEXT("A sanity bound against absurd or hostile values, not a gameplay clamp: mouse-look actions carry per-frame\n")
		TEXT("deltas well above 1, so a tight default would break them. Per-action limits belong in\n")
		TEXT("UCadenceInputSubsystem::ValidateServerInputHook. <= 0 disables the clamp."),
		ECVF_Default);

	TAutoConsoleVariable<float> CVarCadenceInputMaxElapsedSeconds(
		TEXT("cadence.Input.MaxElapsedSeconds"),
		3600.0f,
		TEXT("SERVER: a received entry whose elapsed processed time exceeds this many seconds is dropped as implausible\n")
		TEXT("(negative or non-finite elapsed times are always dropped). <= 0 disables the upper bound."),
		ECVF_Default);

	/** Level state equality with the per-value-type tolerance: edges and elapsed times are ignored. */
	static bool IsSameInputLevel(const FCadenceInputEntry& A, const FCadenceInputEntry& B)
	{
		const ETriggerEvent LevelA = A.TriggerEventMask & LevelEvents;
		if (LevelA != (B.TriggerEventMask & LevelEvents))
		{
			return false;
		}

		/** Nothing held: only edge handlers saw the value. */
		if (LevelA == ETriggerEvent::None)
		{
			return true;
		}

		if (A.Value.GetValueType() == EInputActionValueType::Boolean)
		{
			return A.Value.IsNonZero() == B.Value.IsNonZero();
		}
		return A.Value.Get<FVector>().Equals(B.Value.Get<FVector>(), FMath::Max(CVarCadenceInputLevelTolerance.GetValueOnGameThread(), 0.0f));
	}

	TAutoConsoleVariable<int32> CVarCadenceInputEnable(
		TEXT("cadence.Input.Enable"),
		1,
		TEXT("Cadence input capture, replication and apply. On by default, so enabling cadence.Enable is enough; set\n")
		TEXT("0 to opt out. Every path this gates runs only while Cadence drives the world, so with cadence.Enable 0\n")
		TEXT("nothing is captured, sent, applied or re-fired and Enhanced Input behaves exactly as stock."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceDebugLogInput(
		TEXT("cadence.Debug.LogInput"),
		0,
		TEXT("When non-zero, logs the per-frame LOCAL capture and C->S send: each active action's value and trigger\n")
		TEXT("event mask, the local frame it was captured at, and the server frame it was tagged with."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceInputReplicationWindow(
		TEXT("cadence.Input.ReplicationWindow"),
		4,
		TEXT("How many recent sim frames of input each action re-sends per Cadence frame (redundancy so a dropped\n")
		TEXT("unreliable packet self-heals). Sizes both the C->S send window and the S->C fan-out window.\n")
		TEXT("Larger = more resilient to loss, more bandwidth."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceDebugDropInputPercent(
		TEXT("cadence.Debug.DropInputPercent"),
		0,
		TEXT("CLIENT dev override: drop this percentage of outgoing C->S input sends, as an unreliable RPC lost in\n")
		TEXT("transit would be. Makes the redundancy window testable - each send carries\n")
		TEXT("cadence.Input.ReplicationWindow frames, so a single drop should be invisible and only a run of them\n")
		TEXT("should starve the server (watch starvedServerFrames in cadence.Input.DumpState). 0 = off.\n")
		TEXT("Pairs with cadence.Debug.FanOutHoldbackFrames on the server side."),
		ECVF_Cheat);

	TAutoConsoleVariable<int32> CVarCadenceDebugLogServerInput(
		TEXT("cadence.Debug.LogServerInput"),
		0,
		TEXT("When non-zero (server), logs each server-side Enhanced Input action fired from the replicated buffer:\n")
		TEXT("the action, trigger event, value, fired-delegate count, and sim frame. Confirms the client's input\n")
		TEXT("drives the same Enhanced Input bindings server-side, frame-aligned."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceInputReplicateToSimProxies(
		TEXT("cadence.Input.ReplicateToSimProxies"),
		1,
		TEXT("Server: fan what was APPLIED for each player (explicit idle included) back out to every connection (S->C)\n")
		TEXT("for sim-proxy prediction and the owning client's echo, plus a per-player heartbeat of the newest processed\n")
		TEXT("frame. 0 disables the fan-out and the heartbeat (C->S + server-apply still run)."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceInputScheduleForwardedInput(
		TEXT("cadence.Input.ScheduleForwardedInput"),
		1,
		TEXT("1 = other players' Verse input reaches a client through the UCadenceInputReplicationComponent forward, with Cadence on or off.\n")
		TEXT("Cadence raises it at its server frame and in resims. The server does not record Verse raises into the Cadence fan-out,\n")
		TEXT("and clients ignore the fan-out heartbeat.\n")
		TEXT("0 = the Cadence fan-out carries it while Cadence runs.\n")
		TEXT("Set it on the server and the clients."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceInputReconcileAutonomous(
		TEXT("cadence.Input.ReconcileAutonomous"),
		1,
		TEXT("Client: compare the owning player's echo (what the server applied) with the local prediction; on a level\n")
		TEXT("mismatch patch the recorded frame with the server's value and queue a resim of what the player drives from\n")
		TEXT("that frame. 0 ignores the echo (local prediction stands)."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceInputMaxHeldForwardFrames(
		TEXT("cadence.Input.MaxHeldForwardFrames"),
		8,
		TEXT("SERVER APPLY ONLY. How many fixed frames a client's last received input may be held forward when the input\n")
		TEXT("for the current frame has not arrived. Past this the frame is treated as having no input, so a held key\n")
		TEXT("releases instead of repeating for the whole ring depth. Should cover the expected jitter spike at the\n")
		TEXT("configured buffer target. -1 disables the bound. Only the level (value, Triggered/Ongoing) is held; an\n")
		TEXT("edge that arrives after its frame was applied is carried to the next applied frame if it is at most this\n")
		TEXT("many frames late.\n")
		TEXT("\n")
		TEXT("Does NOT apply to sim proxies, which hold forward without limit. Their ring is keyed in the server frame\n")
		TEXT("domain, so the frame they ask for is one the server has not reached yet and the requested-minus-found\n")
		TEXT("difference is permanently the tick offset plus fan-out latency rather than staleness - bounding it made\n")
		TEXT("proxies stand still on forward frames while resim frames still worked. See ECadenceInputExtrapolation."),
		ECVF_Default);

	FAutoConsoleCommand GCadenceInputDumpStateCommand(
		TEXT("cadence.Input.DumpState"),
		TEXT("Print the Cadence input buffer's counters since the last dump and reset them. All four count only real "
			"events, never idle frames: heldForwardDropped = an ACTIVE input went stale past "
			"cadence.Input.MaxHeldForwardFrames (a held key visibly released); starvedServerFrames = the server had no "
			"input for a frame while that player's last known input was active (the case that costs a snap-back); "
			"reconcileOutOfWindow = a corrected echo mapped outside the local ring window because the tick offset moved; "
			"prunedSources = departed players' rings reclaimed. On a healthy link all four stay at or near zero. "
			"One line per world, so a server and its clients in one process are told apart."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			if (GEngine == nullptr)
			{
				return;
			}
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (UCadenceInputSubsystem* InputBuffer = Context.World() ? Context.World()->GetSubsystem<UCadenceInputSubsystem>() : nullptr)
				{
					InputBuffer->DumpAndResetDiagnosticCounters();
				}
			}
		}));

	TAutoConsoleVariable<int32> CVarCadenceInputFilterBySubscription(
		TEXT("cadence.Input.FilterBySubscription"),
		1,
		TEXT("Client: send only the input actions the server subscribed this connection to (the actions bound on the\n")
		TEXT("input sinks the server fires, plus UCadenceInputSubsystem::AddServerInputSubscription). 0 sends every\n")
		TEXT("captured action, by object reference where it is not subscribed.\n")
		TEXT("Until the first subscription reaches the client (after join), every action is sent by object reference.\n")
		TEXT("An action the server starts applying later (e.g. bound by a repossession) is not sent until its\n")
		TEXT("subscription arrives, about one property replication round trip."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceInputMeasureBandwidth(
		TEXT("cadence.Input.MeasureBandwidth"),
		0,
		TEXT("When non-zero, every sent input batch is serialized a second time into a scratch writer to count its\n")
		TEXT("payload bytes for cadence.Input.DumpState. Costs a serialization per send."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceDebugLogSimProxyInput(
		TEXT("cadence.Debug.LogSimProxyInput"),
		0,
		TEXT("When non-zero (client), logs each sim-proxy Enhanced Input action fired from another player's replicated\n")
		TEXT("input: the action, source PlayerId, value, and the newest-landed vs predicted server frame."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceDebugLogReconcile(
		TEXT("cadence.Debug.LogReconcile"),
		0,
		TEXT("When non-zero (client), logs autonomous-proxy reconcile events: local predicted vs server-corrected\n")
		TEXT("input at the matching local frame, and whether the server value was adopted."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceDebugLogResimInput(
		TEXT("cadence.Debug.LogResimInput"),
		0,
		TEXT("When non-zero (client), logs each Enhanced Input action re-fired during a Cadence game-thread resim: the\n")
		TEXT("action, source PlayerId, role, value, the replayed frame, and the frame the applied entry came from."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceDebugForceInputCorrection(
		TEXT("cadence.Debug.ForceInputCorrection"),
		0,
		TEXT("Server-side dev override: halve every received input value at ingest (before it is applied + echoed), so\n")
		TEXT("the owner-echo reconcile can be exercised deterministically without a real server-authority rule. The\n")
		TEXT("owning client should then log [reconcile] ... PATCHED and resim with the halved value."),
		ECVF_Cheat);

	/** Sim-proxy input decay: a held level applied in a resim for a step whose real input has not arrived fades with the age of the input it holds. */
	TAutoConsoleVariable<int32> CVarCadenceInputSimProxyDecayEnable(
		TEXT("cadence.Input.SimProxyDecay.Enable"),
		1,
		TEXT("Client resim: when a replayed step has no real input yet for a remote player, the newest level held forward is scaled by\n")
		TEXT("its age, linearly from StartScale at age 0 to EndScale at DurationMs; an input from 50 ms earlier with a 100 ms duration is\n")
		TEXT("halfway. Axis values only; buttons hold as they are. The forward pass and the server never decay."),
		ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceInputSimProxyDecayDurationMs(
		TEXT("cadence.Input.SimProxyDecay.DurationMs"), 100.0f, TEXT("Milliseconds of age over which a held input decays from StartScale to EndScale."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceInputSimProxyDecayStartScale(
		TEXT("cadence.Input.SimProxyDecay.StartScale"), 1.0f, TEXT("Scale of a held input at age 0."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceInputSimProxyDecayEndScale(
		TEXT("cadence.Input.SimProxyDecay.EndScale"), 0.0f, TEXT("Scale of a held input at DurationMs and beyond."), ECVF_Default);
	TAutoConsoleVariable<int32> CVarCadenceInputSimProxyDecayModel(
		TEXT("cadence.Input.SimProxyDecay.Model"),
		1,
		TEXT("Client: how a remote player's held level is shaped past its newest input.\n")
		TEXT("0 = as Enable describes (resim only, variable frame).\n")
		TEXT("1 = the same in the forward pass and in resims: unscaled for HoldMs after it arrived, then scaled from StartScale to EndScale\n")
		TEXT("over DurationMs (axes only). One Completed fires at verse.input.simproxy.ReleaseSeconds, and the owner's own release then fires nothing.\n")
		TEXT("1 applies only while cadence.Input.ScheduleForwardedInput is on. Otherwise it behaves as 0.\n")
		TEXT("With cadence.Input.ScheduleForwardedInput on, 1 is also the only thing that ends a held input whose release and its repeats were all lost:\n")
		TEXT("under 0 that input stays held until the next forward for it. Set both to 0 together to roll back to the Cadence fan-out."),
		ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceInputSimProxyDecayHoldMs(
		TEXT("cadence.Input.SimProxyDecay.HoldMs"), 250.0f, TEXT("Model 1: how many milliseconds after its arrival a held level stays unscaled. Never less than two verse.input.simproxy.HeartbeatSeconds."), ECVF_Default);

	/** The SimProxyDecay.Model 1 thresholds in whole physics steps, so that the forward pass and every resim cut at the same step. */
	struct FHeldLevelSteps
	{
		double StepSeconds = 1.0 / 30.0;
		uint64 Hold = 0;
		uint64 Release = TNumericLimits<uint64>::Max();
	};

	static FHeldLevelSteps GetHeldLevelSteps(const UWorld* World)
	{
		/** Use the simulated proxy CVars, so that a scheduled input holds and ends at the same time as on the VerseInput proxy path. */
		/** Found again while missing, so a lookup made before CadenceInput registered them does not stick. */
		static const IConsoleVariable* HeartbeatSeconds = nullptr;
		static const IConsoleVariable* ReleaseSeconds = nullptr;
		if (HeartbeatSeconds == nullptr)
		{
			HeartbeatSeconds = IConsoleManager::Get().FindConsoleVariable(TEXT("verse.input.simproxy.HeartbeatSeconds"));
		}
		if (ReleaseSeconds == nullptr)
		{
			ReleaseSeconds = IConsoleManager::Get().FindConsoleVariable(TEXT("verse.input.simproxy.ReleaseSeconds"));
		}

		FHeldLevelSteps Steps;
		const double PhysicsStepSeconds = UCadenceSubsystem::GetPhysicsStepSeconds(World);
		Steps.StepSeconds = PhysicsStepSeconds > 0.0 ? PhysicsStepSeconds : Steps.StepSeconds;
		const double HoldSeconds = FMath::Max3(0.0, CVarCadenceInputSimProxyDecayHoldMs.GetValueOnGameThread() / 1000.0, 2.0 * (HeartbeatSeconds ? HeartbeatSeconds->GetFloat() : 0.0f));
		/** Subtract a small number, so that a step of exactly 1/30 s and the nearest float to it give the same count. */
		Steps.Hold = static_cast<uint64>(FMath::CeilToDouble(HoldSeconds / Steps.StepSeconds - UE_DOUBLE_KINDA_SMALL_NUMBER));
		const double Release = ReleaseSeconds ? ReleaseSeconds->GetFloat() : 0.0f;
		if (Release > 0.0)
		{
			Steps.Release = FMath::Max<uint64>(1, static_cast<uint64>(FMath::CeilToDouble(Release / Steps.StepSeconds - UE_DOUBLE_KINDA_SMALL_NUMBER)));
		}
		return Steps;
	}

	/** Redundant window size shared by C->S and S->C paths to prevent disagreement. */
	static int32 GetCadenceReplicationWindow()
	{
		/** Capped at the RPC batch limit: a larger window would make an honest client fail the server's RPC validation and be disconnected. */
		return FMath::Clamp(CVarCadenceInputReplicationWindow.GetValueOnGameThread(), 1, UE::Cadence::MaxInputEntriesPerRPC);
	}

	/** Maps local frame to server frame using the resolved tick offset; caller handles unresolved offset. */
	static uint64 CadenceToServerFrame(uint64 LocalFrame, int32 Offset)
	{
		return LocalFrame + static_cast<uint64>(static_cast<int64>(Offset));
	}
}

void UCadenceInputSubsystem::IngestReplicatedServerInput(APlayerController* PC, const UObject* Action, uint64 ServerFrame, const FCadenceNetInputEntry& NetEntry)
{
	/** Runtime-created UInputAction has no network identity; resolve it here. */
	const UInputAction* InputAction = Cast<UInputAction>(Action);
	UWorld* World = PC ? PC->GetWorld() : nullptr;
	if (InputAction == nullptr || World == nullptr)
	{
		return;
	}

	/** Ring keyed on PlayerId (the S->C wire identity), not PC, so both directions agree on the key. */
	const APlayerState* PS = PC->PlayerState;
	if (PS == nullptr)
	{
		return;
	}

	if (UCadenceInputSubsystem* Buffer = World->GetSubsystem<UCadenceInputSubsystem>())
	{
		Buffer->IngestServerEntry(PS->GetPlayerId(), ServerFrame, InputAction, MakeBufferEntry(NetEntry));
	}
}

bool UCadenceInputSubsystem::SanitizeReceivedInput(const UInputAction& Action, FCadenceNetInputEntry& InOutEntry)
{
	FVector Value = InOutEntry.Value;
	if (!FMath::IsFinite(Value.X) || !FMath::IsFinite(Value.Y) || !FMath::IsFinite(Value.Z)
		|| !FMath::IsFinite(InOutEntry.ElapsedProcessedTime) || !FMath::IsFinite(InOutEntry.ElapsedTriggeredTime))
	{
		return false;
	}

	const float MaxElapsedSeconds = CVarCadenceInputMaxElapsedSeconds.GetValueOnGameThread();
	if (InOutEntry.ElapsedProcessedTime < 0.0f || InOutEntry.ElapsedTriggeredTime < 0.0f
		|| (MaxElapsedSeconds > 0.0f && InOutEntry.ElapsedProcessedTime > MaxElapsedSeconds))
	{
		return false;
	}

	/** Triggered time only accrues while processed time does. */
	InOutEntry.ElapsedTriggeredTime = FMath::Min(InOutEntry.ElapsedTriggeredTime, InOutEntry.ElapsedProcessedTime);
	InOutEntry.TriggerEventMask &= static_cast<uint8>(AllTriggerEvents);

	/** The asset decides the type: a bool action must not receive analog values, and an unknown type would reach GetMagnitude's checkf. */
	const EInputActionValueType ValueType = Action.ValueType;
	if (ValueType == EInputActionValueType::Boolean)
	{
		Value = FVector(Value.IsNearlyZero() ? 0.0 : 1.0, 0.0, 0.0);
	}
	else
	{
		const double MaxAxis = CVarCadenceInputMaxAxisMagnitude.GetValueOnGameThread();
		if (MaxAxis > 0.0)
		{
			Value = Value.BoundToCube(MaxAxis);
		}
		Value = FInputActionValue(ValueType, Value).Get<FVector>();
	}

	InOutEntry.Value = Value;
	InOutEntry.ValueType = static_cast<uint8>(ValueType);
	return true;
}

bool UCadenceInputSubsystem::IsInputSourcePlayer(const APlayerState* PS)
{
	return PS != nullptr && !PS->IsABot() && UE::Cadence::IsAssignedPlayerId(PS->GetPlayerId());
}

void UCadenceInputSubsystem::IngestReplicatedInputHeartbeat(UWorld* World, int32 SourcePlayerId, uint64 NewestProcessedServerFrame)
{
	if (World == nullptr)
	{
		return;
	}

	if (UCadenceInputSubsystem* Buffer = World->GetSubsystem<UCadenceInputSubsystem>())
	{
		Buffer->OnClientReceivedHeartbeat(SourcePlayerId, NewestProcessedServerFrame);
	}
}

void UCadenceInputSubsystem::IngestReplicatedClientInput(UWorld* World, int32 SourcePlayerId, const UObject* Action, uint64 ServerFrame, const FCadenceNetInputEntry& NetEntry)
{
	const UInputAction* InputAction = Cast<UInputAction>(Action);
	if (World == nullptr || InputAction == nullptr)
	{
		return;
	}

	if (UCadenceInputSubsystem* Buffer = World->GetSubsystem<UCadenceInputSubsystem>())
	{
		Buffer->OnClientReceivedInput(SourcePlayerId, ServerFrame, InputAction, MakeBufferEntry(NetEntry));
	}
}

void UCadenceInputSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	UCadenceInputReplicationComponent::SetInputScheduler(GetWorld(), this);
}

bool UCadenceInputSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	/** Gameplay worlds only; mirrors UCadenceSubsystem. */
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCadenceInputSubsystem::Deinitialize()
{
	UCadenceInputReplicationComponent::SetInputScheduler(GetWorld(), nullptr);

	SourceBuffers.Reset();
	ApplyContexts.Reset();
	WireStamps.Reset();
	DispatchInstances.Reset();

	Super::Deinitialize();
}

void UCadenceInputSubsystem::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	/** The dispatch instances own duplicated triggers and modifiers outside any UPROPERTY. */
	UCadenceInputSubsystem* This = CastChecked<UCadenceInputSubsystem>(InThis);
	for (TPair<TObjectKey<const UInputAction>, TUniquePtr<FCadenceInputActionInstance>>& Pair : This->DispatchInstances)
	{
		if (Pair.Value.IsValid())
		{
			Collector.AddPropertyReferences(StaticStruct<FCadenceInputActionInstance>(), Pair.Value.Get(), This);
		}
	}

	Super::AddReferencedObjects(InThis, Collector);
}

UCadenceInputSubsystem::FActionRing* UCadenceInputSubsystem::FindOrAddRing(int32 SourcePlayerId, const UInputAction* Action)
{
	FSourceBuffer& SourceBuffer = SourceBuffers.FindOrAdd(SourcePlayerId);

	/** Untrusted clients must not allocate unbounded per-source action rings; capped at MaxInputActionsPerSource. */
	if (SourceBuffer.Actions.Num() >= UE::Cadence::MaxInputActionsPerSource && !SourceBuffer.Actions.Contains(Action))
	{
		/** Once per source: a hostile sender reaches this per entry, so an unthrottled warning would flood the log. */
		if (SourceBuffer.bLoggedActionCap)
		{
			return nullptr;
		}
		SourceBuffer.bLoggedActionCap = true;
		UE_CADENCE_LOG(Warning, "Input ring refused for '%ls': source pid=%d already holds %d distinct actions (cap %d).",
			*GetNameSafe(Action), SourcePlayerId, SourceBuffer.Actions.Num(), UE::Cadence::MaxInputActionsPerSource);
		return nullptr;
	}

	FActionRing& Ring = SourceBuffer.Actions.FindOrAdd(Action);
	if (Ring.Slots.Num() != CadenceInputRingCapacity)
	{
		/** Slots default to Frame==Max() to mark empty until written. */
		Ring.Slots.SetNum(CadenceInputRingCapacity);
	}
	return &Ring;
}

const UCadenceInputSubsystem::FActionRing* UCadenceInputSubsystem::FindRing(int32 SourcePlayerId, const UInputAction* Action) const
{
	if (const FSourceBuffer* SourceBuffer = SourceBuffers.Find(SourcePlayerId))
	{
		return SourceBuffer->Actions.Find(Action);
	}
	return nullptr;
}

void UCadenceInputSubsystem::IngestEntry(int32 SourcePlayerId, uint64 Frame, const UInputAction* Action, const FCadenceInputEntry& Entry)
{
	check(IsInGameThread());
	if (!UE::Cadence::IsAssignedPlayerId(SourcePlayerId) || Action == nullptr)
	{
		return;
	}

	/** Null if source hit its distinct-action cap and this is a new action; entry is dropped. */
	FActionRing* RingPtr = FindOrAddRing(SourcePlayerId, Action);
	if (RingPtr == nullptr)
	{
		return;
	}

	FActionRing& Ring = *RingPtr;
	FFrameEntry& Slot = Ring.Slots[Frame % Ring.Slots.Num()];
	/** Only the frame's first entry sets ArrivedAt, because a repeat or a later event of the frame is no newer news. Only SimProxyDecay.Model 1 on a client reads it. */
	if (Slot.Frame != Frame)
	{
		const UWorld* World = GetWorld();
		const bool bReadsArrivedAt = World && World->GetNetMode() == NM_Client && SchedulesForwardedInput() && CVarCadenceInputSimProxyDecayModel.GetValueOnGameThread() == 1;
		Slot.ArrivedAt = bReadsArrivedAt ? ToRingFrame(SourcePlayerId, UCadenceSubsystem::GetCadenceFrameNumber(World)) : TNumericLimits<uint64>::Max();
	}
	Slot.Frame = Frame;
	Slot.Entry = Entry;

	/** Track highest frame for sim-proxy held-forward extrapolation. */
	if (Ring.NewestFrame == TNumericLimits<uint64>::Max() || Frame > Ring.NewestFrame)
	{
		Ring.NewestFrame = Frame;
	}
}

bool UCadenceInputSubsystem::IsLocalSourcePlayerId(int32 SourcePlayerId) const
{
	if (!UE::Cadence::IsAssignedPlayerId(SourcePlayerId) || GetWorld() == nullptr)
	{
		return true;
	}

	return FindLocalController(SourcePlayerId) != nullptr;
}

APlayerController* UCadenceInputSubsystem::FindLocalController(int32 SourcePlayerId) const
{
	const UWorld* World = GetWorld();
	if (World == nullptr || !UE::Cadence::IsAssignedPlayerId(SourcePlayerId))
	{
		return nullptr;
	}

	/** Iterate ALL local players, not just the first; split-screen player 2's ring must not be read through the remote (offset) branch. */
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC == nullptr || !PC->IsLocalController())
		{
			continue;
		}
		if (const APlayerState* PS = PC->PlayerState)
		{
			if (PS->GetPlayerId() == SourcePlayerId)
			{
				return PC;
			}
		}
	}

	return nullptr;
}

uint64 UCadenceInputSubsystem::ToRingFrame(int32 SourcePlayerId, uint64 LocalFrame) const
{
	/** Own ring is local-frame keyed; no conversion. */
	if (IsLocalSourcePlayerId(SourcePlayerId))
	{
		return LocalFrame;
	}

	/** Remote ring is server-frame keyed: the driver's mapping where it has one, else the tick offset, where unset falls back to identity (pre-handshake window), entries age out harmlessly. */
	uint64 Mapped = 0;
	if (MapLocalToServerFrameHook.IsBound() && MapLocalToServerFrameHook.Execute(LocalFrame, Mapped))
	{
		return Mapped;
	}
	const int32 Offset = UE::Cadence::GetTickOffset(GetWorld()).Get(0);
	const int64 RingFrame = static_cast<int64>(LocalFrame) + static_cast<int64>(Offset);
	return (RingFrame > 0) ? static_cast<uint64>(RingFrame) : 0;
}

bool UCadenceInputSubsystem::MapServerToLocalFrame(uint64 ServerFrame, uint64& OutLocalFrame) const
{
	if (MapServerToLocalFrameHook.IsBound() && MapServerToLocalFrameHook.Execute(ServerFrame, OutLocalFrame))
	{
		return OutLocalFrame > 0;
	}
	const TOptional<int32> TickOffset = UE::Cadence::GetTickOffset(GetWorld());
	if (!TickOffset.IsSet())
	{
		return false;
	}
	/** Computed as int64 with a negative guard: uint64 arithmetic underflows with a negative offset or early frames. */
	const int64 SignedLocalFrame = static_cast<int64>(ServerFrame) - static_cast<int64>(TickOffset.GetValue());
	if (SignedLocalFrame <= 0)
	{
		return false;
	}
	OutLocalFrame = static_cast<uint64>(SignedLocalFrame);
	return true;
}

const FCadenceInputEntry* UCadenceInputSubsystem::ReadNewestEntryAtOrBefore(int32 SourcePlayerId, uint64 Frame, const UInputAction* Action, uint64& OutFrame) const
{
	check(IsInGameThread());
	if (!UE::Cadence::IsAssignedPlayerId(SourcePlayerId) || Action == nullptr)
	{
		return nullptr;
	}

	const FActionRing* Ring = FindRing(SourcePlayerId, Action);
	if (Ring == nullptr || Ring->Slots.Num() == 0 || Ring->NewestFrame == TNumericLimits<uint64>::Max())
	{
		return nullptr;
	}

	/** Bound search to [min(Frame, NewestFrame), 0] to avoid replaying from a future frame and to start at a valid slot. */
	const int32 Capacity = Ring->Slots.Num();
	uint64 Search = FMath::Min(Frame, Ring->NewestFrame);

	/** Ring depth bounds the search; past that all entries are evicted. */
	for (int32 Steps = 0; Steps < Capacity; ++Steps)
	{
		const FFrameEntry& Slot = Ring->Slots[Search % Capacity];
		if (Slot.Frame == Search)
		{
			OutFrame = Search;
			return &Slot.Entry;
		}
		if (Search == 0)
		{
			break;
		}
		--Search;
	}
	return nullptr;
}

bool UCadenceInputSubsystem::ResolveInputForFrame(int32 SourcePlayerId, uint64 LocalFrame, const UInputAction* Action, ECadenceInputExtrapolation Extrapolation, FCadenceInputEntry& OutEntry, uint64& OutSourceFrame, bool bDecayHeld, float* OutDecayScale) const
{
	if (OutDecayScale != nullptr)
	{
		*OutDecayScale = 1.0f;
	}
	const uint64 RingFrame = ToRingFrame(SourcePlayerId, LocalFrame);

	const bool bShapeHeld = Extrapolation == ECadenceInputExtrapolation::Unbounded && SchedulesForwardedInput() && CVarCadenceInputSimProxyDecayModel.GetValueOnGameThread() == 1;

	/** Authoritative: the real input for this frame always wins, edges included. */
	if (const FCadenceInputEntry* Exact = ReadEntry(SourcePlayerId, RingFrame, Action))
	{
		OutEntry = *Exact;
		OutSourceFrame = RingFrame;
		/** Drop the end of a level that staleness already ended, so that Verse sees one end, as on the VerseInput proxy path. */
		if (bShapeHeld && IsSwallowedEnd(SourcePlayerId, RingFrame, OutEntry.TriggerEventMask, Action))
		{
			OutEntry.TriggerEventMask &= ~EndEvents;
		}
		return true;
	}

	if (Extrapolation == ECadenceInputExtrapolation::None)
	{
		return false;
	}

	/** Hold forward the newest real (not synthesized) input at or before this frame. */
	uint64 HeldFrame = RingFrame;
	const FCadenceInputEntry* Held = ReadNewestEntryAtOrBefore(SourcePlayerId, RingFrame, Action, HeldFrame);
	if (Held == nullptr)
	{
		return false;
	}

	/** The server processed every frame up to the heartbeat and sent an entry for each active one, so a newer frame without one was idle. */
	if (Extrapolation == ECadenceInputExtrapolation::Unbounded)
	{
		const FSourceBuffer* SourceBuffer = SourceBuffers.Find(SourcePlayerId);
		const uint64 Heartbeat = SourceBuffer ? SourceBuffer->NewestProcessedServerFrame : TNumericLimits<uint64>::Max();
		if (Heartbeat != TNumericLimits<uint64>::Max() && HeldFrame < FMath::Min(RingFrame, Heartbeat))
		{
			return false;
		}
	}

	/** Bounded hold: drop (never decay) stale entries; staleness only means age in server-apply, not offset+latency in sim-proxy. */
	if (Extrapolation == ECadenceInputExtrapolation::Bounded)
	{
		const int32 MaxHeldForward = CVarCadenceInputMaxHeldForwardFrames.GetValueOnGameThread();
		if (MaxHeldForward >= 0 && RingFrame > HeldFrame && (RingFrame - HeldFrame) > static_cast<uint64>(MaxHeldForward))
		{
			/** Count only dropped active entries; idle drops would spam counters every frame for inactive players. */
			if (IsEntryActive(*Held))
			{
				++DiagHeldForwardDropped;
			}
			return false;
		}
	}

	OutEntry = MakeHeldEntry(*Held);
	OutSourceFrame = HeldFrame;

	/** SimProxyDecay.Model 1: a pure function of the ring, so that a resim fires what the forward pass fired from the same entries. */
	if (bShapeHeld && RingFrame > HeldFrame && EnumHasAnyFlags(OutEntry.TriggerEventMask, LevelEvents))
	{
		const FHeldLevelSteps Steps = GetHeldLevelSteps(GetWorld());
		const uint64 StaleSteps = GetHeldStaleFrames(SourcePlayerId, RingFrame, HeldFrame, Action);
		const EInputActionValueType ValueType = OutEntry.Value.GetValueType();
		if (StaleSteps >= Steps.Release)
		{
			/** The level is stale, so it ends once, on the first frame resolved past the limit, as the VerseInput proxy releases a stale input.
			 *  A resim (bDecayHeld) steps every frame. The forward pass can skip frames, so it compares with the frame it ran last. */
			const FSourceBuffer* SourceBuffer = SourceBuffers.Find(SourcePlayerId);
			const uint64 LastForward = SourceBuffer ? SourceBuffer->LastForwardRingFrame : TNumericLimits<uint64>::Max();
			const uint64 Previous = !bDecayHeld && LastForward < RingFrame ? LastForward : RingFrame - 1;
			if (Previous > HeldFrame && IsStaleReleased(SourcePlayerId, Previous, Action))
			{
				return false;
			}
			OutEntry.Value = FInputActionValue(ValueType, FVector::ZeroVector);
			OutEntry.TriggerEventMask = ETriggerEvent::Completed;
			return true;
		}
		if (StaleSteps > Steps.Hold && ValueType != EInputActionValueType::Boolean)
		{
			const double DurationSeconds = FMath::Max(static_cast<double>(CVarCadenceInputSimProxyDecayDurationMs.GetValueOnGameThread()), 1.0) / 1000.0;
			const float Alpha = static_cast<float>(FMath::Clamp(static_cast<double>(StaleSteps - Steps.Hold) * Steps.StepSeconds / DurationSeconds, 0.0, 1.0));
			const float Scale = FMath::Lerp(CVarCadenceInputSimProxyDecayStartScale.GetValueOnGameThread(), CVarCadenceInputSimProxyDecayEndScale.GetValueOnGameThread(), Alpha);
			OutEntry.Value = FInputActionValue(ValueType, OutEntry.Value.Get<FVector>() * Scale);
			if (OutDecayScale != nullptr)
			{
				*OutDecayScale = Scale;
			}
		}
		return true;
	}

	/** A resim step past the newest real input holds a level that is as old as the steps between them; an axis fades with that age, a button holds. Variable frame only: the fixed model keeps its replay a reproduction of the forward pass. */
	if (!bShapeHeld && bDecayHeld && Extrapolation == ECadenceInputExtrapolation::Unbounded && RingFrame > HeldFrame && UCadenceSubsystem::IsVariableFrame(GetWorld())
		&& CVarCadenceInputSimProxyDecayEnable.GetValueOnGameThread() != 0 && OutEntry.Value.GetValueType() != EInputActionValueType::Boolean)
	{
		double StepSeconds = UCadenceSubsystem::GetPhysicsStepSeconds(GetWorld());
		if (StepSeconds <= 0.0)
		{
			StepSeconds = 1.0 / 30.0;
		}
		const double AgeSeconds = static_cast<double>(RingFrame - HeldFrame) * StepSeconds;
		const double DurationSeconds = FMath::Max(static_cast<double>(CVarCadenceInputSimProxyDecayDurationMs.GetValueOnGameThread()), 1.0) / 1000.0;
		const float Alpha = static_cast<float>(FMath::Clamp(AgeSeconds / DurationSeconds, 0.0, 1.0));
		const float Scale = FMath::Lerp(CVarCadenceInputSimProxyDecayStartScale.GetValueOnGameThread(), CVarCadenceInputSimProxyDecayEndScale.GetValueOnGameThread(), Alpha);
		OutEntry.Value = FInputActionValue(OutEntry.Value.GetValueType(), OutEntry.Value.Get<FVector>() * Scale);
		if (OutDecayScale != nullptr)
		{
			*OutDecayScale = Scale;
		}
	}
	return true;
}

uint64 UCadenceInputSubsystem::GetHeldStaleFrames(int32 SourcePlayerId, uint64 RingFrame, uint64 HeldFrame, const UInputAction* Action) const
{
	/** The observer runs ahead of the server by its tick offset plus the latency, so an entry arrives some frames after its own. Those frames are not staleness. */
	uint64 Since = HeldFrame;
	const FActionRing* Ring = FindRing(SourcePlayerId, Action);
	if (Ring != nullptr && !Ring->Slots.IsEmpty())
	{
		const FFrameEntry& Slot = Ring->Slots[HeldFrame % Ring->Slots.Num()];
		if (Slot.Frame == HeldFrame && Slot.ArrivedAt != TNumericLimits<uint64>::Max())
		{
			Since = FMath::Max(Since, Slot.ArrivedAt);
		}
	}
	return RingFrame > Since ? RingFrame - Since : 0;
}

bool UCadenceInputSubsystem::IsStaleReleased(int32 SourcePlayerId, uint64 RingFrame, const UInputAction* Action) const
{
	if (!SchedulesForwardedInput() || CVarCadenceInputSimProxyDecayModel.GetValueOnGameThread() != 1)
	{
		return false;
	}
	uint64 HeldFrame = RingFrame;
	const FCadenceInputEntry* Held = ReadNewestEntryAtOrBefore(SourcePlayerId, RingFrame, Action, HeldFrame);
	return Held != nullptr && HeldFrame < RingFrame && EnumHasAnyFlags(MakeHeldEntry(*Held).TriggerEventMask, LevelEvents)
		&& GetHeldStaleFrames(SourcePlayerId, RingFrame, HeldFrame, Action) >= GetHeldLevelSteps(GetWorld()).Release;
}

bool UCadenceInputSubsystem::IsSwallowedEnd(int32 SourcePlayerId, uint64 RingFrame, ETriggerEvent Mask, const UInputAction* Action) const
{
	/** A Started makes it a new activation, whose end is its own. */
	return EnumHasAnyFlags(Mask, EndEvents) && !EnumHasAnyFlags(Mask, ETriggerEvent::Started) && RingFrame > 0 && IsStaleReleased(SourcePlayerId, RingFrame - 1, Action);
}

const FCadenceInputEntry* UCadenceInputSubsystem::ReadEntry(int32 SourcePlayerId, uint64 Frame, const UInputAction* Action) const
{
	check(IsInGameThread());
	if (!UE::Cadence::IsAssignedPlayerId(SourcePlayerId) || Action == nullptr)
	{
		return nullptr;
	}

	/** Ring only allocated on first ingest; reads before first write or from pruned sources hit empty and divide by zero without this guard. */
	const FActionRing* Ring = FindRing(SourcePlayerId, Action);
	if (Ring != nullptr && !Ring->Slots.IsEmpty())
	{
		const FFrameEntry& Slot = Ring->Slots[Frame % Ring->Slots.Num()];
		if (Slot.Frame == Frame)
		{
			return &Slot.Entry;
		}
	}
	/** No entry means idle, warm-up, or evicted; caller treats as released/zero input. */
	return nullptr;
}

const FCadenceInputEntry* UCadenceInputSubsystem::ReadNewestEntry(int32 SourcePlayerId, const UInputAction* Action, uint64& OutFrame) const
{
	check(IsInGameThread());
	OutFrame = 0;
	if (!UE::Cadence::IsAssignedPlayerId(SourcePlayerId) || Action == nullptr)
	{
		return nullptr;
	}

	if (const FActionRing* Ring = FindRing(SourcePlayerId, Action))
	{
		/** Pruned sources keep map entries until sweep runs; check IsEmpty() despite NewestFrame being set. */
		if (Ring->NewestFrame != TNumericLimits<uint64>::Max() && !Ring->Slots.IsEmpty())
		{
			const FFrameEntry& Slot = Ring->Slots[Ring->NewestFrame % Ring->Slots.Num()];
			if (Slot.Frame == Ring->NewestFrame)
			{
				OutFrame = Ring->NewestFrame;
				return &Slot.Entry;
			}
		}
	}
	return nullptr;
}

void UCadenceInputSubsystem::PruneApplyContexts()
{
	/** Release contexts of destroyed pawns, and of pawns another player now owns (their key can never match again). */
	for (int32 Index = ApplyContexts.Num() - 1; Index >= 0; --Index)
	{
		FCadenceApplyContext& Context = ApplyContexts[Index];
		const APawn* Pawn = Context.BoundPawn.Get();
		const APlayerState* PawnPlayer = Pawn ? Pawn->GetPlayerState() : nullptr;
		if (Pawn == nullptr)
		{
			ApplyContexts.RemoveAtSwap(Index);
		}
		else if (PawnPlayer != nullptr && PawnPlayer->GetPlayerId() != Context.SourcePlayerId)
		{
			if (IsValid(Context.InputComponent))
			{
				Context.InputComponent->DestroyComponent();
			}
			ApplyContexts.RemoveAtSwap(Index);
		}
	}

	PruneDepartedSourceBuffers();
}

void UCadenceInputSubsystem::DumpAndResetDiagnosticCounters()
{
	UE_CADENCE_LOG(Display, "[cadence.Input] %ls heldForwardDropped=%d starvedServerFrames=%d reconcileOutOfWindow=%d prunedSources=%d",
		*CadenceWorldTag(GetWorld()), DiagHeldForwardDropped, DiagStarvedServerFrames, DiagReconcileOutOfWindow, DiagPrunedSources);
	UE_CADENCE_LOG(Display, "[cadence.Input.Net] %ls %ls", *CadenceWorldTag(GetWorld()), *NetStats.ToString());
	NetStats = FCadenceInputNetStats();

	/** Reset on read, making them per-test measurements, not session totals. */
	DiagHeldForwardDropped = 0;
	DiagStarvedServerFrames = 0;
	DiagReconcileOutOfWindow = 0;
	DiagPrunedSources = 0;
}

void UCadenceInputSubsystem::PruneDepartedSourceBuffers()
{
	/** Departed players must be pruned; PlayerIds never reuse and dead rings waste memory and CPU every sub-tick. */
	const UWorld* World = GetWorld();
	const AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
	if (GameState == nullptr)
	{
		/** No authority on connected players; keep everything (safe) until GameState exists. */
		return;
	}

	/** Prune only on PRESENT-THEN-ABSENT: entries may arrive before PlayerState replicates, so "absent" alone deletes early input. */
	LivePlayerIdScratch.Reset();
	for (const APlayerState* PS : GameState->PlayerArray)
	{
		if (PS != nullptr)
		{
			LivePlayerIdScratch.Add(PS->GetPlayerId());
		}
	}

	for (TMap<int32, FSourceBuffer>::TIterator It = SourceBuffers.CreateIterator(); It; ++It)
	{
		const bool bLive = LivePlayerIdScratch.Contains(It.Key());
		if (bLive)
		{
			It.Value().bSeenConnected = true;
			continue;
		}

		if (It.Value().bSeenConnected)
		{
			++DiagPrunedSources;
			It.RemoveCurrent();
		}
	}
}

void UCadenceInputSubsystem::AddServerInputSubscription(const UInputAction* Action, ETriggerEvent TriggerEventMask)
{
	if (Action == nullptr || TriggerEventMask == ETriggerEvent::None)
	{
		return;
	}
	ETriggerEvent& Subscribed = ServerInputSubscriptions.FindOrAdd(Action);
	if ((Subscribed & TriggerEventMask) != TriggerEventMask)
	{
		Subscribed |= TriggerEventMask;
		bServerInputSubscriptionsDirty = true;
	}
}

void UCadenceInputSubsystem::SyncServerInputSubscriptions()
{
	UCadenceSubsystem* Cadence = GetWorld() ? GetWorld()->GetSubsystem<UCadenceSubsystem>() : nullptr;
	if (Cadence == nullptr || !bServerInputSubscriptionsDirty)
	{
		return;
	}
	bServerInputSubscriptionsDirty = false;
	for (const TPair<TObjectKey<const UInputAction>, ETriggerEvent>& Pair : ServerInputSubscriptions)
	{
		if (const UInputAction* Action = Pair.Key.ResolveObjectPtr())
		{
			Cadence->ServerAddInputSubscription(Action, Pair.Value);
		}
	}
}

uint64 UCadenceInputSubsystem::MeasurePayloadBytes(const FCadenceNetInputBatch& Batch)
{
	if (CVarCadenceInputMeasureBandwidth.GetValueOnGameThread() == 0)
	{
		return 0;
	}
	FBitWriter Writer(0, /*bAllowResize*/ true);
	bool bSuccess = false;
	const_cast<FCadenceNetInputBatch&>(Batch).NetSerialize(Writer, nullptr, bSuccess);
	return static_cast<uint64>(Writer.GetNumBytes());
}

void UCadenceInputSubsystem::RecordFanOutSent(const FCadenceNetInputBatch& Batch)
{
	++NetStats.FanOutBatchesSent;
	NetStats.FanOutEntriesSent += Batch.NumEntries();
	NetStats.FanOutPayloadBytesSent += MeasurePayloadBytes(Batch);
}

void UCadenceInputSubsystem::FireServerInputForFrame(uint64 CadenceFrame)
{
	check(IsInGameThread());

	/** Main gate shared with client capture/replication; RunFixedTicks restricts to server authority. */
	if (CVarCadenceInputEnable.GetValueOnGameThread() == 0)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	PruneApplyContexts();

	/** What this frame's externally applied input (Verse input raised inside the tick) is recorded at. */
	LastServerAppliedFrame = CadenceFrame;

	/** CadenceFrame is solver-frame basis; client stamped each entry at its target server frame. */
	const bool bLog = CVarCadenceDebugLogServerInput.GetValueOnGameThread() != 0;

	TArray<TWeakObjectPtr<APlayerState>> SourceStates;
	SnapshotPlayerStates(SourceStates);

	TArray<const UInputAction*> BoundActions;
	FCadenceInputSinks Sinks;
	for (const TWeakObjectPtr<APlayerState>& PSWeak : SourceStates)
	{
		const APlayerState* PS = PSWeak.Get();
		if (!IsInputSourcePlayer(PS))
		{
			continue;
		}

		/** A local controller's input is processed by its own input stack. */
		const APlayerController* SourcePC = PS->GetPlayerController();
		if (SourcePC == nullptr || SourcePC->IsLocalController())
		{
			continue;
		}
		const int32 SourcePlayerId = PS->GetPlayerId();

		/** Decided once per action before any dispatch, so every component and the fan-out see the same applied input. */
		ResolveServerAppliedInput(SourcePlayerId, CadenceFrame);

		/** Gathered before any dispatch: a fired handler can destroy the controller or change components. */
		Sinks.Reset();
		GatherInputSinks(*PS, ECadenceInputPass::Server, /*bIncludePawn*/ true, Sinks);
		for (const TWeakObjectPtr<UEnhancedInputComponent>& Sink : Sinks)
		{
			ApplyServerInputToComponent(SourcePlayerId, CadenceFrame, Sink, BoundActions, bLog);
		}

		/** A handler may have destroyed the controller. */
		if (APlayerController* LivePC = PS->GetPlayerController(); LivePC != nullptr && OnServerInputApplied.IsBound())
		{
			BroadcastServerAppliedInput(*LivePC, SourcePlayerId, CadenceFrame);
		}
	}

	SyncServerInputSubscriptions();
	FanOutServerInput(CadenceFrame);
}

void UCadenceInputSubsystem::BroadcastServerAppliedInput(APlayerController& SourcePC, int32 SourcePlayerId, uint64 ServerFrame)
{
	const FSourceBuffer* SourceBuffer = SourceBuffers.Find(SourcePlayerId);
	if (SourceBuffer == nullptr)
	{
		return;
	}

	/** Copied before any broadcast: a listener runs gameplay code that can add sources and reallocate the buffers. */
	TArray<TPair<TWeakObjectPtr<const UInputAction>, FCadenceInputEntry>, TInlineAllocator<8>> Applied;
	for (const TPair<TObjectKey<const UInputAction>, FActionRing>& ActionPair : SourceBuffer->Actions)
	{
		const UInputAction* Action = ActionPair.Key.ResolveObjectPtr();
		const FCadenceInputEntry* Entry = Action ? FindAppliedEntry(SourcePlayerId, ServerFrame, Action) : nullptr;
		if (Entry != nullptr && Entry->TriggerEventMask != ETriggerEvent::None)
		{
			Applied.Emplace(Action, *Entry);
		}
	}

	TWeakObjectPtr<APlayerController> WeakPC(&SourcePC);
	for (const TPair<TWeakObjectPtr<const UInputAction>, FCadenceInputEntry>& Pair : Applied)
	{
		for (const ETriggerEvent Event : FiringOrder)
		{
			APlayerController* PC = WeakPC.Get();
			if (PC == nullptr)
			{
				return;
			}
			const UInputAction* Action = Pair.Key.Get();
			if (Action == nullptr)
			{
				break;
			}
			if (EnumHasAnyFlags(Pair.Value.TriggerEventMask, Event))
			{
				OnServerInputApplied.Broadcast(*PC, Action, Event, Pair.Value, ServerFrame);
			}
		}
	}
}

void UCadenceInputSubsystem::ServerRecordExternallyAppliedInput(const APlayerController& SourcePC, const UInputAction* Action, ETriggerEvent TriggerEvent, const FVector& Value, float ElapsedTime)
{
	check(IsInGameThread());

	const UWorld* World = GetWorld();
	const APlayerState* PS = SourcePC.PlayerState;
	if (CVarCadenceInputEnable.GetValueOnGameThread() == 0 || World == nullptr || World->GetNetMode() == NM_Client || Action == nullptr
		|| !IsInputSourcePlayer(PS) || SourcePC.IsLocalController() || LastServerAppliedFrame == TNumericLimits<uint64>::Max())
	{
		return;
	}

	const int32 SourcePlayerId = PS->GetPlayerId();
	FActionRing* Ring = FindOrAddRing(SourcePlayerId, Action);
	if (Ring == nullptr)
	{
		return;
	}
	if (Ring->AppliedSlots.Num() != CadenceInputRingCapacity)
	{
		Ring->AppliedSlots.SetNum(CadenceInputRingCapacity);
	}

	FCadenceInputEntry Entry;
	Entry.Value = FInputActionValue(Action->ValueType, Value);
	Entry.TriggerEventMask = TriggerEvent;
	Entry.ElapsedProcessedTime = ElapsedTime;

	/** The frame's Cadence apply wrote the slot first, idle or the previous frame's carried level; the frame's first raise replaces it and later ones of the same step fold in as a same-tick tap. */
	const uint64 Frame = LastServerAppliedFrame;
	FFrameEntry& Slot = Ring->AppliedSlots[Frame % CadenceInputRingCapacity];
	if (Slot.Frame != Frame || Slot.bCarriedLevel)
	{
		Slot.Frame = Frame;
		Slot.Entry = Entry;
		Slot.CarriedLateEdges = ETriggerEvent::None;
		Slot.bCarriedLevel = false;
	}
	else
	{
		MergeInputEntry(Slot.Entry, Entry);
	}

	if (FSourceBuffer* SourceBuffer = SourceBuffers.Find(SourcePlayerId))
	{
		SourceBuffer->bExternallyRecorded = true;
		if (SourceBuffer->LastAppliedFrame == TNumericLimits<uint64>::Max() || Frame > SourceBuffer->LastAppliedFrame)
		{
			SourceBuffer->LastAppliedFrame = Frame;
		}
	}

	if (CVarCadenceDebugLogServerInput.GetValueOnGameThread() != 0)
	{
		UE_CADENCE_LOG(Log, "[server] external %ls pid=%d sf=%llu trigger=%ls value=%ls", *GetNameSafe(Action), SourcePlayerId, (unsigned long long)Frame, *UE::Input::LexToString(TriggerEvent), *Value.ToString());
	}
}

bool UCadenceInputSubsystem::HasLocalRecorder(const APlayerController* PC)
{
	return PC != nullptr && Cast<UCadencePlayerInput>(PC->PlayerInput) != nullptr;
}

void UCadenceInputSubsystem::ResolveServerAppliedInput(int32 SourcePlayerId, uint64 ServerFrame)
{
	FSourceBuffer* SourceBuffer = SourceBuffers.Find(SourcePlayerId);
	if (SourceBuffer == nullptr)
	{
		return;
	}

	for (TPair<TObjectKey<const UInputAction>, FActionRing>& ActionPair : SourceBuffer->Actions)
	{
		const UInputAction* Action = ActionPair.Key.ResolveObjectPtr();
		if (Action == nullptr)
		{
			continue;
		}
		FActionRing& Ring = ActionPair.Value;

		if (Ring.AppliedSlots.Num() != CadenceInputRingCapacity)
		{
			Ring.AppliedSlots.SetNum(CadenceInputRingCapacity);
		}

		FCadenceInputEntry Applied;
		uint64 SourceFrame = ServerFrame;
		bool bCarriedLevel = false;
		if (!ResolveInputForFrame(SourcePlayerId, ServerFrame, Action, ECadenceInputExtrapolation::Bounded, Applied, SourceFrame))
		{
			/** Count only starvation (was active, now missing), not idle. */
			uint64 NewestFrame = 0;
			const FCadenceInputEntry* Newest = ReadNewestEntry(SourcePlayerId, Action, NewestFrame);
			if (Newest != nullptr && IsEntryActive(*Newest))
			{
				++DiagStarvedServerFrames;
			}
			Applied = MakeIdleEntry(Action);

			/** An externally raised action keeps the level its last raise left until a release raise ends it, as the handlers that own it do between raises. */
			const FFrameEntry* Previous = (SourceBuffer->bExternallyRecorded && ServerFrame > 0) ? &Ring.AppliedSlots[(ServerFrame - 1) % CadenceInputRingCapacity] : nullptr;
			if (Previous != nullptr && Previous->Frame == ServerFrame - 1)
			{
				Applied = MakeHeldEntry(Previous->Entry);
				bCarriedLevel = true;
			}
		}

		/** A late edge fires once, with the first frame applied after it arrived. */
		Applied.TriggerEventMask |= Ring.PendingLateEdges;
		Ring.PendingLateEdges = ETriggerEvent::None;

		FFrameEntry& Slot = Ring.AppliedSlots[ServerFrame % CadenceInputRingCapacity];
		Slot.Frame = ServerFrame;
		Slot.Entry = Applied;
		Slot.CarriedLateEdges = ETriggerEvent::None;
		Slot.bCarriedLevel = bCarriedLevel;
	}

	SourceBuffer->LastAppliedFrame = ServerFrame;
}

const FCadenceInputEntry* UCadenceInputSubsystem::FindAppliedEntry(int32 SourcePlayerId, uint64 ServerFrame, const UInputAction* Action) const
{
	const FActionRing* Ring = FindRing(SourcePlayerId, Action);
	if (Ring == nullptr || Ring->AppliedSlots.IsEmpty())
	{
		return nullptr;
	}

	const FFrameEntry& Slot = Ring->AppliedSlots[ServerFrame % Ring->AppliedSlots.Num()];
	return (Slot.Frame == ServerFrame) ? &Slot.Entry : nullptr;
}

void UCadenceInputSubsystem::FanOutServerInput(uint64 ServerFrame)
{
	UWorld* World = GetWorld();
	UCadenceSubsystem* Cadence = World ? World->GetSubsystem<UCadenceSubsystem>() : nullptr;
	if (Cadence == nullptr || CVarCadenceInputReplicateToSimProxies.GetValueOnGameThread() == 0)
	{
		return;
	}

	const int32 ReplWindow = GetCadenceReplicationWindow();
	const uint64 Oldest = (ServerFrame >= (static_cast<uint64>(ReplWindow) - 1)) ? (ServerFrame - (static_cast<uint64>(ReplWindow) - 1)) : 0;

	TArray<FCadenceInputHeartbeat> Heartbeats;
	FCadenceNetInputBatch Batch;
	for (const TPair<int32, FSourceBuffer>& SourcePair : SourceBuffers)
	{
		const int32 SourcePlayerId = SourcePair.Key;
		if (!UE::Cadence::IsAssignedPlayerId(SourcePlayerId))
		{
			continue;
		}

		/** A listen-server host's own input is authoritative as captured: its ring is what was applied, captured up to the previous frame (capture runs after this). */
		const bool bLocalSource = IsLocalSourcePlayerId(SourcePlayerId);

		/** A listen host's own ring is keyed by its frames, which the variable frame does not map one to one onto steps. */
		if (bLocalSource && UCadenceSubsystem::IsVariableFrame(GetWorld()))
		{
			continue;
		}
		const uint64 NewestProcessed = bLocalSource
			? ((ServerFrame > 0) ? ServerFrame - 1 : TNumericLimits<uint64>::Max())
			: SourcePair.Value.LastAppliedFrame;
		if (NewestProcessed == TNumericLimits<uint64>::Max())
		{
			continue;
		}

		Batch.Windows.Reset();
		for (const TPair<TObjectKey<const UInputAction>, FActionRing>& ActionPair : SourcePair.Value.Actions)
		{
			const UInputAction* Action = ActionPair.Key.ResolveObjectPtr();
			if (Action == nullptr)
			{
				continue;
			}

			/** Redundant window self-heals dropped packets; windows with activity carry the explicit idle frames after it, the heartbeat covers the rest. */
			FCadenceNetInputActionWindow& Window = Batch.Windows.AddDefaulted_GetRef();
			Window.Action = Action;
			bool bAnyActive = false;
			for (uint64 Frame = Oldest; Frame <= ServerFrame; ++Frame)
			{
				const FCadenceInputEntry* Entry = bLocalSource ? ReadEntry(SourcePlayerId, Frame, Action) : FindAppliedEntry(SourcePlayerId, Frame, Action);
				if (Entry != nullptr)
				{
					bAnyActive |= IsEntryActive(*Entry);
					Window.Entries.Add(MakeNetEntry(Frame, *Entry, *Action));
				}
			}
			if (Window.Entries.IsEmpty() || !bAnyActive)
			{
				Batch.Windows.Pop(EAllowShrinking::No);
			}
		}
		Batch.TrimToWireLimits();
		if (!Batch.Windows.IsEmpty() && ensure(Batch.IsWithinWireLimits()))
		{
			Cadence->ServerFanOutProxyInput(SourcePlayerId, Batch);
		}

		FCadenceInputHeartbeat& Heartbeat = Heartbeats.AddDefaulted_GetRef();
		Heartbeat.SourcePlayerId = SourcePlayerId;
		Heartbeat.ServerFrame = static_cast<uint32>(NewestProcessed);
	}

	/** After the windows, so a client that gets both in one packet lands the entries before the frames they cover are declared. */
	if (!Heartbeats.IsEmpty())
	{
		Cadence->ServerFanOutInputHeartbeat(Heartbeats);
	}
}

void UCadenceInputSubsystem::IngestServerEntry(int32 SourcePlayerId, uint64 ServerFrame, const UInputAction* Action, FCadenceInputEntry Entry)
{
	check(IsInGameThread());
	if (!UE::Cadence::IsAssignedPlayerId(SourcePlayerId) || Action == nullptr)
	{
		return;
	}

	if (!ValidateServerInput(SourcePlayerId, Action, ServerFrame, Entry))
	{
		return;
	}

	/** A frame already applied cannot change: storing it would make the fan-out report input the server never ran. */
	const FSourceBuffer* SourceBuffer = SourceBuffers.Find(SourcePlayerId);
	if (SourceBuffer != nullptr && SourceBuffer->LastAppliedFrame != TNumericLimits<uint64>::Max() && ServerFrame <= SourceBuffer->LastAppliedFrame)
	{
		CarryLateEdges(SourcePlayerId, ServerFrame, Action, Entry);
		return;
	}

	IngestEntry(SourcePlayerId, ServerFrame, Action, Entry);
}

void UCadenceInputSubsystem::CarryLateEdges(int32 SourcePlayerId, uint64 ServerFrame, const UInputAction* Action, const FCadenceInputEntry& Entry)
{
	const ETriggerEvent Edges = Entry.TriggerEventMask & EdgeEvents;
	const FSourceBuffer* SourceBuffer = SourceBuffers.Find(SourcePlayerId);
	if (Edges == ETriggerEvent::None || SourceBuffer == nullptr)
	{
		return;
	}

	/** An edge older than the hold-forward bound is dropped rather than fired long after the fact. */
	const int32 MaxHeldForward = CVarCadenceInputMaxHeldForwardFrames.GetValueOnGameThread();
	const uint64 LastAppliedFrame = SourceBuffer->LastAppliedFrame;
	if (MaxHeldForward >= 0 && (LastAppliedFrame - ServerFrame) > static_cast<uint64>(MaxHeldForward))
	{
		return;
	}

	FActionRing* Ring = FindOrAddRing(SourcePlayerId, Action);
	if (Ring == nullptr)
	{
		return;
	}
	if (Ring->AppliedSlots.Num() != CadenceInputRingCapacity)
	{
		Ring->AppliedSlots.SetNum(CadenceInputRingCapacity);
	}

	/** No applied record means the action was new: that frame applied it as idle. */
	FFrameEntry& Slot = Ring->AppliedSlots[ServerFrame % CadenceInputRingCapacity];
	if (Slot.Frame != ServerFrame)
	{
		Slot.Frame = ServerFrame;
		Slot.Entry = MakeIdleEntry(Action);
		Slot.CarriedLateEdges = ETriggerEvent::None;
	}

	/** Every redundant re-send of the late frame carries the same edges; only the first may. */
	const ETriggerEvent NewEdges = Edges & ~(Slot.Entry.TriggerEventMask | Slot.CarriedLateEdges);
	if (NewEdges == ETriggerEvent::None)
	{
		return;
	}
	Ring->PendingLateEdges |= NewEdges;
	Slot.CarriedLateEdges |= NewEdges;

	if (CVarCadenceDebugLogServerInput.GetValueOnGameThread() != 0)
	{
		UE_CADENCE_LOG(Log, "[server] late edge %ls pid=%d sf=%llu lastApplied=%llu edges=%ls -> carried to the next applied frame",
			*GetNameSafe(Action), SourcePlayerId, (unsigned long long)ServerFrame, (unsigned long long)LastAppliedFrame, *UE::Input::LexToString(NewEdges));
	}
}

void UCadenceInputSubsystem::ApplyServerInputToComponent(int32 SourcePlayerId, uint64 CadenceFrame, const TWeakObjectPtr<UEnhancedInputComponent>& Component, TArray<const UInputAction*>& BoundActionsScratch, bool bLog)
{
	if (!Component.IsValid())
	{
		return;
	}

	/** Read once per distinct action, not per binding, to avoid double-firing same-action multiple bindings. */
	GatherBoundActions(Component.Get(), BoundActionsScratch);
	for (const UInputAction* Action : BoundActionsScratch)
	{
		/** What a sink binds is what the server applies, so it is what clients must send. */
		AddServerInputSubscription(Action, AllTriggerEvents);

		/** Re-check: previous action's handler may have destroyed the pawn or component. */
		if (!Component.IsValid())
		{
			break;
		}

		/** Copied: the dispatch runs gameplay code. */
		const FCadenceInputEntry* AppliedPtr = FindAppliedEntry(SourcePlayerId, CadenceFrame, Action);
		if (AppliedPtr == nullptr)
		{
			continue;
		}
		const FCadenceInputEntry Applied = *AppliedPtr;

		const int32 NumFired = FireBuffered(Component.Get(), Action, Applied);
		if (bLog && NumFired > 0)
		{
			UE_CADENCE_LOG(Log, "[server] fire %ls on %ls pid=%d trigger=%ls delegates=%d value=%ls sf=%llu",
				*GetNameSafe(Action), *GetNameSafe(Component.Get()), SourcePlayerId, *UE::Input::LexToString(Applied.TriggerEventMask), NumFired,
				*Applied.Value.Get<FVector>().ToString(), (unsigned long long)CadenceFrame);
		}
	}
}

void UCadenceInputSubsystem::FireSimProxyInputForFrame(uint64 ClientFrame)
{
	check(IsInGameThread());

	if (CVarCadenceInputEnable.GetValueOnGameThread() == 0)
	{
		return;
	}

	if (GetWorld() == nullptr)
	{
		return;
	}

	PruneApplyContexts();

	const bool bLog = CVarCadenceDebugLogSimProxyInput.GetValueOnGameThread() != 0;

	TArray<TWeakObjectPtr<APlayerState>> SourceStates;
	SnapshotPlayerStates(SourceStates);

	TArray<const UInputAction*> BoundActions;
	FCadenceInputSinks Sinks;
	for (const TWeakObjectPtr<APlayerState>& PSWeak : SourceStates)
	{
		const APlayerState* PS = PSWeak.Get();
		if (!IsInputSourcePlayer(PS))
		{
			continue;
		}
		const int32 SourcePlayerId = PS->GetPlayerId();
		/** Our own players' input is processed locally; only other players' input fires from the ring. */
		if (IsLocalSourcePlayerId(SourcePlayerId))
		{
			continue;
		}

		/** Gathered before any dispatch: a fired handler can change the player state's components. */
		Sinks.Reset();
		GatherInputSinks(*PS, ECadenceInputPass::Observer, /*bIncludePawn*/ true, Sinks);
		for (const TWeakObjectPtr<UEnhancedInputComponent>& Sink : Sinks)
		{
			ApplyRemoteInputToComponent(SourcePlayerId, ClientFrame, Sink, BoundActions, TEXT("[simproxy]"), bLog, /*bRecordApplied*/ true);
		}

		/** A handler may have destroyed the player state. */
		if (const APlayerState* LivePS = PSWeak.Get())
		{
			FireRemoteInputToListeners(*LivePS, SourcePlayerId, ClientFrame, /*bRecordApplied*/ true, TEXT("[simproxy]"), bLog);
		}

		if (FSourceBuffer* SourceBuffer = SourceBuffers.Find(SourcePlayerId))
		{
			SourceBuffer->LastForwardRingFrame = ToRingFrame(SourcePlayerId, ClientFrame);
		}
	}
}

void UCadenceInputSubsystem::SnapshotPlayerStates(TArray<TWeakObjectPtr<APlayerState>>& OutStates) const
{
	OutStates.Reset();
	const UWorld* World = GetWorld();
	const AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
	if (GameState == nullptr)
	{
		return;
	}

	OutStates.Reserve(GameState->PlayerArray.Num());
	for (APlayerState* PS : GameState->PlayerArray)
	{
		if (PS != nullptr)
		{
			OutStates.Add(PS);
		}
	}
}

void UCadenceInputSubsystem::GatherInputSinks(const APlayerState& PS, ECadenceInputPass Pass, bool bIncludePawn, FCadenceInputSinks& OutSinks)
{
	/** Our own pawn is AutonomousProxy on a client and locally controlled on a listen server: its input stack drives it. */
	APawn* Pawn = bIncludePawn ? PS.GetPawn() : nullptr;
	const bool bRemotePawn = Pawn != nullptr
		&& ((Pass == ECadenceInputPass::Server) ? !Pawn->IsLocallyControlled() : (Pawn->GetLocalRole() == ROLE_SimulatedProxy));
	if (bRemotePawn)
	{
		const FApplyTarget Target = ResolveApplyTarget(PS.GetPlayerId(), Pawn);
		if (Target.IsUsable())
		{
			OutSinks.Add(Target.InputComponent);
		}
	}

	/** A remote controller processes no local input, so a component it owns off the input stack exists only to receive this player's input, such as a receiver another plugin adds. */
	const APlayerController* PC = PS.GetPlayerController();
	if (Pass == ECadenceInputPass::Server && PC != nullptr && !PC->IsLocalController())
	{
		TInlineComponentArray<UEnhancedInputComponent*> ControllerComponents(PC);
		for (UEnhancedInputComponent* Component : ControllerComponents)
		{
			if (Component != PC->InputComponent.Get() && !PC->IsInputComponentInStack(Component))
			{
				OutSinks.Add(Component);
			}
		}
	}

	GatherInputReceivers(&PS, OutSinks);
}

void UCadenceInputSubsystem::ApplyRemoteInputToComponent(int32 SourcePlayerId, uint64 LocalFrame, const TWeakObjectPtr<UEnhancedInputComponent>& Component, TArray<const UInputAction*>& BoundActionsScratch, const TCHAR* Tag, bool bLog, bool bRecordApplied)
{
	if (!Component.IsValid())
	{
		return;
	}

	GatherBoundActions(Component.Get(), BoundActionsScratch);
	for (const UInputAction* Action : BoundActionsScratch)
	{
		/** Re-check: previous action's handler may have destroyed the pawn or component. */
		if (!Component.IsValid())
		{
			break;
		}

		/** One policy for forward and replay: real input if available, else hold the newest level forward; a resim improves on the forward pass if newer input has arrived since. */
		const uint64 RingFrame = ToRingFrame(SourcePlayerId, LocalFrame);
		uint64 AppliedFrame = RingFrame;
		FCadenceInputEntry Entry;
		float DecayScale = 1.0f;
		/** SimProxyDecay.Model 0: only a replay decays a held level, so the forward pass records it undecayed. Model 1: both decay it, and the record holds the decayed value. */
		const bool bResolved = ResolveInputForFrame(SourcePlayerId, LocalFrame, Action, ECadenceInputExtrapolation::Unbounded, Entry, AppliedFrame, /*bDecayHeld*/ !bRecordApplied, &DecayScale);
		if (!bResolved)
		{
			Entry = MakeIdleEntry(Action);
		}

		/** Recorded even when nothing fired: idle is a prediction too, and a late press must be caught as much as a late release. */
		if (bRecordApplied)
		{
			if (FActionRing* Ring = FindOrAddRing(SourcePlayerId, Action))
			{
				if (Ring->AppliedSlots.Num() != CadenceInputRingCapacity)
				{
					Ring->AppliedSlots.SetNum(CadenceInputRingCapacity);
				}
				FFrameEntry& Applied = Ring->AppliedSlots[RingFrame % CadenceInputRingCapacity];
				Applied.Frame = RingFrame;
				Applied.Entry = Entry;
			}
		}

		if (!bResolved)
		{
			continue;
		}

		const int32 NumFired = FireBuffered(Component.Get(), Action, Entry);
		if (bLog && NumFired > 0)
		{
			/** sf = server frame mapping; applied_sf = entry origin; stale = held-forward frames; decay = scale a resim applied to a held level. */
			UE_CADENCE_LOG(Log, "%ls fire %ls on %ls pid=%d trigger=%ls delegates=%d value=%ls lf=%llu sf=%llu applied_sf=%llu stale=%llu decay=%.2f",
				Tag, *GetNameSafe(Action), *GetNameSafe(Component.Get()), SourcePlayerId, *UE::Input::LexToString(Entry.TriggerEventMask), NumFired, *Entry.Value.Get<FVector>().ToString(),
				LocalFrame, RingFrame, AppliedFrame, (RingFrame > AppliedFrame) ? (RingFrame - AppliedFrame) : 0, DecayScale);
		}
	}
}

void UCadenceInputSubsystem::FireRemoteInputToListeners(const APlayerState& SourcePS, int32 SourcePlayerId, uint64 LocalFrame, bool bRecordApplied, const TCHAR* Tag, bool bLog)
{
	if (!OnClientRemoteInputFired.IsBound())
	{
		return;
	}

	/** Snapshotted: a listener runs gameplay code that can add actions and reallocate the rings. */
	TArray<const UInputAction*> Actions;
	GatherSourceActions(SourcePlayerId, Actions);
	const TWeakObjectPtr<const APlayerState> WeakPS(&SourcePS);
	for (const UInputAction* Action : Actions)
	{
		/** The same policy as the sink path: the real entry, else the newest level held forward, with the same decay. */
		const uint64 RingFrame = ToRingFrame(SourcePlayerId, LocalFrame);
		uint64 AppliedFrame = RingFrame;
		FCadenceInputEntry Entry;
		float DecayScale = 1.0f;
		bool bResolved = ResolveInputForFrame(SourcePlayerId, LocalFrame, Action, ECadenceInputExtrapolation::Unbounded, Entry, AppliedFrame, /*bDecayHeld*/ !bRecordApplied, &DecayScale);
		if (!bResolved)
		{
			Entry = MakeIdleEntry(Action);
		}

		if (bRecordApplied)
		{
			if (FActionRing* Ring = FindOrAddRing(SourcePlayerId, Action))
			{
				if (Ring->AppliedSlots.Num() != CadenceInputRingCapacity)
				{
					Ring->AppliedSlots.SetNum(CadenceInputRingCapacity);
				}
				FFrameEntry& Applied = Ring->AppliedSlots[RingFrame % CadenceInputRingCapacity];
				Applied.Frame = RingFrame;
				Applied.Entry = Entry;
				Ring->ReplayedFromFrame = TNumericLimits<uint64>::Max();

				/** Fire late forwarded events once, merged into this frame's entry. The applied slot above keeps only this frame's prediction. */
				if (Ring->PendingLateInput.IsSet())
				{
					FCadenceInputEntry Late = Ring->PendingLateInput.GetValue();
					Ring->PendingLateInput.Reset();
					MergeInputEntry(Late, Entry);
					Entry = Late;
					bResolved = true;
				}
			}
		}
		else if (FActionRing* Ring = FindOrAddRing(SourcePlayerId, Action))
		{
			/** This resim replays the frames it was queued for, so clear the mark now. Under the variable frame the next forward apply can be a physics step away, and input that arrives after this resim must be carried again. */
			Ring->ReplayedFromFrame = TNumericLimits<uint64>::Max();
		}

		if (!bResolved)
		{
			continue;
		}

		int32 NumFired = 0;
		for (const ETriggerEvent Event : FiringOrder)
		{
			if (!EnumHasAnyFlags(Entry.TriggerEventMask, Event))
			{
				continue;
			}
			const APlayerState* PS = WeakPS.Get();
			if (PS == nullptr)
			{
				return;
			}
			OnClientRemoteInputFired.Broadcast(*PS, Action, Event, Entry, LocalFrame, !bRecordApplied);
			++NumFired;
		}
		if (bLog && NumFired > 0)
		{
			UE_CADENCE_LOG(Log, "%ls fire %ls to listeners pid=%d trigger=%ls events=%d value=%ls lf=%llu sf=%llu applied_sf=%llu stale=%llu decay=%.2f",
				Tag, *GetNameSafe(Action), SourcePlayerId, *UE::Input::LexToString(Entry.TriggerEventMask), NumFired, *Entry.Value.Get<FVector>().ToString(),
				LocalFrame, RingFrame, AppliedFrame, (RingFrame > AppliedFrame) ? (RingFrame - AppliedFrame) : 0, DecayScale);
		}
	}
}

namespace
{
	/** Replay filter shared by the pawn and controller paths: only delegates bound on components owned by something this resim rewound (the pawn, a replayed actor), the controller or its player state (receivers its owner pushed); UI, menu and other stack components never re-fire. */
	static bool IsReplayableRecord(const FCadenceInputEventRecord& EventRecord, const APlayerController* PC, const APlayerState* PS, const APawn* Pawn, TConstArrayView<UObject*> ReplayObjects)
	{
		const UInputComponent* Component = EventRecord.InputComponent.Get();
		const AActor* Owner = Component ? Component->GetOwner() : nullptr;
		if (Owner == nullptr)
		{
			return false;
		}
		if (Owner == PC || Owner == PS || (Pawn != nullptr && Owner == Pawn))
		{
			return true;
		}
		for (const UObject* Object : ReplayObjects)
		{
			if (Object == Owner)
			{
				return true;
			}
		}
		return false;
	}
}

void UCadenceInputSubsystem::FireResimInputForPlayer(const FCadenceReplayPlayer& ReplayPlayer, uint64 LocalFrame, TConstArrayView<UObject*> ReplayObjects)
{
	check(IsInGameThread());

	const APlayerState* PS = ReplayPlayer.Player.Get();
	if (CVarCadenceInputEnable.GetValueOnGameThread() == 0 || GetWorld() == nullptr || !IsInputSourcePlayer(PS))
	{
		/** Unregistered or a bot: nothing is keyed under its id to replay. */
		return;
	}
	const int32 SourcePlayerId = PS->GetPlayerId();
	const bool bLog = CVarCadenceDebugLogResimInput.GetValueOnGameThread() != 0;

	/** Resolved at head time; a pawn the player no longer possesses is not re-fired. */
	APawn* RewoundPawn = ReplayPlayer.RewoundPawn.Get();
	if (RewoundPawn != nullptr && RewoundPawn != PS->GetPawn())
	{
		RewoundPawn = nullptr;
	}

	/** REMOTE: re-fire from the ring into the same sinks the forward sim-proxy apply uses, with its policy; never recorded as applied. */
	if (ReplayPlayer.Mode == ECadenceReplayInput::RemoteSinks)
	{
		FCadenceInputSinks Sinks;
		GatherInputSinks(*PS, ECadenceInputPass::Observer, /*bIncludePawn*/ RewoundPawn != nullptr, Sinks);
		if (bLog)
		{
			UE_CADENCE_LOG(Log, "[resim] replay pid=%d role=simproxy lf=%llu sinks=%d pawn=%ls",
				SourcePlayerId, (unsigned long long)LocalFrame, Sinks.Num(), RewoundPawn ? TEXT("yes") : TEXT("no"));
		}

		TArray<const UInputAction*> BoundActions;
		for (const TWeakObjectPtr<UEnhancedInputComponent>& Sink : Sinks)
		{
			ApplyRemoteInputToComponent(SourcePlayerId, LocalFrame, Sink, BoundActions, TEXT("[resim] role=simproxy"), bLog, /*bRecordApplied*/ false);
		}

		if (const APlayerState* LivePS = ReplayPlayer.Player.Get())
		{
			FireRemoteInputToListeners(*LivePS, SourcePlayerId, LocalFrame, /*bRecordApplied*/ false, TEXT("[resim] role=simproxy"), bLog);
		}
		return;
	}

	/** LOCAL: replay from the recorder (reproduces the frame exactly); the ring is for wire input only. */
	const APlayerController* PC = PS->GetPlayerController();
	UCadencePlayerInput* Recorder = (PC != nullptr && PC->IsLocalController()) ? Cast<UCadencePlayerInput>(PC->PlayerInput) : nullptr;
	if (Recorder == nullptr)
	{
		/** Without UCadencePlayerInput a recorder outside Cadence may hold the frame; else nothing was recorded and nothing replays. */
		if (PC != nullptr && PC->IsLocalController() && OnReplayLocalInput.IsBound())
		{
			OnReplayLocalInput.Broadcast(*PC, LocalFrame, ReplayPlayer.Mode);
		}
		return;
	}

	/** Without a rewound pawn its bindings stay out of the filter: they would move a pawn this resim did not restore. */
	const APawn* FilterPawn = (ReplayPlayer.Mode == ECadenceReplayInput::LocalFullRecord) ? RewoundPawn : nullptr;
	const bool bReplayed = Recorder->ResimulateFrame(LocalFrame, [PC, PS, FilterPawn, ReplayObjects](const FCadenceInputEventRecord& EventRecord)
		{
			return IsReplayableRecord(EventRecord, PC, PS, FilterPawn, ReplayObjects);
		});
	if (bLog)
	{
		UE_CADENCE_LOG(Log, "[resim] replay pid=%d role=%ls lf=%llu %ls",
			SourcePlayerId, (ReplayPlayer.Mode == ECadenceReplayInput::LocalFullRecord) ? TEXT("auto") : TEXT("auto-controller"),
			(unsigned long long)LocalFrame,
			bReplayed ? TEXT("(recorded)") : TEXT("(NO RECORD - older than the recorder's buffer, or never recorded)"));
	}
}

void UCadenceInputSubsystem::GatherInputReceivers(const APlayerState* PS, FCadenceInputSinks& OutReceivers)
{
	if (PS == nullptr)
	{
		return;
	}

	/** The owning machine pushes its receivers on the controller's stack, where its own input processing reaches them; a remote player has no controller here. */
	const APlayerController* PC = PS->GetPlayerController();
	TInlineComponentArray<UEnhancedInputComponent*> StateComponents(PS);
	for (UEnhancedInputComponent* Component : StateComponents)
	{
		if (PC == nullptr || !PC->IsInputComponentInStack(Component))
		{
			OutReceivers.Add(Component);
		}
	}
}

bool UCadenceInputSubsystem::SchedulesForwardedInput()
{
	return CVarCadenceInputScheduleForwardedInput.GetValueOnGameThread() != 0;
}

bool UCadenceInputSubsystem::ScheduleRemoteInput(const APlayerState& Source, const UInputAction& InputAction, const FVerseReplicatedInputEntry& Input)
{
	check(IsInGameThread());
	const UWorld* World = GetWorld();
	if (!SchedulesForwardedInput() || !IsInputEnabled() || Input.ServerFrame == INDEX_NONE || !IsInputSourcePlayer(&Source) || UCadenceSubsystem::GetActiveFor(World) == nullptr)
	{
		return false;
	}

	/** The server forwards what a client sent without checking the event, and every forward carries exactly one, so anything else is not scheduled: as a mask it would fire several events and queue a resim on every frame. */
	const uint8 TriggerEventBits = static_cast<uint8>(Input.TriggerEvent);
	if (TriggerEventBits == 0 || !FMath::IsPowerOfTwo(TriggerEventBits) || Input.TriggerEvent > ETriggerEvent::Completed)
	{
		return false;
	}

	const int32 SourcePlayerId = Source.GetPlayerId();
	const uint64 ServerFrame = static_cast<uint64>(Input.ServerFrame);
	const EVerseForwardedInputFlags Flags = static_cast<EVerseForwardedInputFlags>(Input.ForwardFlags);
	FActionRing* Ring = FindOrAddRing(SourcePlayerId, &InputAction);
	if (Ring == nullptr)
	{
		return false;
	}

	/** A release that the server made up only ends the held input. The server's Verse raised nothing for it, so a proxy raises nothing either. */
	FCadenceInputEntry Arrived = MakeIdleEntry(&InputAction);
	if (!EnumHasAnyFlags(Flags, EVerseForwardedInputFlags::SilentRelease))
	{
		Arrived.Value = FInputActionValue(InputAction.ValueType, Input.InputValue);
		Arrived.TriggerEventMask = Input.TriggerEvent;
		Arrived.ElapsedProcessedTime = Input.ElapsedTime;
		Arrived.ElapsedTriggeredTime = Input.ElapsedTime;
	}

	/** The server forwards each event of a frame on its own, so fold them into the frame's entry as a same-tick tap does. A repeat folds into itself. */
	FCadenceInputEntry Entry = Arrived;
	ETriggerEvent AlreadyArrived = ETriggerEvent::None;
	if (const FCadenceInputEntry* Existing = ReadEntry(SourcePlayerId, ServerFrame, &InputAction))
	{
		AlreadyArrived = Existing->TriggerEventMask;
		Entry = *Existing;
		MergeInputEntry(Entry, Arrived);
	}

	/** Read the prediction before the check, because the check forgets it on a mispredict. */
	const FCadenceInputEntry* Predicted = FindAppliedEntry(SourcePlayerId, ServerFrame, &InputAction);
	const ETriggerEvent Fired = Predicted ? Predicted->TriggerEventMask : ETriggerEvent::None;

	/** ResolveInputForFrame fires nothing for the end of a level that staleness already ended, so that end is not a mispredict and is not carried. */
	FCadenceInputEntry Checked = Entry;
	if (IsSwallowedEnd(SourcePlayerId, ServerFrame, Entry.TriggerEventMask, &InputAction))
	{
		Checked.TriggerEventMask &= ~EndEvents;
	}
	CheckRemoteInputMispredict(SourcePlayerId, ServerFrame, &InputAction, Checked);
	IngestEntry(SourcePlayerId, ServerFrame, &InputAction, Entry);

	/** The forward pass is usually past this frame already. Carry what it did not fire there, and raise it once with the next forward frame, as VerseInput raises a forward when it arrives.
	 *  A resim queued from this frame or an earlier one replays the whole entry instead, with the events already carried, so drop the carry. */
	ETriggerEvent Missed = Checked.TriggerEventMask & Arrived.TriggerEventMask & ~(AlreadyArrived | Fired);
	const uint64 CurrentFrame = ToRingFrame(SourcePlayerId, UCadenceSubsystem::GetCadenceFrameNumber(World));

	/** A later frame already ended this activation: carrying its Started or level now would begin it again after its end. */
	for (uint64 Frame = ServerFrame + 1; Frame <= CurrentFrame && Frame - ServerFrame < CadenceInputRingCapacity && EnumHasAnyFlags(Missed, ETriggerEvent::Started | LevelEvents); ++Frame)
	{
		const FCadenceInputEntry* Later = ReadEntry(SourcePlayerId, Frame, &InputAction);
		if (Later != nullptr && EnumHasAnyFlags(Later->TriggerEventMask, EndEvents))
		{
			Missed &= ~(ETriggerEvent::Started | LevelEvents);
		}
	}

	if (ServerFrame >= Ring->ReplayedFromFrame)
	{
		Ring->PendingLateInput.Reset();
	}
	else if (Missed != ETriggerEvent::None && ServerFrame <= CurrentFrame)
	{
		FCadenceInputEntry Late = Arrived;
		Late.TriggerEventMask = Missed;
		if (Ring->PendingLateInput.IsSet())
		{
			MergeInputEntry(Ring->PendingLateInput.GetValue(), Late);
		}
		else
		{
			Ring->PendingLateInput = Late;
		}
	}

	/** A level that the owner does not stream, such as the Triggered of a Pressed trigger, happens once. An idle next frame stops the hold until the server forwards more. */
	if (EnumHasAnyFlags(Arrived.TriggerEventMask, LevelEvents) && !EnumHasAnyFlags(Flags, EVerseForwardedInputFlags::Streaming) && ReadEntry(SourcePlayerId, ServerFrame + 1, &InputAction) == nullptr)
	{
		IngestEntry(SourcePlayerId, ServerFrame + 1, &InputAction, MakeIdleEntry(&InputAction));
	}
	return true;
}

void UCadenceInputSubsystem::OnClientReceivedInput(int32 SourcePlayerId, uint64 ServerFrame, const UInputAction* Action, const FCadenceInputEntry& Entry)
{
	check(IsInGameThread());
	if (Action == nullptr || !UE::Cadence::IsAssignedPlayerId(SourcePlayerId) || GetWorld() == nullptr)
	{
		return;
	}

	/** Every local player, not the first: split-screen player 2's echo must not land as remote input in its local-frame ring. */
	if (APlayerController* LocalPC = FindLocalController(SourcePlayerId))
	{
		ReconcileOwnerEcho(LocalPC, SourcePlayerId, ServerFrame, Action, Entry);
		return;
	}

	/** Other player: land at SERVER frame (not converted to local); offset changes between send and echo. Conversion on READ in ToRingFrame. */
	CheckRemoteInputMispredict(SourcePlayerId, ServerFrame, Action, Entry);
	IngestEntry(SourcePlayerId, ServerFrame, Action, Entry);
}

void UCadenceInputSubsystem::OnClientReceivedHeartbeat(int32 SourcePlayerId, uint64 NewestProcessedServerFrame)
{
	check(IsInGameThread());
	/** With cadence.Input.ScheduleForwardedInput the forward sends only changes, so a frame without an entry holds the previous level and does not go idle. */
	if (!UE::Cadence::IsAssignedPlayerId(SourcePlayerId) || IsLocalSourcePlayerId(SourcePlayerId) || SchedulesForwardedInput())
	{
		return;
	}

	/** Always the latest: a lower value only holds more conservatively, and a restarted server timeline must not leave a stale frame declaring everything idle. */
	FSourceBuffer& SourceBuffer = SourceBuffers.FindOrAdd(SourcePlayerId);
	const uint64 Previous = SourceBuffer.NewestProcessedServerFrame;
	SourceBuffer.NewestProcessedServerFrame = NewestProcessedServerFrame;
	if (Previous == TNumericLimits<uint64>::Max() || NewestProcessedServerFrame <= Previous)
	{
		return;
	}

	/** The newly covered frames without an entry were idle; the forward apply may have predicted a held press there. Bounded to the ring's half, the most a jump can matter. */
	const uint64 MaxCheckedFrames = static_cast<uint64>(CadenceInputRingCapacity / 2);
	const uint64 FirstFrame = FMath::Max(Previous + 1, (NewestProcessedServerFrame >= MaxCheckedFrames) ? (NewestProcessedServerFrame - MaxCheckedFrames + 1) : 0);

	TArray<const UInputAction*> Actions;
	GatherSourceActions(SourcePlayerId, Actions);
	for (const UInputAction* Action : Actions)
	{
		const FCadenceInputEntry Idle = MakeIdleEntry(Action);
		for (uint64 Frame = FirstFrame; Frame <= NewestProcessedServerFrame; ++Frame)
		{
			if (ReadEntry(SourcePlayerId, Frame, Action) == nullptr)
			{
				CheckRemoteInputMispredict(SourcePlayerId, Frame, Action, Idle);
			}
		}
	}
}

void UCadenceInputSubsystem::ReconcileOwnerEcho(APlayerController* LocalPC, int32 SourcePlayerId, uint64 ServerFrame, const UInputAction* Action, const FCadenceInputEntry& Entry)
{
	if (CVarCadenceInputReconcileAutonomous.GetValueOnGameThread() == 0)
	{
		return;
	}

	UWorld* World = GetWorld();
	const bool bLog = CVarCadenceDebugLogReconcile.GetValueOnGameThread() != 0;

	/** An action Cadence does not send for this player (Verse input rides its own RPC) has no prediction here to reconcile; its echo is for the observers. */
	if (!SendsActionFor(LocalPC, Action))
	{
		return;
	}

	/** Refuse until the frame maps; treating an unset offset as 0 would corrupt the ring. */
	uint64 GuessLocalFrame = 0;
	if (!MapServerToLocalFrame(ServerFrame, GuessLocalFrame))
	{
		if (bLog)
		{
			UE_CADENCE_LOG(Log, "[reconcile] %ls sf=%llu skipped: no local frame maps to it yet", *GetNameSafe(Action), ServerFrame);
		}
		return;
	}

	/** The stamp each frame was first sent with decides which local frame an echo belongs to; the mapping is only the first guess, and is wrong after a snap. */
	const TOptional<uint64> StampedLocalFrame = FindLocalFrameForWireStamp(ServerFrame, GuessLocalFrame);
	if (!StampedLocalFrame.IsSet())
	{
		++DiagReconcileOutOfWindow;
		if (bLog)
		{
			UE_CADENCE_LOG(Log, "[reconcile] %ls sf=%llu skipped: no frame this client sent carries that stamp", *GetNameSafe(Action), ServerFrame);
		}
		return;
	}
	const uint64 LocalFrame = StampedLocalFrame.GetValue();

	/** Derived frame as ring key is defensible here (local ring is local-frame keyed), but guarded: offset may move between send and echo. */
	uint64 NewestLocalFrame = 0;
	if (ReadNewestEntry(SourcePlayerId, Action, NewestLocalFrame) == nullptr || LocalFrame > NewestLocalFrame
		|| (NewestLocalFrame - LocalFrame) >= static_cast<uint64>(CadenceInputRingCapacity))
	{
		++DiagReconcileOutOfWindow;
		if (bLog)
		{
			UE_CADENCE_LOG(Warning, "[reconcile] %ls sf=%llu -> lf=%llu has no local capture to compare (newest lf=%llu). Skipped rather than applied at an unsimulated frame.",
				*GetNameSafe(Action), ServerFrame, LocalFrame, NewestLocalFrame);
		}
		return;
	}

	/** A frame inside the captured window with no entry predated the action's first capture: it was idle. */
	const FCadenceInputEntry* PredictedPtr = ReadEntry(SourcePlayerId, LocalFrame, Action);
	FCadenceInputEntry Predicted = PredictedPtr ? *PredictedPtr : MakeIdleEntry(Action);

	/** The frames sharing the echoed stamp went out as one merged entry, so the echo compares against the same merge. */
	if (MapLocalToServerFrameHook.IsBound())
	{
		for (uint64 Frame = LocalFrame + 1; Frame <= NewestLocalFrame; ++Frame)
		{
			uint64 Stamp = 0;
			if (!GetOrAssignWireStamp(Frame, 0, Stamp) || Stamp != ServerFrame)
			{
				break;
			}
			if (const FCadenceInputEntry* Later = ReadEntry(SourcePlayerId, Frame, Action))
			{
				MergeInputEntry(Predicted, *Later);
			}
		}
	}

	/** Edges may legitimately land on another frame (a late edge is carried), so only the level decides. */
	if (IsSameInputLevel(Predicted, Entry))
	{
		return;
	}

	/** Adopted into the local ring so the redundant echoes of this frame compare equal; local edges kept, the server's level taken. */
	FCadenceInputEntry Adopted = Entry;
	Adopted.TriggerEventMask = (Predicted.TriggerEventMask & EdgeEvents) | (Entry.TriggerEventMask & LevelEvents);
	IngestEntry(SourcePlayerId, LocalFrame, Action, Adopted);

	/** The autonomous resim replays the recorder, so the correction has to be in the record to reach prediction. */
	UCadencePlayerInput* Recorder = Cast<UCadencePlayerInput>(LocalPC->PlayerInput);
	const bool bPatched = Recorder != nullptr && Recorder->PatchRecordedFrame(LocalFrame, Action, Entry.Value, Entry.TriggerEventMask);

	int32 NumQueued = 0;
	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World);
	if (bPatched && StateCache != nullptr && LocalPC->PlayerState != nullptr)
	{
		/** Slot F is the state frame F starts from, before its input was applied, so the replay of F re-fires the patched input. */
		NumQueued = StateCache->QueueResimForDriver(LocalPC->PlayerState, LocalFrame);
	}

	if (bLog)
	{
		UE_CADENCE_LOG(Log, "[reconcile] %ls lf=%llu sf=%llu local=(%ls|%ls) server=(%ls|%ls) %ls -> %d object(s) queued",
			*GetNameSafe(Action), LocalFrame, ServerFrame,
			*Predicted.Value.ToString(), *UE::Input::LexToString(Predicted.TriggerEventMask),
			*Entry.Value.ToString(), *UE::Input::LexToString(Entry.TriggerEventMask),
			bPatched ? TEXT("PATCHED") : TEXT("ADOPTED (no recorded frame to patch)"), NumQueued);
	}
}

void UCadenceInputSubsystem::CheckRemoteInputMispredict(int32 SourcePlayerId, uint64 ServerFrame, const UInputAction* Action, const FCadenceInputEntry& Entry)
{
	/** The entry is about to be ingested into this ring anyway, so finding-or-adding it here allocates nothing extra. */
	FActionRing* Ring = FindOrAddRing(SourcePlayerId, Action);
	if (Ring == nullptr || Ring->AppliedSlots.Num() == 0)
	{
		return;
	}

	/** Only a frame the forward pass already predicted can have been mispredicted; the redundant window re-sends matching frames every packet. */
	const FFrameEntry& Applied = Ring->AppliedSlots[ServerFrame % Ring->AppliedSlots.Num()];
	if (Applied.Frame != ServerFrame)
	{
		return;
	}
	const FCadenceInputEntry Predicted = Applied.Entry;

	/** Level only, with tolerance: a held Triggered against a real Started|Triggered is the same prediction. */
	const bool bSameLevel = IsSameInputLevel(Predicted, Entry);

	/** A release or cancel the forward pass never fired is a mispredict even at the same level: a same-step tap folds it into the level, and edge handlers only ever see it in a replay. */
	const ETriggerEvent EndEdges = ETriggerEvent::Completed | ETriggerEvent::Canceled;
	const bool bUnfiredEndEdge = EnumHasAnyFlags(Entry.TriggerEventMask & ~Predicted.TriggerEventMask, EndEdges);
	if (bSameLevel && !bUnfiredEndEdge)
	{
		return;
	}

	/** Forget this frame and every later prediction: the resim re-derives them from the ring, and their real entries must not queue it again. */
	for (FFrameEntry& Slot : Ring->AppliedSlots)
	{
		if (Slot.Frame != TNumericLimits<uint64>::Max() && Slot.Frame >= ServerFrame)
		{
			Slot.Frame = TNumericLimits<uint64>::Max();
		}
	}

	UWorld* World = GetWorld();
	uint64 LocalFrame = 0;
	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World);
	const AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
	if (!MapServerToLocalFrame(ServerFrame, LocalFrame) || StateCache == nullptr || GameState == nullptr)
	{
		return;
	}

	const TObjectPtr<APlayerState>* Source = GameState->PlayerArray.FindByPredicate([SourcePlayerId](const TObjectPtr<APlayerState>& PS)
		{
			return IsInputSourcePlayer(PS) && PS->GetPlayerId() == SourcePlayerId;
		});
	if (Source == nullptr)
	{
		return;
	}

	/** Slot F is the state frame F starts from, before its input was applied, so the replay of F applies the real input. */
	const int32 NumQueued = StateCache->QueueResimForDriver(Source->Get(), LocalFrame);
	if (NumQueued > 0)
	{
		Ring->ReplayedFromFrame = FMath::Min(Ring->ReplayedFromFrame, ServerFrame);
	}
	if (CVarCadenceDebugLogResimInput.GetValueOnGameThread() != 0)
	{
		UE_CADENCE_LOG(Log, "[resim] input MISPREDICT %ls pid=%d sf=%llu lf=%llu predicted=(%ls|%ls) real=(%ls|%ls) -> %d object(s) queued",
			*GetNameSafe(Action), SourcePlayerId, (unsigned long long)ServerFrame, (unsigned long long)LocalFrame,
			*Predicted.Value.ToString(), *UE::Input::LexToString(Predicted.TriggerEventMask),
			*Entry.Value.ToString(), *UE::Input::LexToString(Entry.TriggerEventMask), NumQueued);
	}
}

bool UCadenceInputSubsystem::ValidateServerInput(int32 SourcePlayerId, const UInputAction* Action, uint64 Frame, FCadenceInputEntry& InOutEntry) const
{
	if (ValidateServerInputHook.IsBound() && !ValidateServerInputHook.Execute(SourcePlayerId, Action, Frame, InOutEntry))
	{
		return false;
	}

	/** ForceInputCorrection (dev override) halves values for reconcile path testing. */
	if (CVarCadenceDebugForceInputCorrection.GetValueOnGameThread() != 0 && IsEntryActive(InOutEntry))
	{
		const FVector Halved = InOutEntry.Value.Get<FVector>() * 0.5f;
		InOutEntry.Value = FInputActionValue(InOutEntry.Value.GetValueType(), Halved);
	}
	return true;
}

UCadenceInputSubsystem::FApplyTarget UCadenceInputSubsystem::ResolveApplyTarget(int32 SourcePlayerId, APawn* Pawn)
{
	if (Pawn == nullptr)
	{
		return FApplyTarget();
	}

	/** Keyed by (player, pawn): two pawns of one id (or a stale id) must never share, and so thrash, one context. Copied by value; cannot hold a reference across FireBuffered. */
	for (FCadenceApplyContext& Context : ApplyContexts)
	{
		if (Context.SourcePlayerId == SourcePlayerId && Context.BoundPawn.Get() == Pawn)
		{
			/** Component was GC'd or destroyed; rebuild it. */
			if (!IsValid(Context.InputComponent))
			{
				RebuildApplyContext(Context, Pawn);
			}
			return FApplyTarget{ Context.InputComponent.Get() };
		}
	}

	FCadenceApplyContext& NewContext = ApplyContexts.AddDefaulted_GetRef();
	NewContext.SourcePlayerId = SourcePlayerId;
	RebuildApplyContext(NewContext, Pawn);
	return FApplyTarget{ NewContext.InputComponent.Get() };
}

void UCadenceInputSubsystem::RebuildApplyContext(FCadenceApplyContext& Context, APawn* Pawn)
{
	/** Destroy old component (outered to previous pawn) to prevent accumulating stale components across repossession cycles. */
	if (UEnhancedInputComponent* PreviousComponent = Context.InputComponent)
	{
		Context.InputComponent = nullptr;
		if (IsValid(PreviousComponent))
		{
			PreviousComponent->DestroyComponent();
		}
	}

	Context.BoundPawn = Pawn;

	/** System-owned EIC holding Blueprint bindings; manually dispatched from buffer, not registered or ticked. */
	UEnhancedInputComponent* InputComponent = NewObject<UEnhancedInputComponent>(Pawn);
	UInputDelegateBinding::BindInputDelegatesWithSubojects(Pawn, InputComponent);
	Context.InputComponent = InputComponent;

}

void UCadenceInputSubsystem::GatherBoundActions(const UEnhancedInputComponent* Component, TArray<const UInputAction*>& OutActions)
{
	OutActions.Reset();
	if (Component == nullptr)
	{
		return;
	}

	for (const TUniquePtr<FEnhancedInputActionEventBinding>& Binding : Component->GetActionEventBindings())
	{
		if (!Binding)
		{
			continue;
		}
		if (const UInputAction* Action = Binding->GetAction())
		{
			OutActions.AddUnique(Action);
		}
	}
}

void UCadenceInputSubsystem::CaptureAndSendLocalInput(uint64 CadenceFrame)
{
	check(IsInGameThread());

	if (CVarCadenceInputEnable.GetValueOnGameThread() == 0)
	{
		return;
	}

	UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return;
	}

	/** Every LOCAL controller, not just first; split-screen players each have their own input/PlayerId/ring. */
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC != nullptr && PC->IsLocalController())
		{
			CaptureAndSendForController(PC, CadenceFrame);
		}
	}
}

bool UCadenceInputSubsystem::IsInputEnabled()
{
	return CVarCadenceInputEnable.GetValueOnGameThread() != 0;
}

bool UCadenceInputSubsystem::SendsInputFor(const APlayerController* PC) const
{
	int32 TickOffset = 0;
	return ResolveInputSendChannel(PC, TickOffset) != nullptr;
}

bool UCadenceInputSubsystem::SendsActionFor(const APlayerController* PC, const UInputAction* Action) const
{
	int32 TickOffset = 0;
	ACadenceClientManager* Manager = ResolveInputSendChannel(PC, TickOffset);
	if (Manager == nullptr || Action == nullptr)
	{
		return false;
	}
	if (CVarCadenceInputFilterBySubscription.GetValueOnGameThread() == 0)
	{
		return true;
	}

	/** Before the subscription array first arrives everything is sent, as the capture does. */
	const FCadenceInputSubscriptionArray& Subscriptions = Manager->GetInputSubscriptions();
	return Subscriptions.Num() == 0 || Subscriptions.GetSubscribedEvents(Action) != ETriggerEvent::None;
}

ACadenceClientManager* UCadenceInputSubsystem::ResolveInputSendChannel(const APlayerController* PC, int32& OutTickOffset) const
{
	if (CVarCadenceInputEnable.GetValueOnGameThread() == 0 || PC == nullptr || !PC->IsLocalController())
	{
		return nullptr;
	}

	/** No recorder means nothing is captured to send. */
	if (Cast<UCadencePlayerInput>(PC->PlayerInput) == nullptr || PC->PlayerState == nullptr || !UE::Cadence::IsAssignedPlayerId(PC->PlayerState->GetPlayerId()))
	{
		return nullptr;
	}

	/** Only remote clients send; listen-server host is authoritative (fan-out picks its ring up anyway). */
	UWorld* World = PC->GetWorld();
	if (World == nullptr || World->GetNetMode() != NM_Client)
	{
		return nullptr;
	}

	const UCadenceSubsystem* Cadence = World->GetSubsystem<UCadenceSubsystem>();
	ACadenceClientManager* Manager = Cadence ? Cadence->GetLocalClientManager() : nullptr;
	if (Manager == nullptr)
	{
		return nullptr;
	}

	/** With a driver mapping the stamps come from it, once the server frame is known; without one the tick offset must be known. */
	const TOptional<int32> TickOffset = UE::Cadence::GetTickOffset(World);
	if (MapLocalToServerFrameHook.IsBound())
	{
		if (UCadenceSubsystem::GetCadenceServerFrameNumber(World) == 0)
		{
			return nullptr;
		}
		OutTickOffset = TickOffset.Get(0);
		return Manager;
	}
	if (!TickOffset.IsSet())
	{
		return nullptr;
	}

	OutTickOffset = TickOffset.GetValue();
	return Manager;
}

void UCadenceInputSubsystem::CaptureAndSendForController(APlayerController* PC, uint64 CadenceFrame)
{
	/** Recorder is CadenceInput plugin's player input class; absent if not installed. */
	UCadencePlayerInput* Recorder = Cast<UCadencePlayerInput>(PC->PlayerInput);
	if (Recorder == nullptr)
	{
		return;
	}

	/** Ring source key may not have replicated yet during warm-up. */
	const APlayerState* PS = PC->PlayerState;
	const int32 SourceId = PS ? PS->GetPlayerId() : INDEX_NONE;
	if (!UE::Cadence::IsAssignedPlayerId(SourceId))
	{
		return;
	}

	/** FrameRecord absent if recorder ran no tick (trimmed or suppressed); present with zero events if idle tick. */
	const FCadenceInputFrameRecord* FrameRecord = nullptr;
	for (const FCadenceInputFrameRecord& Candidate : Recorder->GetRecordedFrames())
	{
		if (Candidate.CadenceFrame == CadenceFrame)
		{
			FrameRecord = &Candidate;
			break;
		}
	}

	/** One entry per action: mask is OR of all events (preserves same-frame tap); server replays what client saw. */
	TMap<const UInputAction*, FCadenceInputEntry> Captured;
	if (FrameRecord != nullptr)
	{
		for (const FCadenceInputEventRecord& Event : FrameRecord->Events)
		{
			const UInputAction* Action = Event.Action;
			if (Action == nullptr)
			{
				continue;
			}

			/** A same-tick tap reports Completed last with the released value; the value the press delivered is the Started/Triggered one. */
			FCadenceInputEntry& Entry = Captured.FindOrAdd(Action);
			const bool bHasPressValue = EnumHasAnyFlags(Entry.TriggerEventMask, ETriggerEvent::Started | ETriggerEvent::Triggered);
			const bool bIsPressEvent = Event.TriggerEvent == ETriggerEvent::Started || Event.TriggerEvent == ETriggerEvent::Triggered;
			Entry.TriggerEventMask |= Event.TriggerEvent;
			if (bIsPressEvent || !bHasPressValue)
			{
				Entry.Value = Event.ActionInstance.GetValue();
				Entry.ElapsedProcessedTime = Event.ActionInstance.GetElapsedTime();
				Entry.ElapsedTriggeredTime = Event.ActionInstance.GetTriggeredTime();
			}
		}
	}

	/** Explicit idle entries for all known actions: released key would otherwise hold forward indefinitely. */
	TArray<const UInputAction*> KnownActions;
	GatherSourceActions(SourceId, KnownActions);
	for (const UInputAction* Action : KnownActions)
	{
		if (!Captured.Contains(Action))
		{
			Captured.Add(Action, FCadenceInputEntry());
		}
	}

	if (Captured.IsEmpty())
	{
		return;
	}

	/** Local ring is LOCAL-frame keyed; nothing derived from tick offset ever persisted. */
	for (const TPair<const UInputAction*, FCadenceInputEntry>& Pair : Captured)
	{
		IngestEntry(SourceId, CadenceFrame, Pair.Key, Pair.Value);
	}

	int32 TickOffset = 0;
	ACadenceClientManager* Manager = ResolveInputSendChannel(PC, TickOffset);
	if (Manager == nullptr)
	{
		return;
	}

	const bool bLog = CVarCadenceDebugLogInput.GetValueOnGameThread() != 0;
	const int32 ReplWindow = GetCadenceReplicationWindow();
	const uint64 WindowSpan = static_cast<uint64>(ReplWindow) - 1;
	uint64 FirstFrame = (CadenceFrame > WindowSpan) ? (CadenceFrame - WindowSpan) : 0;

	/** With a driver mapping several frames share a step, so the window counts stamps, not frames, bounded so a stream with no stamps yet stays short. */
	if (MapLocalToServerFrameHook.IsBound())
	{
		int32 StampsCovered = 0;
		TOptional<uint64> LastStamp;
		FirstFrame = CadenceFrame;
		for (uint64 Frame = CadenceFrame; ; --Frame)
		{
			uint64 Stamp = 0;
			if (GetOrAssignWireStamp(Frame, TickOffset, Stamp) && (!LastStamp.IsSet() || LastStamp.GetValue() != Stamp))
			{
				if (++StampsCovered > ReplWindow)
				{
					break;
				}
				LastStamp = Stamp;
			}
			FirstFrame = Frame;
			if (Frame == 0 || (CadenceFrame - Frame) >= static_cast<uint64>(ReplWindow) * 16)
			{
				break;
			}
		}
	}

	/** Read window from ring (not side buffer); each frame keeps the stamp it was first sent with. */
	const bool bFilter = CVarCadenceInputFilterBySubscription.GetValueOnGameThread() != 0;
	const FCadenceInputSubscriptionArray& Subscriptions = Manager->GetInputSubscriptions();
	FCadenceNetInputBatch Batch;
	for (const TPair<const UInputAction*, FCadenceInputEntry>& Pair : Captured)
	{
		const UInputAction* Action = Pair.Key;
		/** Before the subscription array first arrives the client cannot tell what the server applies, so it sends everything by object reference rather than dropping a joining player's first frames. */
		const bool bSubscribed = !bFilter || Subscriptions.Num() == 0 || Subscriptions.GetSubscribedEvents(Action) != ETriggerEvent::None;

		FCadenceNetInputActionWindow& Window = Batch.Windows.AddDefaulted_GetRef();
		Window.Action = Action;
		bool bWindowActive = false;

		/** Frames sharing a stamp are one wire entry, since the wire carries one entry per server frame and the server applies a step once. */
		TOptional<uint64> MergedStamp;
		FCadenceInputEntry Merged;
		auto FlushMerged = [&Window, &Merged, &MergedStamp, &bWindowActive, Action]()
		{
			if (MergedStamp.IsSet())
			{
				Window.Entries.Add(MakeNetEntry(MergedStamp.GetValue(), Merged, *Action));
				bWindowActive |= IsEntryActive(Merged);
				MergedStamp.Reset();
			}
		};
		for (uint64 Frame = FirstFrame; Frame <= CadenceFrame; ++Frame)
		{
			const FCadenceInputEntry* Historic = ReadEntry(SourceId, ToRingFrame(SourceId, Frame), Action);
			uint64 Stamp = 0;
			if (Historic == nullptr || !GetOrAssignWireStamp(Frame, TickOffset, Stamp))
			{
				continue;
			}

			if (MergedStamp.IsSet() && MergedStamp.GetValue() == Stamp)
			{
				MergeInputEntry(Merged, *Historic);
				continue;
			}
			FlushMerged();
			MergedStamp = Stamp;
			Merged = *Historic;
		}
		FlushMerged();

		/** GATED ON ACTIVITY: send only if active; idle frames send nothing to save bandwidth. */
		if (!bWindowActive || Window.Entries.IsEmpty() || !bSubscribed)
		{
			if (bWindowActive && !bSubscribed)
			{
				++NetStats.WindowsFilteredUnsubscribed;
				if (!LoggedUnsubscribedActions.Contains(Action))
				{
					LoggedUnsubscribedActions.Add(Action);
					UE_CADENCE_LOG(Log, "[client] %ls is not subscribed by the server, so its input is not sent (cadence.Input.FilterBySubscription). "
						"A server consumer that binds no input sink must call UCadenceInputSubsystem::AddServerInputSubscription.", *GetNameSafe(Action));
				}
			}
			Batch.Windows.Pop(EAllowShrinking::No);
			continue;
		}

		if (bLog)
		{
			uint64 HeadStamp = 0;
			GetOrAssignWireStamp(CadenceFrame, TickOffset, HeadStamp);
			UE_CADENCE_LOG(Log, "[client] send %ls pid=%d lf=%llu sf=%llu x%d = (%ls | %ls)",
				*GetNameSafe(Action), SourceId, (unsigned long long)CadenceFrame,
				(unsigned long long)HeadStamp, Window.Entries.Num(),
				*Pair.Value.Value.ToString(),
				/** Event is a MASK; LexToString renders "Started|Triggered", not a raw number. */
				*UE::Input::LexToString(Pair.Value.TriggerEventMask));
		}
	}

	/** A tick-offset snap can give a re-sent frame a stamp at or below its neighbour's; the wire format needs rising frames. */
	Batch.TrimToWireLimits();
	if (Batch.Windows.IsEmpty() || !ensure(Batch.IsWithinWireLimits()))
	{
		return;
	}

	/** Network-side drop forcing: simulate unreliable packet loss to test redundancy window. */
	const int32 DropPercent = FMath::Clamp(CVarCadenceDebugDropInputPercent.GetValueOnGameThread(), 0, 100);
	if (DropPercent > 0 && FMath::RandRange(1, 100) <= DropPercent)
	{
		return;
	}

	Manager->FillSubscriptionIds(Batch);
	++NetStats.BatchesSent;
	NetStats.WindowsSent += Batch.Windows.Num();
	NetStats.EntriesSent += Batch.NumEntries();
	for (const FCadenceNetInputActionWindow& Window : Batch.Windows)
	{
		NetStats.WindowsSentById += Window.SubscriptionId != INDEX_NONE ? 1 : 0;
	}
	NetStats.PayloadBytesSent += MeasurePayloadBytes(Batch);

	/** SourceId identifies which local player this is; one manager fronts whole connection. */
	Manager->ServerReceiveCadenceInput(SourceId, Batch);
}

bool UCadenceInputSubsystem::GetOrAssignWireStamp(uint64 LocalFrame, int32 TickOffset, uint64& OutStamp)
{
	if (WireStamps.IsEmpty())
	{
		WireStamps.SetNum(CadenceInputRingCapacity);
	}

	FWireStamp& Slot = WireStamps[LocalFrame % static_cast<uint64>(WireStamps.Num())];
	if (Slot.LocalFrame != LocalFrame)
	{
		uint64 Mapped = 0;
		if (MapLocalToServerFrameHook.IsBound())
		{
			/** A frame the driver cannot stamp yet is left unassigned, so a later send can still stamp it. */
			if (!MapLocalToServerFrameHook.Execute(LocalFrame, Mapped))
			{
				return false;
			}
		}
		else
		{
			Mapped = CadenceToServerFrame(LocalFrame, TickOffset);
		}
		Slot.LocalFrame = LocalFrame;
		Slot.ServerFrame = Mapped;
	}
	OutStamp = Slot.ServerFrame;
	return true;
}

TOptional<uint64> UCadenceInputSubsystem::FindLocalFrameForWireStamp(uint64 ServerFrame, uint64 GuessLocalFrame) const
{
	if (WireStamps.IsEmpty())
	{
		return TOptional<uint64>();
	}

	const FWireStamp& Guess = WireStamps[GuessLocalFrame % static_cast<uint64>(WireStamps.Num())];
	if (Guess.LocalFrame == GuessLocalFrame && Guess.ServerFrame == ServerFrame)
	{
		return GuessLocalFrame;
	}

	/** Only after a tick-offset snap: the in-flight frames were stamped with the old offset. */
	for (const FWireStamp& Stamp : WireStamps)
	{
		if (Stamp.LocalFrame != TNumericLimits<uint64>::Max() && Stamp.ServerFrame == ServerFrame)
		{
			return Stamp.LocalFrame;
		}
	}
	return TOptional<uint64>();
}

void UCadenceInputSubsystem::GatherSourceActions(int32 SourcePlayerId, TArray<const UInputAction*>& OutActions) const
{
	OutActions.Reset();

	const FSourceBuffer* SourceBuffer = SourceBuffers.Find(SourcePlayerId);
	if (SourceBuffer == nullptr)
	{
		return;
	}

	for (const TPair<TObjectKey<const UInputAction>, FActionRing>& Pair : SourceBuffer->Actions)
	{
		/** ResolveObjectPtr handles destroyed actions (stale keys); raw cast would log null name. */
		if (const UInputAction* Action = Pair.Key.ResolveObjectPtr())
		{
			OutActions.Add(Action);
		}
	}
}

FCadenceInputActionInstance& UCadenceInputSubsystem::GetDispatchInstance(const UInputAction* Action)
{
	TUniquePtr<FCadenceInputActionInstance>& Instance = DispatchInstances.FindOrAdd(Action);
	if (!Instance.IsValid())
	{
		Instance = MakeUnique<FCadenceInputActionInstance>(Action);
	}
	return *Instance;
}

int32 UCadenceInputSubsystem::FireBuffered(UEnhancedInputComponent* EIC, const UInputAction* Action, const FCadenceInputEntry& Entry)
{
	/** Idle: no event, nothing to fire. */
	if (EIC == nullptr || Action == nullptr || Entry.TriggerEventMask == ETriggerEvent::None)
	{
		return 0;
	}

	/** Snapshot (cloned, as stock EI does) before any executes: a handler can bind on this component, reallocating the array, or destroy it. */
	TArray<TPair<ETriggerEvent, TUniquePtr<FEnhancedInputActionEventBinding>>, TInlineAllocator<4>> Bindings;
	for (const ETriggerEvent Event : FiringOrder)
	{
		if (!EnumHasAnyFlags(Entry.TriggerEventMask, Event))
		{
			continue;
		}
		for (const TUniquePtr<FEnhancedInputActionEventBinding>& Binding : EIC->GetActionEventBindings())
		{
			if (Binding && Binding->GetAction() == Action && Binding->GetTriggerEvent() == Event)
			{
				Bindings.Emplace(Event, Binding->Clone());
			}
		}
	}
	if (Bindings.IsEmpty())
	{
		return 0;
	}

	/** The instance is reused, so every field a binding reads is set again. */
	FCadenceInputActionInstance& Instance = GetDispatchInstance(Action);
	Instance.SetValue(Entry.Value);
	Instance.SetElapsedTimes(Entry.ElapsedProcessedTime, Entry.ElapsedTriggeredTime);
	Instance.SetLastTriggeredWorldTime(0.0f);

	for (const TPair<ETriggerEvent, TUniquePtr<FEnhancedInputActionEventBinding>>& Binding : Bindings)
	{
		/** Reassigned per binding: handler must observe correct TriggerEvent (Started, not collapsed Triggered), and a nested dispatch may have reused the instance. */
		Instance.SetTriggerEvent(Binding.Key);
		Binding.Value->Execute(Instance);
	}
	return Bindings.Num();
}
