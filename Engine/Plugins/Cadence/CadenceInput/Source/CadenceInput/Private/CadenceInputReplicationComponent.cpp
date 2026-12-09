// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CadenceInputReplicationComponent.h"

#include "Algo/BinarySearch.h"
#include "CadenceInputLog.h"
#include "CadenceMemoryTracker.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"
#include "InputAction.h"
#include "PhysicsEngine/PhysicsSettings.h"

// The engine header narrows integers, which this module's UnsafeTypeCastWarningLevel turns into errors.
PRAGMA_DISABLE_UNSAFE_TYPECAST_WARNINGS
#include "Physics/NetworkPhysicsComponent.h"
PRAGMA_RESTORE_UNSAFE_TYPECAST_WARNINGS

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadenceInputReplicationComponent)

namespace CadenceInputCVars
{
	bool GRaiseInputsOnServerFrame = true;
	FAutoConsoleVariableRef CVar_RaiseInputsOnServerFrame(TEXT("VerseInput.RaiseInputsOnServerFrame"), GRaiseInputsOnServerFrame,
		TEXT("If true, the client stamps each replicated input with the server frame it acted on and the server raises the input on that frame. If false, the server raises every input when it arrives."));
	float GInputResendSeconds = 0.5f;
	FAutoConsoleVariableRef CVar_InputResendSeconds(TEXT("VerseInput.InputResendSeconds"), GInputResendSeconds,
		TEXT("The client resends each input in every send until the server acknowledges it, so that lost packets do not prevent the input arriving. This is how long after an input was queued the client keeps resending it. Started, Canceled and Completed inputs are kept until acknowledged, because losing one leaves the server's view of the input stuck. A value of 0 or lower sends each other input once."));
	int32 GMaxInputsPerSend = 8;
	FAutoConsoleVariableRef CVar_MaxInputsPerSend(TEXT("VerseInput.MaxInputsPerSend"), GMaxInputsPerSend,
		TEXT("The most inputs one client send carries, so that a send fits one packet. A send larger than a packet makes Iris queue the sends behind it into one huge object that every lost fragment delays, so input reaches the server later and later on a lossy connection. Past it the client drops its oldest unacknowledged inputs, Started, Canceled and Completed last, and the server ignores the rest of a send."));
	bool GQuantizeInput = true;
	FAutoConsoleVariableRef CVar_QuantizeInput(TEXT("VerseInput.QuantizeInput"), GQuantizeInput,
		TEXT("If true, the owning client's input stack rounds the value and hold times of each action Verse binds, before its triggers and every listener read them: a value up to 1 to 1/VerseInput.QuantizeValueSteps (never to zero), a larger one to float, a hold time to 1/VerseInput.QuantizeHoldTimeSteps s. If false, they are sent as evaluated, at up to twice the size, so a fast client's forwards can be split across packets."));
	int32 GQuantizeValueSteps = 32768;
	FAutoConsoleVariableRef CVar_QuantizeValueSteps(TEXT("VerseInput.QuantizeValueSteps"), GQuantizeValueSteps,
		TEXT("The steps per unit VerseInput.QuantizeInput rounds a value up to 1 to: a power of two from 2 to 32768 (a value in between is lowered to one), so the rounded value stays on the network's grid. Fewer steps make slow movement visibly stepped."));
	int32 GQuantizeHoldTimeSteps = 4096;
	FAutoConsoleVariableRef CVar_QuantizeHoldTimeSteps(TEXT("VerseInput.QuantizeHoldTimeSteps"), GQuantizeHoldTimeSteps,
		TEXT("The steps per second VerseInput.QuantizeInput rounds a hold time to: a power of two from 2 to 4096 (a value in between is lowered to one), so the rounded time stays on the network's grid."));

	/** The power of two at or below Steps, from 2 to Max, which divides the network grid's Max steps. */
	static double GetGridSteps(int32 Steps, double Max)
	{
		const uint32 Clamped = static_cast<uint32>(FMath::Clamp(Steps, 2, static_cast<int32>(Max)));
		return static_cast<double>(1u << FMath::FloorLog2(Clamped));
	}
	int32 GMaxPendingInputs = 256;
	FAutoConsoleVariableRef CVar_MaxPendingInputs(TEXT("VerseInput.MaxPendingInputs"), GMaxPendingInputs,
		TEXT("The most inputs the server holds for a future frame per player. Past it the oldest are raised at once."));
	bool GForwardInputsToSimulatedProxies = true;
	FAutoConsoleVariableRef CVar_ForwardInputsToSimulatedProxies(TEXT("verse.input.simproxy.Forward"), GForwardInputsToSimulatedProxies,
		TEXT("If true, the server forwards the Verse inputs it raises for a player to the clients that do not control the player, which raise them for their copy of the player's player_input and keep raising the last one while nothing new arrives (see verse.input.simproxy.ReleaseSeconds). If false, Verse input exists only on the server and the owning client."));
	float GSimulatedProxyHeartbeatSeconds = 0.1f;
	FAutoConsoleVariableRef CVar_SimulatedProxyHeartbeatSeconds(TEXT("verse.input.simproxy.HeartbeatSeconds"), GSimulatedProxyHeartbeatSeconds,
		TEXT("While the owning client keeps reporting a held input, the server forwards it again this long after it last forwarded it, even when unchanged, so the other clients know the input is still held. Nothing is forwarded for an input the owner stopped reporting, so a copy that goes stale past this releases it (verse.input.simproxy.ReleaseSeconds)."));
	int32 GSimulatedProxyReleaseResends = 2;
	FAutoConsoleVariableRef CVar_SimulatedProxyReleaseResends(TEXT("verse.input.simproxy.ReleaseResends"), GSimulatedProxyReleaseResends,
		TEXT("How many times the server repeats the release of a forwarded input, one heartbeat apart, since the multicast that carries it is unreliable. A client ignores a release for an input it does not hold."));
	int32 GSimulatedProxyMaxRepeatsPerSend = 2;
	FAutoConsoleVariableRef CVar_SimulatedProxyMaxRepeatsPerSend(TEXT("verse.input.simproxy.MaxRepeatsPerSend"), GSimulatedProxyMaxRepeatsPerSend,
		TEXT("The most edge repeats (verse.input.simproxy.RepeatEdges) that one forward to the simulated proxies carries, oldest first. The rest go with the next forwards. On the server, Iris splits an unreliable multicast larger than 256 bytes, and then holds back every later multicast until all the parts arrive."));
	bool GSimulatedProxyRepeatEdges = true;
	FAutoConsoleVariableRef CVar_SimulatedProxyRepeatEdges(TEXT("verse.input.simproxy.RepeatEdges"), GSimulatedProxyRepeatEdges,
		TEXT("If true, the server also repeats each forward that is not a release and not streaming (a Started, a one-shot Triggered). It repeats it verse.input.simproxy.ReleaseResends times, one heartbeat apart, with the original SendIndex and frame. A client that schedules by frame (Cadence) recovers a lost forward. Another client ignores a repeat once a newer forward for the action has arrived. If false, only releases are repeated."));
	float GSimulatedProxyReleaseSeconds = 0.5f;
	FAutoConsoleVariableRef CVar_SimulatedProxyReleaseSeconds(TEXT("verse.input.simproxy.ReleaseSeconds"), GSimulatedProxyReleaseSeconds,
		TEXT("A held input that another client's copy keeps raising at its last value is released by that copy once nothing new has arrived for it for this long. Zero or less never releases by staleness."));
}

namespace CadenceInputReplication_Internal
{
	// Game thread only. Set while a stamped input's listeners run on the server.
	static int32 GRaisingInputServerFrame = INDEX_NONE;

	// The PlayerId of the player whose input this component carries, so that server logs can be matched to an observer's.
	static int32 GetOwnerPlayerId(const UActorComponent& Component)
	{
		const APlayerState* PlayerState = Cast<APlayerState>(Component.GetOwner());
		return PlayerState ? PlayerState->GetPlayerId() : INDEX_NONE;
	}

	// The frame about to be simulated, in the server timeline. INDEX_NONE when the feature is off, the world is paused,
	// or a client has not yet received the network physics tick offset.
	static int32 GetServerFrame(const APlayerController* Controller)
	{
		if (!CadenceInputCVars::GRaiseInputsOnServerFrame)
		{
			return INDEX_NONE;
		}

		UWorld* World = Controller ? Controller->GetWorld() : nullptr;
		if (World == nullptr)
		{
			return INDEX_NONE;
		}

		if (World->IsPaused())
		{
			return INDEX_NONE;
		}

		if (World->GetNetMode() == NM_Client && !Controller->GetNetworkPhysicsTickOffsetAssigned())
		{
			return INDEX_NONE;
		}

		return UE::NetworkPhysicsUtils::GetUpcomingServerFrame_External(World);
	}

	static int32 GetPendingInputFrame(const TPair<TObjectKey<UInputAction>, FVerseReplicatedInputEntry>& PendingInput)
	{
		return PendingInput.Value.ServerFrame;
	}

	// The server frame a client is about to simulate, from its own controller's tick offset. INDEX_NONE when unknown.
	static int32 GetLocalUpcomingServerFrame(const UWorld* World)
	{
		return World ? GetServerFrame(World->GetFirstPlayerController()) : INDEX_NONE;
	}

	// How long after a forwarded input the next one for the same action still belongs to the same held input: two
	// heartbeats, so one lost heartbeat does not split it. A later one is a new press, and an input not followed within
	// it is one the owner stopped reporting.
	static double GetSimulatedProxyHeldWindowSeconds()
	{
		return FMath::Max(2.0 * CadenceInputCVars::GSimulatedProxyHeartbeatSeconds, 0.25);
	}

	// How soon after the last raise of a phase the next one makes it a stream the owner reports frame after frame (a
	// held Down trigger, a moving axis), rather than a one-shot repeated (a Pressed trigger tapped at up to 10 Hz).
	static constexpr double SimulatedProxyStreamGapSeconds = 0.1;

	// The most edge repeats that can wait to go out. When a burst of edges comes faster than MaxRepeatsPerSend can drain,
	// the oldest is dropped, so the backlog does not grow without limit.
	static constexpr int32 MaxPendingRepeats = 64;

	// The scheduler of each world's simulated proxy input (see ICadenceInputScheduler). Game thread only.
	static TMap<TObjectKey<UWorld>, ICadenceInputScheduler*> InputSchedulers;

	static ICadenceInputScheduler* FindInputScheduler(const UWorld* World)
	{
		ICadenceInputScheduler* const* Scheduler = World ? InputSchedulers.Find(World) : nullptr;
		return Scheduler ? *Scheduler : nullptr;
	}
}

UCadenceInputReplicationComponent::UCadenceInputReplicationComponent()
{
	SetIsReplicatedByDefault(true);

	InputFrameTick.TickGroup = TG_PrePhysics;
	InputFrameTick.bCanEverTick = true;
	InputFrameTick.bStartWithTickEnabled = true;
	InputFrameTick.bAllowTickOnDedicatedServer = true;
}

bool UCadenceInputReplicationComponent::ShouldRaiseInputsOnServerFrame()
{
	return CadenceInputCVars::GRaiseInputsOnServerFrame;
}

bool UCadenceInputReplicationComponent::ShouldQuantizeInput()
{
	return CadenceInputCVars::GQuantizeInput;
}

FVector UCadenceInputReplicationComponent::QuantizeInputValue(const FVector& Value)
{
	if (!CadenceInputCVars::GQuantizeInput)
	{
		return Value;
	}
	const FVector Rounded = FVerseReplicatedInputEntry::RoundToSentPrecision(Value, CadenceInputCVars::GetGridSteps(CadenceInputCVars::GQuantizeValueSteps, FVerseReplicatedInputEntry::ValueGridScale));
	/** Enhanced Input tells an active value from a rest by FInputActionValue::IsNonZero; a value rounding would carry across it is kept as is. */
	constexpr double ActiveSq = KINDA_SMALL_NUMBER * KINDA_SMALL_NUMBER;
	return ((Value.SizeSquared() >= ActiveSq) == (Rounded.SizeSquared() >= ActiveSq)) ? Rounded : Value;
}

float UCadenceInputReplicationComponent::QuantizeHoldTime(float ElapsedTime)
{
	if (!CadenceInputCVars::GQuantizeInput)
	{
		return ElapsedTime;
	}
	return FVerseReplicatedInputEntry::RoundElapsedToSentPrecision(ElapsedTime, CadenceInputCVars::GetGridSteps(CadenceInputCVars::GQuantizeHoldTimeSteps, FVerseReplicatedInputEntry::ElapsedGridScale));
}

int32 UCadenceInputReplicationComponent::GetRaisingInputServerFrame()
{
	return CadenceInputReplication_Internal::GRaisingInputServerFrame;
}

void UCadenceInputReplicationComponent::SetInputScheduler(const UWorld* World, ICadenceInputScheduler* Scheduler)
{
	check(IsInGameThread());
	if (World == nullptr)
	{
		return;
	}
	if (Scheduler)
	{
		CadenceInputReplication_Internal::InputSchedulers.Add(World, Scheduler);
	}
	else
	{
		CadenceInputReplication_Internal::InputSchedulers.Remove(World);
	}
}

void FCadenceInputFrameTickFunction::ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& CompletionGraphEvent)
{
	if (UCadenceInputReplicationComponent* Component = Target.Get())
	{
		Component->Server_RaiseInputsForFrame();
	}
}

FString FCadenceInputFrameTickFunction::DiagnosticMessage()
{
	return GetFullNameSafe(Target.Get()) + TEXT("[UCadenceInputReplicationComponent::Server_RaiseInputsForFrame]");
}

APlayerController* UCadenceInputReplicationComponent::GetOwningPlayerController() const
{
	AActor* MyOwner = GetOwner();
	APlayerController* PC = Cast<APlayerController>(MyOwner);
	if (!PC)
	{
		const APlayerState* PlayerState = Cast<APlayerState>(MyOwner);
		PC = PlayerState ? PlayerState->GetPlayerController() : nullptr;
	}

	// A controller being destroyed no longer counts, so every caller agrees with RefreshOwningController.
	return IsValid(PC) ? PC : nullptr;
}

APlayerState* UCadenceInputReplicationComponent::GetOwningPlayerState() const
{
	AActor* MyOwner = GetOwner();
	if (APlayerState* PlayerState = Cast<APlayerState>(MyOwner))
	{
		return PlayerState;
	}

	const APlayerController* PC = Cast<APlayerController>(MyOwner);
	return PC ? PC->PlayerState.Get() : nullptr;
}

void UCadenceInputReplicationComponent::ClientAddAggregatedInput(const UInputAction* InputAction, const FVector InputValue, const ETriggerEvent TriggerEvent, const float ElapsedTime)
{
	// With authority, Client_HandleInputEvent already raised this input for the server-side listeners; there is no server to send it to.
	const AActor* MyOwner = GetOwner();
	if (!MyOwner || MyOwner->HasAuthority())
	{
		return;
	}

	// Only the local player's own input goes to the server. Input raised here for another player came from the server.
	if (!IsLocallyControlled())
	{
		return;
	}

	const UWorld* World = GetWorld();
	const double QueueTimeSeconds = World ? World->GetTimeSeconds() : 0.0;

	LLM_SCOPE_BYTAG(Cadence_Input);
	// Add to the list to send to the server
	TArray<FVerseReplicatedInputEntry>& ExistingAggregatedInputs = ClientAggregatedInputMap.FindOrAdd(InputAction);

	// TODO: We only need to add to this map for replication if the Verse event has listeners in its script code
	// Otherwise we can save perf and just not replicate the input state for things which are unbound in Verse

	int32 ServerFrame = CadenceInputReplication_Internal::GetServerFrame(GetOwningPlayerController());
	if (ServerFrame != INDEX_NONE)
	{
		// A later input never carries an earlier frame, so a tick offset correction keeps the inputs in order.
		// A stamp more than the physics history behind the last one is sent unchanged.
		const int32 MaxCorrectionFrames = UPhysicsSettings::Get()->GetPhysicsHistoryCount();
		if (ServerFrame < LastStampedServerFrame && LastStampedServerFrame - ServerFrame <= MaxCorrectionFrames)
		{
			UE_LOGF(LogCadenceInput, VeryVerbose, "[Client] Input restamped %ls stamp=%d last=%d", *GetNameSafe(InputAction), ServerFrame, LastStampedServerFrame);
			ServerFrame = LastStampedServerFrame;
		}
		LastStampedServerFrame = ServerFrame;
	}

	// Sub-step input: the scheduler knows where in the step this frame began; a restamped input keeps the step's start.
	uint8 StepFraction = 0;
	if (ServerFrame != INDEX_NONE && World != nullptr)
	{
		float Fraction = 0.0f;
		ICadenceInputScheduler* Scheduler = CadenceInputReplication_Internal::FindInputScheduler(World);
		if (Scheduler != nullptr && Scheduler->GetLocalInputStepFraction(*World, Fraction))
		{
			StepFraction = FVerseReplicatedInputEntry::EncodeStepFraction(Fraction);
		}
	}

	// Check the last input stored. If it is an unsent ongoing event with the same type and value, we can simply update it.
	if (!ExistingAggregatedInputs.IsEmpty() &&
		(ExistingAggregatedInputs.Last().SendIndex == 0) &&
		(TriggerEvent == ETriggerEvent::Ongoing) &&
		(ExistingAggregatedInputs.Last().TriggerEvent == TriggerEvent) &&
		(ExistingAggregatedInputs.Last().InputValue == InputValue))
	{
		FVerseReplicatedInputEntry& LastEntry = ExistingAggregatedInputs.Last();
		LastEntry.ElapsedTime = ElapsedTime;
		LastEntry.ServerFrame = ServerFrame;
		LastEntry.ServerFrameFraction = StepFraction;
		LastEntry.ClientQueueTimeSeconds = QueueTimeSeconds;
	}
	else
	{
		FVerseReplicatedInputEntry NewEntry;
		NewEntry.TriggerEvent = TriggerEvent;
		NewEntry.ElapsedTime = ElapsedTime;
		NewEntry.InputValue = InputValue;
		NewEntry.ServerFrame = ServerFrame;
		NewEntry.ServerFrameFraction = StepFraction;
		NewEntry.ClientQueueTimeSeconds = QueueTimeSeconds;
		UE_LOGF(LogCadenceInput, VeryVerbose, "[Client] Input stamped %ls stamp=%d event=%d", *GetNameSafe(InputAction), ServerFrame, static_cast<int32>(TriggerEvent));
		ExistingAggregatedInputs.Add(MoveTemp(NewEntry));
	}
}

bool UCadenceInputReplicationComponent::HasActiveSimulatedProxyInput() const
{
	if (!SimulatedProxyReceivedInputs.IsEmpty())
	{
		return true;
	}
	for (const TPair<TObjectKey<UInputAction>, FSimulatedProxyInput>& Pair : SimulatedProxyInputs)
	{
		if (Pair.Value.bStreaming)
		{
			return true;
		}
	}
	return false;
}

bool UCadenceInputReplicationComponent::IsOwnedByLocalPlayer() const
{
	const APlayerState* PlayerState = GetOwningPlayerState();
	const UWorld* World = GetWorld();
	if (!PlayerState || !World)
	{
		return false;
	}

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (PC && PC->IsLocalController() && PC->PlayerState == PlayerState)
		{
			return true;
		}
	}
	return false;
}

bool UCadenceInputReplicationComponent::IsSimulatedProxyCopy() const
{
	const AActor* MyOwner = GetOwner();
	if (!MyOwner || MyOwner->HasAuthority())
	{
		return false;
	}

	// A client has only its own player's controller, so a copy that leads to one is the local player's. Before the
	// PlayerState's owner has replicated, the local controller's PlayerState tells the same.
	if (GetOwningPlayerController() != nullptr || IsOwnedByLocalPlayer())
	{
		return false;
	}

	return GetOwningPlayerState() != nullptr;
}

bool UCadenceInputReplicationComponent::Server_ShouldForwardToSimulatedProxies() const
{
	// A multicast from the deprecated component on the PlayerController would reach only its owner, who raised the input itself.
	return CadenceInputCVars::GForwardInputsToSimulatedProxies
		&& GetNetMode() != NM_Standalone
		&& Cast<APlayerState>(GetOwner()) != nullptr;
}

void UCadenceInputReplicationComponent::Server_QueueSimulatedProxyInput(const UInputAction* InputAction, const FVector& InputValue, const ETriggerEvent TriggerEvent, const float ElapsedTime)
{
	/** A scheduled raise forwards nothing: the owner's entry went to the proxies when the scheduler accepted it. */
	if (bScheduledRaise)
	{
		return;
	}
	Server_QueueSimulatedProxyInput(InputAction, InputValue, TriggerEvent, ElapsedTime, CadenceInputReplication_Internal::GetServerFrame(GetOwningPlayerController()), 0);
}

void UCadenceInputReplicationComponent::Server_QueueSimulatedProxyInput(const UInputAction* InputAction, const FVector& InputValue, const ETriggerEvent TriggerEvent, const float ElapsedTime, const int32 ServerFrame, const uint8 ServerFrameFraction)
{
	if (!Server_ShouldForwardToSimulatedProxies() || !IsValid(InputAction))
	{
		return;
	}

	LLM_SCOPE_BYTAG(Cadence_Input);
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	const double HeartbeatSeconds = FMath::Max(0.0f, CadenceInputCVars::GSimulatedProxyHeartbeatSeconds);

	const bool bRelease = TriggerEvent == ETriggerEvent::Canceled || TriggerEvent == ETriggerEvent::Completed;
	const bool bEdgeEvent = TriggerEvent == ETriggerEvent::Started || bRelease;

	// The record follows every raise, forwarded or not: the server sees the owner's whole stream, and tells the proxies
	// what it knows rather than leaving them to guess from the forwards they happen to receive.
	FServerForwardedInput& Forwarded = ServerForwardedInputs.FindOrAdd(InputAction);
	const bool bNewRecord = Forwarded.TriggerEvent == ETriggerEvent::None;
	const bool bLastWasRelease = Forwarded.TriggerEvent == ETriggerEvent::Canceled || Forwarded.TriggerEvent == ETriggerEvent::Completed;
	const bool bContinuesActivation = !bNewRecord && !bLastWasRelease;

	// Streaming: the owner raised this phase again within a few frames of the last time (a Down trigger held, an axis
	// moved), as opposed to a one-shot (a Pressed trigger tapped, however quickly).
	if (TriggerEvent == ETriggerEvent::Started)
	{
		Forwarded.bBeganWithStarted = true;
		Forwarded.bStreaming = false;
		Forwarded.StreamRaiseCount = 0;
		Forwarded.LastRaisePhase = ETriggerEvent::None;
	}
	else if (!bRelease)
	{
		// The same phase again: a Hold trigger's Ongoing stream ending in one Triggered does not make that Triggered a stream.
		// Raises in one server frame count once: a batch may carry two client frames of a stream, or two taps resent together,
		// and only a raise in a later frame tells a stream from a repeated one-shot.
		// A zero value is a release edge (a Released trigger's Triggered), not a stream: a held Down trigger or a moving axis
		// never reports zero, and a quick tap's press and release edges must not pass for a stream.
		const bool bSameFrame = bContinuesActivation && Forwarded.LastRaisePhase == TriggerEvent && Forwarded.LastRaiseTimeSeconds == Now;
		if (InputValue.IsZero())
		{
			Forwarded.StreamRaiseCount = 0;
		}
		else if (!bSameFrame)
		{
			const bool bContinuesStream = bContinuesActivation && Forwarded.LastRaisePhase == TriggerEvent
				&& Now - Forwarded.LastRaiseTimeSeconds <= CadenceInputReplication_Internal::SimulatedProxyStreamGapSeconds;
			Forwarded.StreamRaiseCount = bContinuesStream ? Forwarded.StreamRaiseCount + 1 : 1;
		}
		Forwarded.bStreaming = Forwarded.StreamRaiseCount >= 2;
		Forwarded.LastRaisePhase = TriggerEvent;
		// Ongoing only ever follows Started, so an Ongoing that begins the record is an activation that began (the owner
		// just does not report Started), as the proxies take it, and a reset must release it.
		Forwarded.bBeganWithStarted = bContinuesActivation ? Forwarded.bBeganWithStarted : TriggerEvent == ETriggerEvent::Ongoing;
		Forwarded.LastRaiseTimeSeconds = Now;
	}
	// Held: what a reset or a lost owner must release, as against a lone one-shot that is simply forgotten.
	Forwarded.bHeld = Forwarded.bBeganWithStarted || (bContinuesActivation && Forwarded.bHeld) || Forwarded.bStreaming;

	// Edge events always go. A held input goes when its value or phase changes, when it turns out to be streaming, and
	// again at every heartbeat, so a proxy that hears nothing for longer than a heartbeat knows the input is stale.
	const bool bChanged = bNewRecord || Forwarded.TriggerEvent != TriggerEvent || Forwarded.InputValue != InputValue;
	const bool bStreamingChanged = !bEdgeEvent && Forwarded.bStreaming != Forwarded.bForwardedStreaming;
	const bool bHeartbeatDue = bNewRecord || Now - Forwarded.TimeSeconds >= HeartbeatSeconds;
	if (!bEdgeEvent && !bChanged && !bStreamingChanged && !bHeartbeatDue)
	{
		return;
	}

	// A release stays recorded so the next heartbeats repeat it: the multicast is unreliable, and a proxy whose type
	// never releases by staleness has nothing else to end the input with. A proxy ignores a release it has no input for.
	// A new activation replaces a pending release and its repeats: a late repeat would end the new activation, and a
	// proxy that still holds the old one ends it itself when the new Started arrives.
	Forwarded.InputValue = InputValue;
	Forwarded.TriggerEvent = TriggerEvent;
	Forwarded.ElapsedTime = ElapsedTime;
	Forwarded.TimeSeconds = Now;
	Forwarded.ServerFrame = ServerFrame;
	Forwarded.ServerFrameFraction = ServerFrameFraction;
	Forwarded.SendIndex = ++ServerForwardSendIndex;
	Forwarded.bForwardedStreaming = Forwarded.bStreaming;
	Forwarded.ForwardFlags = Forwarded.bStreaming && !bEdgeEvent ? EVerseForwardedInputFlags::Streaming : EVerseForwardedInputFlags::None;
	const int32 Resends = FMath::Max(0, CadenceInputCVars::GSimulatedProxyReleaseResends);
	Forwarded.ReleaseResendsLeft = bRelease ? Resends : 0;

	const FVerseReplicatedInputEntry& Queued = Server_QueueSimulatedProxyInputEntry(InputAction, InputValue, TriggerEvent, ElapsedTime, Forwarded.ServerFrame, Forwarded.ServerFrameFraction, Forwarded.SendIndex, Forwarded.ForwardFlags);

	// Any other forward that is not streaming (an edge, a one-shot, a slow pulse) is repeated as a release is, so that one
	// lost multicast does not lose it. A streaming forward is not repeated, because the next one follows within frames.
	if (!bRelease && Forwarded.ForwardFlags == EVerseForwardedInputFlags::None && Resends > 0 && CadenceInputCVars::GSimulatedProxyRepeatEdges)
	{
		// A new activation replaces the repeats of the last one, as it replaces a pending release. Otherwise an input that
		// restarts every few frames (a mouse axis between zero deltas) would go out three times over.
		if (TriggerEvent == ETriggerEvent::Started)
		{
			const TObjectKey<UInputAction> ActionKey(InputAction);
			ServerRepeatedForwards.RemoveAll([&ActionKey](const FServerRepeatedForward& Repeat) { return Repeat.InputAction == ActionKey; });
		}
		if (ServerRepeatedForwards.Num() >= CadenceInputReplication_Internal::MaxPendingRepeats)
		{
			ServerRepeatedForwards.RemoveAt(0);
		}
		ServerRepeatedForwards.Add({ InputAction, Queued, Now, Resends });
	}

	// The next component tick sends it, at most a frame later, whatever cadence VerseInput.ReplicationFrequency gives the tick otherwise.
	UpdateTickInterval();
}

const FVerseReplicatedInputEntry& UCadenceInputReplicationComponent::Server_QueueSimulatedProxyInputEntry(const UInputAction* InputAction, const FVector& InputValue, const ETriggerEvent TriggerEvent, const float ElapsedTime, const int32 ServerFrame, const uint8 ServerFrameFraction, const uint64 SendIndex, const EVerseForwardedInputFlags Flags)
{
	FVerseReplicatedActionInputs* ActionInputs = ServerQueuedSimulatedProxyInputs.FindByPredicate([InputAction](const FVerseReplicatedActionInputs& Queued)
	{
		return Queued.InputAction == InputAction;
	});
	if (!ActionInputs)
	{
		ActionInputs = &ServerQueuedSimulatedProxyInputs.AddDefaulted_GetRef();
		ActionInputs->InputAction = InputAction;
	}

	// SendIndex orders the forwards for a proxy, and a repeated release keeps the index of the first, so a proxy applies it once.
	FVerseReplicatedInputEntry& Entry = ActionInputs->Inputs.AddDefaulted_GetRef();
	Entry.InputValue = InputValue;
	Entry.TriggerEvent = TriggerEvent;
	Entry.ElapsedTime = ElapsedTime;
	Entry.ServerFrame = ServerFrame;
	Entry.ServerFrameFraction = ServerFrameFraction;
	Entry.SendIndex = SendIndex;
	Entry.ForwardFlags = static_cast<uint8>(Flags);
	return Entry;
}

void UCadenceInputReplicationComponent::Server_SendSimulatedProxyInputs()
{
	// Forwarding turned off at runtime: what was recorded before is dropped, releases included, and nothing more is sent.
	if (!Server_ShouldForwardToSimulatedProxies())
	{
		ServerForwardedInputs.Reset();
		ServerRepeatedForwards.Reset();
		ServerQueuedSimulatedProxyInputs.Reset();
		return;
	}

	LLM_SCOPE_BYTAG(Cadence_Input);
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	const double HeartbeatSeconds = FMath::Max(0.0f, CadenceInputCVars::GSimulatedProxyHeartbeatSeconds);

	// Repeats each recent edge at the heartbeat, never in the multicast that carries the first, even with a zero heartbeat.
	// One multicast carries at most MaxRepeatsPerSend. The list is oldest first, and the rest go at the next tick.
	bool bQueuedRepeat = false;
	int32 RepeatBudget = FMath::Max(1, CadenceInputCVars::GSimulatedProxyMaxRepeatsPerSend);
	for (FServerRepeatedForward& Repeat : ServerRepeatedForwards)
	{
		if (Repeat.TimeSeconds == Now || Now - Repeat.TimeSeconds < HeartbeatSeconds)
		{
			continue;
		}
		if (RepeatBudget-- <= 0)
		{
			break;
		}
		bQueuedRepeat = true;
		if (const UInputAction* InputAction = Repeat.InputAction.ResolveObjectPtr())
		{
			const FVerseReplicatedInputEntry& Entry = Repeat.Entry;
			Server_QueueSimulatedProxyInputEntry(InputAction, Entry.InputValue, Entry.TriggerEvent, Entry.ElapsedTime, Entry.ServerFrame, Entry.ServerFrameFraction, Entry.SendIndex, static_cast<EVerseForwardedInputFlags>(Entry.ForwardFlags));
		}
		Repeat.TimeSeconds = Now;
		--Repeat.RepeatsLeft;
	}
	ServerRepeatedForwards.RemoveAll([](const FServerRepeatedForward& Repeat) { return Repeat.RepeatsLeft <= 0; });

	// Repeats each recent release at the heartbeat, then forgets the input. Silence is never taken for a release: which
	// phases the owner reports while an input is held is up to the trigger (a Hold trigger reports Ongoing, then
	// Triggered once, then nothing), so a held input stays recorded until its release, a new Started, a reset, or the
	// owner's controller going away. The proxies release a streaming input that goes stale on their own.
	if (!ServerForwardedInputs.IsEmpty())
	{
		for (TMap<TObjectKey<UInputAction>, FServerForwardedInput>::TIterator It(ServerForwardedInputs); It; ++It)
		{
			FServerForwardedInput& Forwarded = It.Value();
			if (Forwarded.TriggerEvent != ETriggerEvent::Completed && Forwarded.TriggerEvent != ETriggerEvent::Canceled)
			{
				continue;
			}
			if (Forwarded.ReleaseResendsLeft <= 0)
			{
				It.RemoveCurrent();
				continue;
			}
			if (Now - Forwarded.TimeSeconds < HeartbeatSeconds)
			{
				continue;
			}
			if (const UInputAction* InputAction = It.Key().ResolveObjectPtr())
			{
				Server_QueueSimulatedProxyInputEntry(InputAction, Forwarded.InputValue, Forwarded.TriggerEvent, Forwarded.ElapsedTime, Forwarded.ServerFrame, Forwarded.ServerFrameFraction, Forwarded.SendIndex, Forwarded.ForwardFlags);
			}
			Forwarded.TimeSeconds = Now;
			--Forwarded.ReleaseResendsLeft;
		}
	}

	if (ServerQueuedSimulatedProxyInputs.IsEmpty())
	{
		return;
	}

	// A repeat carries an older index than the frame's new forwards. A proxy that applies in SendIndex order ignores an
	// older index that comes after a newer one, so each action's forwards go out in index order.
	if (bQueuedRepeat)
	{
		for (FVerseReplicatedActionInputs& Queued : ServerQueuedSimulatedProxyInputs)
		{
			Queued.Inputs.StableSort([](const FVerseReplicatedInputEntry& A, const FVerseReplicatedInputEntry& B) { return A.SendIndex < B.SendIndex; });
		}
	}

	UE_LOGF(LogCadenceInput, VeryVerbose, "[Server] Forwarding %d input actions of %ls to the simulated proxies", ServerQueuedSimulatedProxyInputs.Num(), *GetNameSafe(GetOwner()));
	MulticastSimulatedProxyInputs(ServerQueuedSimulatedProxyInputs);
	ServerQueuedSimulatedProxyInputs.Reset();

	// Without Iris, a multicast waits in the actor channel for the actor's next replication, and an engine PlayerState
	// replicates once a second. Forcing the update sends it this frame, as for the binding data.
	GetOwner()->ForceNetUpdate();
}

void UCadenceInputReplicationComponent::Server_ReleaseSimulatedProxyInputs()
{
	// A late repeat of an edge from before the reset must not begin the input again.
	ServerRepeatedForwards.Reset();

	if (ServerForwardedInputs.IsEmpty() || !Server_ShouldForwardToSimulatedProxies())
	{
		ServerForwardedInputs.Reset();
		return;
	}

	// Held inputs are released; a lone one-shot has nothing to end and is forgotten.
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	for (TMap<TObjectKey<UInputAction>, FServerForwardedInput>::TIterator It(ServerForwardedInputs); It; ++It)
	{
		FServerForwardedInput& Forwarded = It.Value();
		if (Forwarded.TriggerEvent == ETriggerEvent::Completed || Forwarded.TriggerEvent == ETriggerEvent::Canceled)
		{
			continue;
		}
		const UInputAction* InputAction = It.Key().ResolveObjectPtr();
		if (Forwarded.bHeld && InputAction)
		{
			Server_ForwardRelease(InputAction, Forwarded, Now);
		}
		else
		{
			It.RemoveCurrent();
		}
	}

	Server_SendSimulatedProxyInputs();

	// The releases' repeats go out at the heartbeat, not at the paced tick.
	UpdateTickInterval();
}

void UCadenceInputReplicationComponent::Server_ForwardRelease(const UInputAction* InputAction, FServerForwardedInput& Forwarded, const double Now)
{
	// A release the server makes up: the server's own Verse raises nothing for it, so the proxies drop the input silently
	// rather than raise an EndDetect the server never did. It carries the held duration all the same.
	Forwarded.ElapsedTime += static_cast<float>(FMath::Max(0.0, Now - Forwarded.TimeSeconds));
	Forwarded.InputValue = FVector::ZeroVector;
	Forwarded.TriggerEvent = ETriggerEvent::Completed;
	Forwarded.TimeSeconds = Now;
	Forwarded.ServerFrame = CadenceInputReplication_Internal::GetServerFrame(GetOwningPlayerController());
	Forwarded.ServerFrameFraction = 0;
	Forwarded.SendIndex = ++ServerForwardSendIndex;
	Forwarded.ForwardFlags = EVerseForwardedInputFlags::SilentRelease;
	Forwarded.ReleaseResendsLeft = FMath::Max(0, CadenceInputCVars::GSimulatedProxyReleaseResends);
	Server_QueueSimulatedProxyInputEntry(InputAction, FVector::ZeroVector, ETriggerEvent::Completed, Forwarded.ElapsedTime, Forwarded.ServerFrame, Forwarded.ServerFrameFraction, Forwarded.SendIndex, Forwarded.ForwardFlags);
}

void UCadenceInputReplicationComponent::MulticastSimulatedProxyInputs_Implementation(const TArray<FVerseReplicatedActionInputs>& ActionInputs)
{
	// A multicast also runs where it was sent from, and reaches the owning client, which raised these inputs itself.
	if (!IsSimulatedProxyCopy())
	{
		return;
	}

	LLM_SCOPE_BYTAG(Cadence_Input);
	// Raised from the component tick, not here: an RPC runs under a script frame, so a Verse runtime error raised while
	// a <predicts> handler runs, such as the call budget running out during a hitch, would unwind as a script exception
	// and count against the client's predicts circuit breaker. The owning client raises its own input from a native
	// tick, where the same error is only logged; the proxy copy does the same.
	// A scheduler such as Cadence only stores what it takes here. It raises the input from its own native tick at the
	// input's server frame, so this copy stops holding those actions.
	const APlayerState* PlayerState = GetOwningPlayerState();
	ICadenceInputScheduler* Scheduler = CadenceInputReplication_Internal::FindInputScheduler(GetWorld());
	for (const FVerseReplicatedActionInputs& ActionInput : ActionInputs)
	{
		const UInputAction* InputAction = ActionInput.InputAction;
		FVerseReplicatedActionInputs* Unscheduled = nullptr;
		for (const FVerseReplicatedInputEntry& Input : ActionInput.Inputs)
		{
			if (Scheduler && PlayerState && InputAction && Scheduler->ScheduleRemoteInput(*PlayerState, *InputAction, Input))
			{
				// Marked as applied, so a repeat of it is not raised again here if the scheduler stops taking input.
				FSimulatedProxyForwardMark& Mark = SimulatedProxyForwardMarks.FindOrAdd(InputAction);
				Mark.LastAppliedSendIndex = FMath::Max(Mark.LastAppliedSendIndex, Input.SendIndex);
				SimulatedProxyInputs.Remove(InputAction);
				continue;
			}
			if (!Unscheduled)
			{
				Unscheduled = &SimulatedProxyReceivedInputs.AddDefaulted_GetRef();
				Unscheduled->InputAction = InputAction;
			}
			Unscheduled->Inputs.Add(Input);
		}
	}

	// From the poll interval to every frame, so this frame's tick raises them.
	UpdateTickInterval();
}

void UCadenceInputReplicationComponent::SimulatedProxy_ApplyReceivedInputs()
{
	if (SimulatedProxyReceivedInputs.IsEmpty())
	{
		return;
	}

	// Moved out first: the Verse code a raise runs cannot touch the array, but a raise must not see the next RPC's inputs.
	TArray<FVerseReplicatedActionInputs> Received = MoveTemp(SimulatedProxyReceivedInputs);
	SimulatedProxyReceivedInputs.Reset();

	for (const FVerseReplicatedActionInputs& ActionInput : Received)
	{
		const UInputAction* InputAction = ActionInput.InputAction;
		if (!IsValid(InputAction))
		{
			continue;
		}
		for (const FVerseReplicatedInputEntry& Input : ActionInput.Inputs)
		{
			SimulatedProxy_ApplyInput(InputAction, Input);
		}
	}
}

void UCadenceInputReplicationComponent::SimulatedProxy_ApplyInput(const UInputAction* InputAction, const FVerseReplicatedInputEntry& Input)
{
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;

	// Forwards arrive in order; a repeated release carries the index of the first and is applied once.
	FSimulatedProxyForwardMark& Mark = SimulatedProxyForwardMarks.FindOrAdd(InputAction);
	if (Input.SendIndex != 0)
	{
		if (Input.SendIndex <= Mark.LastAppliedSendIndex)
		{
			return;
		}
		Mark.LastAppliedSendIndex = Input.SendIndex;
	}

	const EVerseForwardedInputFlags Flags = static_cast<EVerseForwardedInputFlags>(Input.ForwardFlags);

	if (Input.TriggerEvent == ETriggerEvent::Completed || Input.TriggerEvent == ETriggerEvent::Canceled)
	{
		// A real release is raised as the server raised it, whether it ends an activation this copy saw or one it never saw
		// (only the release is bound, or the start was lost). It is swallowed when this copy already ended the activation
		// itself, so that Verse sees one end, and when the server made it up (a reset, a lost owner), since the server's
		// own Verse raised nothing for it either.
		const bool bRaise = !Mark.bEndedByProxy && !EnumHasAnyFlags(Flags, EVerseForwardedInputFlags::SilentRelease);
		SimulatedProxyInputs.Remove(InputAction);
		Mark.bEndedByProxy = false;
		if (!bRaise)
		{
			return;
		}
	}
	else
	{
		// Any input of the owner's after this copy ended the activation itself means the activation is alive again (the
		// stream came back, or its release edge arrived), so the owner's release that follows is raised.
		Mark.bEndedByProxy = false;

		// A new activation while one is held means its release was lost. End the held one first, so that Verse sees one
		// activation end before the next begins; a lone Triggered one-shot never began, and is forgotten instead.
		if (Input.TriggerEvent == ETriggerEvent::Started)
		{
			if (const FSimulatedProxyInput* Previous = SimulatedProxyInputs.Find(InputAction))
			{
				const float PreviousElapsedTime = Previous->ElapsedTime + static_cast<float>(Now - Previous->ReceivedTimeSeconds);
				const bool bPreviousBeganWithStarted = Previous->bBeganWithStarted;
				SimulatedProxyInputs.Remove(InputAction);
				if (bPreviousBeganWithStarted)
				{
					++SimulatedProxyRaisedInputCount;
					InputMappingActionTriggered(InputAction, FVector::ZeroVector, ETriggerEvent::Completed, PreviousElapsedTime);
				}
			}
		}

		// Ongoing only ever follows Started, so one that arrives for an activation this copy has not seen had its Started
		// lost; raise the Started first. A Triggered without one may be a Triggered-only binding, and stays as it is.
		const bool bNewActivation = !SimulatedProxyInputs.Contains(InputAction);
		if (bNewActivation && Input.TriggerEvent == ETriggerEvent::Ongoing)
		{
			FSimulatedProxyInput& Begun = SimulatedProxyInputs.Add(InputAction);
			Begun.TriggerEvent = ETriggerEvent::Started;
			Begun.InputValue = Input.InputValue;
			Begun.ReceivedTimeSeconds = Now;
			Begun.bBeganWithStarted = true;
			++SimulatedProxyRaisedInputCount;
			InputMappingActionTriggered(InputAction, Input.InputValue, ETriggerEvent::Started, 0.0f);
		}

		// Whether the input is a held, streaming one is the server's word (EVerseForwardedInputFlags::Streaming): it sees the
		// owner's whole stream, this copy only the forwards. HeldEventCount just counts the repeats received within the
		// held window, for inspection.
		FSimulatedProxyInput& Held = SimulatedProxyInputs.FindOrAdd(InputAction);
		const bool bContinuesHeldInput = Held.TriggerEvent != ETriggerEvent::None
			&& Now - Held.ReceivedTimeSeconds <= CadenceInputReplication_Internal::GetSimulatedProxyHeldWindowSeconds();
		// bBeganWithStarted is the activation's, until a release or a new Started: a gap in the stream does not unsay it.
		if (Input.TriggerEvent == ETriggerEvent::Started)
		{
			Held.HeldEventCount = 0;
			Held.bBeganWithStarted = true;
			Held.bStreaming = false;
		}
		else
		{
			Held.HeldEventCount = bContinuesHeldInput ? Held.HeldEventCount + 1 : 1;
			Held.bStreaming = EnumHasAnyFlags(Flags, EVerseForwardedInputFlags::Streaming);
		}
		Held.InputValue = Input.InputValue;
		Held.TriggerEvent = Input.TriggerEvent;
		Held.ElapsedTime = Input.ElapsedTime;
		Held.ReceivedTimeSeconds = Now;
		Held.LastRaisedValue = Input.InputValue;
		Held.LastRaisedServerFrame = CadenceInputReplication_Internal::GetLocalUpcomingServerFrame(World);
		Held.bReceivedThisFrame = true;
	}

	UE_LOGF(LogCadenceInput, VeryVerbose, "[SimulatedProxy] %ls raised %ls event=%d stamp=%d held=%d", *GetPathName(), *GetNameSafe(InputAction), static_cast<int32>(Input.TriggerEvent), Input.ServerFrame, SimulatedProxyInputs.Num());
	++SimulatedProxyRaisedInputCount;
	InputMappingActionTriggered(InputAction, Input.InputValue, Input.TriggerEvent, Input.ElapsedTime);
}

void UCadenceInputReplicationComponent::SimulatedProxy_ExtrapolateInputs()
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const double Now = World->GetTimeSeconds();

	// Paced to the server frame once the client is known to see it advance: the owner's input reaches the server once
	// per server frame, so a held input is raised here once per server frame too, not once per client frame. Without
	// a server frame (the feature off, a world that does not step it), every client frame raises.
	const int32 ServerFrame = CadenceInputReplication_Internal::GetLocalUpcomingServerFrame(World);
	if (ServerFrame != INDEX_NONE)
	{
		bSimulatedProxyServerFrameAdvances |= SimulatedProxyLastServerFrame != INDEX_NONE && ServerFrame != SimulatedProxyLastServerFrame;
		SimulatedProxyLastServerFrame = ServerFrame;
	}
	const bool bPacedToServerFrame = ServerFrame != INDEX_NONE && bSimulatedProxyServerFrameAdvances;

	// Decided over the whole map first and raised after, so that the Verse code a raise runs cannot disturb the iteration.
	struct FRaise
	{
		const UInputAction* InputAction = nullptr;
		FVector InputValue = FVector::ZeroVector;
		ETriggerEvent TriggerEvent = ETriggerEvent::None;
		float ElapsedTime = 0.0f;
	};
	TArray<FRaise, TInlineAllocator<8>> Raises;

	for (TMap<TObjectKey<UInputAction>, FSimulatedProxyInput>::TIterator It(SimulatedProxyInputs); It; ++It)
	{
		FSimulatedProxyInput& Held = It.Value();
		if (Held.bReceivedThisFrame)
		{
			Held.bReceivedThisFrame = false;
			continue;
		}

		const UInputAction* InputAction = It.Key().ResolveObjectPtr();
		if (!InputAction)
		{
			It.RemoveCurrent();
			continue;
		}

		const float StaleSeconds = static_cast<float>(Now - Held.ReceivedTimeSeconds);

		// Only a held input, one the server saw the owner stream, is extrapolated. An activation that began with a Started
		// and streams nothing waits for its release; a lone Triggered is a one-shot, forgotten once a repeat can no longer
		// continue it.
		if (!Held.bStreaming)
		{
			// Forgotten, not ended: nothing is raised, so a real release that still arrives for it is raised.
			if (!Held.bBeganWithStarted && StaleSeconds > CadenceInputReplication_Internal::GetSimulatedProxyHeldWindowSeconds())
			{
				It.RemoveCurrent();
			}
			continue;
		}

		// The last received value is raised as it is; the server corrects it when the next input arrives.
		const float ElapsedTime = Held.ElapsedTime + StaleSeconds;

		const float ReleaseSeconds = CadenceInputCVars::GSimulatedProxyReleaseSeconds;
		if (ReleaseSeconds > 0.0f && StaleSeconds > ReleaseSeconds)
		{
			UE_LOGF(LogCadenceInput, Verbose, "[SimulatedProxy] Input released %ls after %.3fs without input (verse.input.simproxy.ReleaseSeconds)", *GetNameSafe(InputAction), StaleSeconds);
			// Ended as the owner's release would end it; the owner's own release, when it arrives, is then swallowed.
			Raises.Add({ InputAction, FVector::ZeroVector, ETriggerEvent::Completed, ElapsedTime });
			SimulatedProxyForwardMarks.FindOrAdd(InputAction).bEndedByProxy = true;
			It.RemoveCurrent();
			continue;
		}

		// Once per server frame. The frame after the last received input is not skipped: that would drop one raise in three
		// of a heartbeat-paced stream, and a release edge is told apart by its zero value on the server instead.
		if (bPacedToServerFrame && Held.LastRaisedServerFrame == ServerFrame)
		{
			continue;
		}

		// Started is followed by Ongoing while the input is held, never by another Started.
		const ETriggerEvent TriggerEvent = Held.TriggerEvent == ETriggerEvent::Started ? ETriggerEvent::Ongoing : Held.TriggerEvent;
		Held.LastRaisedValue = Held.InputValue;
		Held.LastRaisedServerFrame = ServerFrame;
		Raises.Add({ InputAction, Held.InputValue, TriggerEvent, ElapsedTime });
	}

	for (const FRaise& Raise : Raises)
	{
		++SimulatedProxyRaisedInputCount;
		InputMappingActionTriggered(Raise.InputAction, Raise.InputValue, Raise.TriggerEvent, Raise.ElapsedTime);
	}
}

void UCadenceInputReplicationComponent::ClientSendAggregatedInput()
{
	// This should only ever get called on the client
	ensure(HasInputLocallyAvailable());

	// Drops the inputs the server acknowledged, and the sent ones past the resend window unless they are edge events.
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	const double ResendSeconds = FMath::Max(0.0f, CadenceInputCVars::GInputResendSeconds);
	for (TMap<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>::TIterator It = ClientAggregatedInputMap.CreateIterator(); It; ++It)
	{
		It.Value().RemoveAll([this, Now, ResendSeconds](const FVerseReplicatedInputEntry& Entry)
		{
			if (Entry.SendIndex == 0)
			{
				return false;
			}
			if (Entry.SendIndex <= ClientSyncedSendIndex)
			{
				return true;
			}
			return !Entry.IsEdgeEvent() && Now - Entry.ClientQueueTimeSeconds > ResendSeconds;
		});
		if (It.Value().IsEmpty())
		{
			It.RemoveCurrent();
		}
	}

	ClientTrimInputsToBudget(FMath::Max(1, CadenceInputCVars::GMaxInputsPerSend));

	if (ClientAggregatedInputMap.IsEmpty())
	{
		return;
	}

	++ClientSendCounter;

	UE_LOGF(LogCadenceInput, Verbose, "[Client] Sending %d input actions to the server, synced SendIndex=%llu", ClientAggregatedInputMap.Num(), ClientSyncedSendIndex);

	// One RPC carries every action's new inputs and resends those the server has not acknowledged
	TArray<FVerseReplicatedActionInputs> ActionInputs;
	ActionInputs.Reserve(ClientAggregatedInputMap.Num());
	for (TPair<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>& Pair : ClientAggregatedInputMap)
	{
		for (FVerseReplicatedInputEntry& Entry : Pair.Value)
		{
			Entry.SendIndex = Entry.SendIndex == 0 ? ClientSendCounter : Entry.SendIndex;
		}
		UE_LOGF(LogCadenceInput, VeryVerbose, "[Client] Input action references %d events", Pair.Value.Num());
		FVerseReplicatedActionInputs& ActionInput = ActionInputs.AddDefaulted_GetRef();
		ActionInput.InputAction = Pair.Key.ResolveObjectPtr();
		ActionInput.Inputs = Pair.Value;
	}
	NotifyServerOfNewInputs(ActionInputs);
}

void UCadenceInputReplicationComponent::ClientTrimInputsToBudget(const int32 MaxInputs)
{
	int32 Total = 0;
	for (const TPair<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>& Pair : ClientAggregatedInputMap)
	{
		Total += Pair.Value.Num();
	}
	if (Total <= MaxInputs)
	{
		return;
	}

	// Expected in normal play: a held action adds a Triggered input every client frame, and they stay until acknowledged.
	int32 ToDrop = Total - MaxInputs;
	UE_LOGF(LogCadenceInput, Verbose, "[Client] %d inputs queued, dropping the oldest %d to send at most %d", Total, ToDrop, MaxInputs);

	// Ordinary inputs go first, edge inputs only when they alone exceed the budget. Each pass drops the oldest by
	// queue time: the time of the ToDrop-th oldest is the cutoff, and the count stops ties from dropping more.
	for (const bool bEdgePass : { false, true })
	{
		if (ToDrop <= 0)
		{
			break;
		}

		TArray<double> QueueTimes;
		for (const TPair<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>& Pair : ClientAggregatedInputMap)
		{
			for (const FVerseReplicatedInputEntry& Entry : Pair.Value)
			{
				if (Entry.IsEdgeEvent() == bEdgePass)
				{
					QueueTimes.Add(Entry.ClientQueueTimeSeconds);
				}
			}
		}
		if (QueueTimes.IsEmpty())
		{
			continue;
		}
		QueueTimes.Sort();

		const double Cutoff = QueueTimes[FMath::Min(ToDrop, QueueTimes.Num()) - 1];
		for (TMap<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>::TIterator It = ClientAggregatedInputMap.CreateIterator(); It; ++It)
		{
			It.Value().RemoveAll([&ToDrop, bEdgePass, Cutoff](const FVerseReplicatedInputEntry& Entry)
			{
				if (ToDrop > 0 && Entry.IsEdgeEvent() == bEdgePass && Entry.ClientQueueTimeSeconds <= Cutoff)
				{
					--ToDrop;
					return true;
				}
				return false;
			});
			if (It.Value().IsEmpty())
			{
				It.RemoveCurrent();
			}
		}
	}
}

void UCadenceInputReplicationComponent::ClientAcknowledgeInputs_Implementation(const uint64 SendIndex)
{
	// The server is ahead of this client's counter only when the client component was recreated while the server's
	// survived. Every send below the server's index would be skipped as a repeat, so the client adopts the index.
	if (SendIndex > ClientSendCounter)
	{
		UE_LOGF(LogCadenceInput, Log, "[Client] Acknowledged SendIndex=%llu is ahead of the send counter %llu; adopting it", SendIndex, ClientSendCounter);
		ClientSendCounter = SendIndex;

		// The server skipped every input sent so far as a repeat. Clearing their stamps makes the next send stamp them
		// above the adopted index, instead of the cleanup dropping them as acknowledged.
		for (TPair<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>>& Pair : ClientAggregatedInputMap)
		{
			for (FVerseReplicatedInputEntry& Entry : Pair.Value)
			{
				Entry.SendIndex = 0;
			}
		}
	}

	// Acknowledgments are unreliable, so a stale one can arrive after a newer one.
	ClientSyncedSendIndex = FMath::Max(ClientSyncedSendIndex, SendIndex);
}

bool UCadenceInputReplicationComponent::IsLocallyControlled() const
{
	const APlayerController* PC = GetOwningPlayerController();
	return PC && PC->IsLocalController();
}

void UCadenceInputReplicationComponent::NotifyServerOfNewInputs_Implementation(const TArray<FVerseReplicatedActionInputs>& ActionInputs)
{
	const int32 ServerFrame = CadenceInputReplication_Internal::GetServerFrame(GetOwningPlayerController());
	// A component registered with VerseInput.RaiseInputsOnServerFrame off has no tick to raise a held input.
	const bool bCanHoldInput = InputFrameTick.IsTickFunctionRegistered();

	// A client never sends more than this; the rest of a send that does is a modified client or a mismatched setting.
	const int32 MaxInputsPerSend = FMath::Max(1, CadenceInputCVars::GMaxInputsPerSend);
	int32 InputBudget = MaxInputsPerSend;

	const uint64 PreviousSendIndex = ServerSendIndex;
	for (const FVerseReplicatedActionInputs& ActionInput : ActionInputs)
	{
		for (int32 Index = 0; Index < ActionInput.Inputs.Num() && Index < InputBudget; ++Index)
		{
			ServerSendIndex = FMath::Max(ServerSendIndex, ActionInput.Inputs[Index].SendIndex);
		}
		InputBudget -= ActionInput.Inputs.Num();
	}
	UE_CLOGF(InputBudget < 0, LogCadenceInput, Warning, "[Server] Send of %d inputs from %ls exceeds VerseInput.MaxInputsPerSend %d; ignoring the rest", MaxInputsPerSend - InputBudget, *GetNameSafe(GetOwner()), MaxInputsPerSend);
	InputBudget = MaxInputsPerSend;

	const uint64 CurrentSendIndex = ServerSendIndex;
	ICadenceInputScheduler* Scheduler = CadenceInputReplication_Internal::FindInputScheduler(GetWorld());
	const APlayerState* PlayerState = GetOwningPlayerState();
	for (const FVerseReplicatedActionInputs& ActionInput : ActionInputs)
	{
		const UInputAction* InputAction = ActionInput.InputAction;
		for (const FVerseReplicatedInputEntry& Input : ActionInput.Inputs)
		{
			if (--InputBudget < 0)
			{
				break;
			}

			// A send repeats the client's recent inputs. Each is accepted the first time it arrives.
			if (Input.SendIndex <= PreviousSendIndex)
			{
				continue;
			}

			// A scheduler such as Cadence holds the input to its server frame and fraction and raises it through this component.
			if (Scheduler != nullptr && PlayerState != nullptr && InputAction != nullptr && Scheduler->ScheduleOwnerInput(*PlayerState, *InputAction, Input, *this))
			{
				continue;
			}
			UE_CLOGF(Input.SendIndex < CurrentSendIndex, LogCadenceInput, VeryVerbose, "[Server] Input recovered %ls SendIndex=%llu current=%llu stamp=%d", *GetNameSafe(InputAction), Input.SendIndex, CurrentSendIndex, Input.ServerFrame);

			// An input stamped for a frame this server has not reached waits for it. One stamped for a
			// frame already run, or carrying no frame, is raised now.
			if (ServerFrame != INDEX_NONE && bCanHoldInput && Input.ServerFrame >= ServerFrame)
			{
				UE_LOGF(LogCadenceInput, VeryVerbose, "[Server] Input pending %ls stamp=%d current=%d", *GetNameSafe(InputAction), Input.ServerFrame, ServerFrame);

				// A stamp is held no further ahead of the server than the physics history covers.
				FVerseReplicatedInputEntry Pending = Input;
				const int32 LatestAllowedFrame = ServerFrame + UPhysicsSettings::Get()->GetPhysicsHistoryCount();
				if (Pending.ServerFrame > LatestAllowedFrame)
				{
					UE_LOGF(LogCadenceInput, Warning, "[Server] Input clamped %ls stamp=%d current=%d", *GetNameSafe(InputAction), Input.ServerFrame, ServerFrame);
					Pending.ServerFrame = LatestAllowedFrame;
				}

				// Kept in stamp order, and after the inputs already stamped for that frame.
				const int32 Slot = Algo::UpperBoundBy(PendingInputs, Pending.ServerFrame, &CadenceInputReplication_Internal::GetPendingInputFrame);
				LLM_SCOPE_BYTAG(Cadence_Input);
				PendingInputs.EmplaceAt(Slot, TObjectKey<UInputAction>(InputAction), MoveTemp(Pending));
				continue;
			}

			UE_LOGF(LogCadenceInput, VeryVerbose, "[Server] Input raised on arrival %ls stamp=%d current=%d pid=%d event=%d value=%ls", *GetNameSafe(InputAction), Input.ServerFrame, ServerFrame,
				CadenceInputReplication_Internal::GetOwnerPlayerId(*this), static_cast<int32>(Input.TriggerEvent), *Input.InputValue.ToString());
			TGuardValue<int32> RaisingFrameGuard(CadenceInputReplication_Internal::GRaisingInputServerFrame, Input.ServerFrame);
			InputMappingActionTriggered(InputAction, Input.InputValue, Input.TriggerEvent, Input.ElapsedTime);
		}
	}

	// A player cannot queue up more held inputs than this; the oldest are raised late rather than kept.
	const int32 MaxPendingInputs = FMath::Max(1, CadenceInputCVars::GMaxPendingInputs);
	if (PendingInputs.Num() > MaxPendingInputs)
	{
		const int32 Excess = PendingInputs.Num() - MaxPendingInputs;
		UE_LOGF(LogCadenceInput, Warning, "[Server] %d inputs pending for %ls exceed VerseInput.MaxPendingInputs %d; raising the oldest %d now", PendingInputs.Num(), *GetNameSafe(GetOwner()), MaxPendingInputs, Excess);
		for (int32 Index = 0; Index < Excess; ++Index)
		{
			const FVerseReplicatedInputEntry& Input = PendingInputs[Index].Value;
			if (const UInputAction* InputAction = PendingInputs[Index].Key.ResolveObjectPtr())
			{
				TGuardValue<int32> RaisingFrameGuard(CadenceInputReplication_Internal::GRaisingInputServerFrame, Input.ServerFrame);
				InputMappingActionTriggered(InputAction, Input.InputValue, Input.TriggerEvent, Input.ElapsedTime);
			}
		}
		PendingInputs.RemoveAt(0, Excess, EAllowShrinking::No);
	}

	// Acknowledged even when nothing was new: a send of only repeats means the client missed an earlier acknowledgment.
	if (ServerSendIndex != 0)
	{
		ClientAcknowledgeInputs(ServerSendIndex);
	}
}

void UCadenceInputReplicationComponent::Server_RaiseInputsForFrame()
{
	const int32 ServerFrame = CadenceInputReplication_Internal::GetServerFrame(GetOwningPlayerController());

	// Every input at or behind the current frame is due. With no frame set, all of them are.
	const int32 DueCount = ServerFrame != INDEX_NONE
		? Algo::UpperBoundBy(PendingInputs, ServerFrame, &CadenceInputReplication_Internal::GetPendingInputFrame)
		: PendingInputs.Num();

	for (int32 Index = 0; Index < DueCount; ++Index)
	{
		const FVerseReplicatedInputEntry& Input = PendingInputs[Index].Value;
		if (const UInputAction* InputAction = PendingInputs[Index].Key.ResolveObjectPtr())
		{
			UE_LOGF(LogCadenceInput, VeryVerbose, "[Server] Input raised %ls stamp=%d current=%d pid=%d event=%d value=%ls", *GetNameSafe(InputAction), Input.ServerFrame, ServerFrame,
				CadenceInputReplication_Internal::GetOwnerPlayerId(*this), static_cast<int32>(Input.TriggerEvent), *Input.InputValue.ToString());
			TGuardValue<int32> RaisingFrameGuard(CadenceInputReplication_Internal::GRaisingInputServerFrame, Input.ServerFrame);
			InputMappingActionTriggered(InputAction, Input.InputValue, Input.TriggerEvent, Input.ElapsedTime);
		}
		else
		{
			UE_LOGF(LogCadenceInput, Warning, "[Server] Input dropped stamp=%d current=%d", Input.ServerFrame, ServerFrame);
		}
	}

	if (DueCount > 0)
	{
		PendingInputs.RemoveAt(0, DueCount, EAllowShrinking::No);
	}
}

void UCadenceInputReplicationComponent::RaiseScheduledInput(const UInputAction* InputAction, const FVector& InputValue, const ETriggerEvent TriggerEvent, const float ElapsedTime, const int32 InputServerFrame)
{
	UE_LOGF(LogCadenceInput, VeryVerbose, "[Server] Input raised by the scheduler %ls pid=%d event=%d value=%ls", *GetNameSafe(InputAction),
		CadenceInputReplication_Internal::GetOwnerPlayerId(*this), static_cast<int32>(TriggerEvent), *InputValue.ToString());
	TGuardValue<bool> ForwardGuard(bScheduledRaise, true);
	TGuardValue<int32> RaisingFrameGuard(CadenceInputReplication_Internal::GRaisingInputServerFrame, InputServerFrame);
	InputMappingActionTriggered(InputAction, InputValue, TriggerEvent, ElapsedTime);
}

void UCadenceInputReplicationComponent::Server_ForwardOwnerInput(const UInputAction* InputAction, const FVerseReplicatedInputEntry& Input)
{
	Server_QueueSimulatedProxyInput(InputAction, Input.InputValue, Input.TriggerEvent, Input.ElapsedTime, Input.ServerFrame, Input.ServerFrameFraction);
}

void UCadenceInputReplicationComponent::Server_PatchOwnerInput(const UInputAction* InputAction, const FVerseReplicatedInputEntry& Input)
{
	/** A client calling this would run the client RPC on itself: only the authority corrects the owner. */
	const AActor* MyOwner = GetOwner();
	if (IsValid(InputAction) && MyOwner != nullptr && MyOwner->HasAuthority() && GetNetMode() != NM_Standalone)
	{
		ClientReceiveOwnerInputPatch(InputAction, Input);
	}
}

void UCadenceInputReplicationComponent::ClientReceiveOwnerInputPatch_Implementation(const UInputAction* InputAction, const FVerseReplicatedInputEntry& Input)
{
	/** The owning client's record is the one patched; a listen host's own input was never scheduled. */
	const APlayerState* PlayerState = GetOwningPlayerState();
	ICadenceInputScheduler* Scheduler = CadenceInputReplication_Internal::FindInputScheduler(GetWorld());
	if (Scheduler == nullptr || PlayerState == nullptr || InputAction == nullptr || !IsOwnedByLocalPlayer())
	{
		return;
	}
	Scheduler->PatchOwnerInput(*PlayerState, *InputAction, Input);
}

bool UCadenceInputReplicationComponent::HasInputLocallyAvailable() const
{
	return GetNetMode() != NM_DedicatedServer && GetOwningPlayerController() != nullptr;
}
void UCadenceInputReplicationComponent::RegisterComponentTickFunctions(bool bRegister)
{
	Super::RegisterComponentTickFunctions(bRegister);

	if (bRegister)
	{
		AActor* MyOwner = GetOwner();
		if (ShouldRaiseInputsOnServerFrame() && MyOwner && MyOwner->HasAuthority() && SetupActorComponentTickFunction(&InputFrameTick))
		{
			InputFrameTick.Target = this;
		}
	}
	else
	{
		if (InputFrameTick.IsTickFunctionRegistered())
		{
			InputFrameTick.UnRegisterTickFunction();
		}

		// In case of seamless travel, server frames belong to the world the component leaves, so no stamp, queued input
		// or unacknowledged input carries over. The send counters stay paired with the server's, which also survives.
		LastStampedServerFrame = INDEX_NONE;
		PendingInputs.Empty();
		ClientAggregatedInputMap.Reset();
		ClientSyncedSendIndex = ClientSendCounter;
		ServerForwardedInputs.Reset();
		ServerRepeatedForwards.Reset();
		ServerQueuedSimulatedProxyInputs.Reset();
		SimulatedProxyReceivedInputs.Reset();
		SimulatedProxyInputs.Reset();
		SimulatedProxyForwardMarks.Reset();
	}
}
