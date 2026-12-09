// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CadenceInputReplicatedInputEntry.h"
#include "Components/ActorComponent.h"
#include "Containers/Map.h"
#include "UObject/ObjectKey.h"

#include "CadenceInputReplicationComponent.generated.h"

#define UE_API CADENCEINPUT_API

class APlayerController;
class APlayerState;
class UCadenceInputReplicationComponent;
class UWorld;

/**
 * Server tick that raises the pending client predicted inputs when the server has reached the stored server frame.
 * The component registers it in TG_PrePhysics; a subclass makes it a prerequisite of whatever reads the inputs, such as the owning player controller's tick.
 */
USTRUCT()
struct FCadenceInputFrameTickFunction : public FTickFunction
{
	GENERATED_BODY()

	TWeakObjectPtr<UCadenceInputReplicationComponent> Target;

	UE_API virtual void ExecuteTick(float DeltaTime, ELevelTick TickType, ENamedThreads::Type CurrentThread, const FGraphEventRef& CompletionGraphEvent) override;
	UE_API virtual FString DiagnosticMessage() override;
};

template<>
struct TStructOpsTypeTraits<FCadenceInputFrameTickFunction> : public TStructOpsTypeTraitsBase2<FCadenceInputFrameTickFunction>
{
	enum
	{
		WithCopy = false
	};
};

/**
 * Raises other players' forwarded input at the server frame it was raised on, not when it arrives, and again when that
 * frame is resimulated. Cadence implements it. A world registers one with UCadenceInputReplicationComponent::SetInputScheduler.
 */
class ICadenceInputScheduler
{
public:
	virtual ~ICadenceInputScheduler() = default;

	/** Takes one input that the server forwarded for Source. Returns false to leave it to the component, which raises it when it arrives. */
	virtual bool ScheduleRemoteInput(const APlayerState& Source, const UInputAction& InputAction, const FVerseReplicatedInputEntry& Input) = 0;

	/** Client: where in its physics step the frame now taking input began, for the entry's stamp. Returns false when unknown. */
	virtual bool GetLocalInputStepFraction(const UWorld& World, float& OutFraction) { return false; }

	/** Server: takes one of the owner's inputs to raise through Raiser at its server frame and fraction. Returns false to leave it to the component. */
	virtual bool ScheduleOwnerInput(const APlayerState& Source, const UInputAction& InputAction, const FVerseReplicatedInputEntry& Input, UCadenceInputReplicationComponent& Raiser) { return false; }

	/** Client: the server changed or rejected one of the local player's inputs; Input is what it applies at the frame it stamped, and a rejection keeps the owner's event with a zero value and EVerseForwardedInputFlags::SilentRelease set. */
	virtual void PatchOwnerInput(const APlayerState& Source, const UInputAction& InputAction, const FVerseReplicatedInputEntry& Input) {}
};

/**
 * Carries one player's input between machines: the owning client sends each input stamped with the server frame it
 * acted on, the server raises it on that frame, and the server forwards what it raised to the clients that do not
 * control the player, which raise it for their copy. A subclass raises the input to its listeners
 * (InputMappingActionTriggered) and drives the component tick.
 */
UCLASS(Abstract, MinimalAPI)
class UCadenceInputReplicationComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UE_API UCadenceInputReplicationComponent();

	/**
	 * The player controller of the player this component serves: the owner itself, or the controller that owns the
	 * owning PlayerState. Null where that controller does not exist, such as for another player on a client.
	 */
	UE_API APlayerController* GetOwningPlayerController() const;

	/** The PlayerState of the player this component serves. Null until the controller's PlayerState is set. */
	UE_API APlayerState* GetOwningPlayerState() const;

	/**
	 * True when this component serves the player controlled on this machine. False on the server for a remote player,
	 * and on a client for every other player.
	 */
	UE_API bool IsLocallyControlled() const;

	/**
	 * True on a client for a player controlled elsewhere. This copy raises the inputs the server forwards for the player
	 * (see MulticastSimulatedProxyInputs), and keeps raising the last one while nothing new arrives.
	 */
	UE_API bool IsSimulatedProxyCopy() const;

	/** How many inputs this simulated proxy copy has raised, received and extrapolated alike. Zero elsewhere. */
	uint32 GetSimulatedProxyRaisedInputCount() const { return SimulatedProxyRaisedInputCount; }

	/** VerseInput.RaiseInputsOnServerFrame: whether clients stamp their inputs with a server frame and the server raises them on it. */
	static UE_API bool ShouldRaiseInputsOnServerFrame();

	/** VerseInput.QuantizeInput: whether the owning client's Cadence player input rounds the value and hold times of each action Verse binds before its action-level triggers and listeners read them; mapping-level triggers read the mapping's value. */
	static UE_API bool ShouldQuantizeInput();

	/** An action value as the owning client's input stack hands it to every reader under VerseInput.QuantizeInput (VerseInput.QuantizeValueSteps per unit). */
	static UE_API FVector QuantizeInputValue(const FVector& Value);

	/** A hold time as the owning client's input stack hands it to every reader under VerseInput.QuantizeInput (VerseInput.QuantizeHoldTimeSteps per second). */
	static UE_API float QuantizeHoldTime(float ElapsedTime);

	/**
	 * Server, game thread: the server frame the input whose listeners run now is raised for; INDEX_NONE outside such a raise or for an input with no stamp.
	 * It is the input's stamp: the owning client's stamp, or the frame the server clamped it to or the scheduler held it to. It is not the current frame.
	 * An input that arrives late, or that the server raises before its stamp, has a stamp other than the current frame. A listener that schedules work clamps it.
	 */
	static UE_API int32 GetRaisingInputServerFrame();

	/** Sets the scheduler of World's simulated proxy input, or clears it with null. */
	static UE_API void SetInputScheduler(const UWorld* World, ICadenceInputScheduler* Scheduler);

	/**
	 * Server: raises one of this player's inputs that the scheduler held to its instant, to this server's listeners only; the proxies got the owner's entry when the scheduler accepted it.
	 * InputServerFrame is the server frame the input is raised for, which GetRaisingInputServerFrame returns during the raise.
	 */
	UE_API void RaiseScheduledInput(const UInputAction* InputAction, const FVector& InputValue, ETriggerEvent TriggerEvent, float ElapsedTime, int32 InputServerFrame = INDEX_NONE);

	/** Server: forwards one of this player's entries to the other clients as the owner sent it, with its server frame and step fraction, when the scheduler accepts it. */
	UE_API void Server_ForwardOwnerInput(const UInputAction* InputAction, const FVerseReplicatedInputEntry& Input);

	/** Server: tells the owning client what the scheduler accepted for one of its entries where that differs from what it sent, so the owner's prediction follows the server. */
	UE_API void Server_PatchOwnerInput(const UInputAction* InputAction, const FVerseReplicatedInputEntry& Input);

protected:
	//~ Begin UActorComponent interface
	UE_API virtual void RegisterComponentTickFunctions(bool bRegister) override;
	//~ End UActorComponent interface

	/** Raises one input event of this component's player to its listeners: the server's raise, a simulated proxy's raise, or the owner's own. */
	virtual void InputMappingActionTriggered(const UInputAction* InputAction, const FVector InputValue, ETriggerEvent TriggerEvent, float ElapsedTime) PURE_VIRTUAL(UCadenceInputReplicationComponent::InputMappingActionTriggered, );

	/** Paces the component tick; called when there is input to forward or raise this frame. */
	virtual void UpdateTickInterval() {}

	/** Server: true while Cadence raises a scheduled input to this player's listeners, when the forward hook stays silent. */
	bool bScheduledRaise = false;

	/**
	* Returns true if this machine is not a dedicated server and has the owning player controller. A client has only its
	* own player's controller; a listen server has every player's, so use IsLocallyControlled for "this player's input".
	*/
	UE_API bool HasInputLocallyAvailable() const;

	/**
	* An RPC which is called on the client that sends data to the server about which input events have occurred.
	*/
	UFUNCTION(Unreliable, Server)
	UE_API void NotifyServerOfNewInputs(const TArray<FVerseReplicatedActionInputs>& ActionInputs);

	/**
	* An RPC which is called on the server after each client send, with the latest SendIndex the server has accepted.
	* The client stops resending the inputs at or below it. A lost acknowledgment only delays this, because the next send is acknowledged too.
	*/
	UFUNCTION(Unreliable, Client)
	UE_API void ClientAcknowledgeInputs(uint64 SendIndex);

	/** An RPC the server sends to the owning client with one of its inputs as the scheduler accepted it, where that differs from what the client sent; the scheduler patches the client's record and replays from it. Reliable: it is sent once, on a change or a rejection, and a lost one would leave the owner's prediction standing. */
	UFUNCTION(Reliable, Client)
	UE_API void ClientReceiveOwnerInputPatch(const UInputAction* InputAction, const FVerseReplicatedInputEntry& Input);

	/**
	 * An RPC the server sends after a frame in which it raised inputs for this player, carrying the ones worth forwarding
	 * (see Server_QueueSimulatedProxyInput). Each client that does not control the player raises them for its copy, so
	 * Verse <predicts> code there sees the player's input without a server round trip. The owning client and the
	 * server already raised them and ignore it.
	 */
	UFUNCTION(Unreliable, NetMulticast)
	UE_API void MulticastSimulatedProxyInputs(const TArray<FVerseReplicatedActionInputs>& ActionInputs);

	// Server: whether this component forwards the player's inputs: verse.input.simproxy.Forward is on, it lives on a
	// PlayerState (which every client has), and the game has clients other than the owner.
	UE_API bool Server_ShouldForwardToSimulatedProxies() const;
	// Server: records an input raised for the player and, when it changes the forwarded state or the heartbeat is due,
	// queues it for the next MulticastSimulatedProxyInputs.
	UE_API void Server_QueueSimulatedProxyInput(const UInputAction* InputAction, const FVector& InputValue, ETriggerEvent TriggerEvent, float ElapsedTime);
	// Server: the same for an input the owner stamped: forwarded at the owner's server frame and step fraction instead of this frame.
	UE_API void Server_QueueSimulatedProxyInput(const UInputAction* InputAction, const FVector& InputValue, ETriggerEvent TriggerEvent, float ElapsedTime, int32 ServerFrame, uint8 ServerFrameFraction);
	// Server: queues one forward for the next MulticastSimulatedProxyInputs and returns the queued entry.
	const FVerseReplicatedInputEntry& Server_QueueSimulatedProxyInputEntry(const UInputAction* InputAction, const FVector& InputValue, ETriggerEvent TriggerEvent, float ElapsedTime, int32 ServerFrame, uint8 ServerFrameFraction, uint64 SendIndex, EVerseForwardedInputFlags Flags);
	// Server: repeats recent releases and edges at the heartbeat, then sends the frame's queued inputs.
	UE_API void Server_SendSimulatedProxyInputs();
	// Server: forwards a Completed for every input the simulated proxies still hold, and sends at once. For a reset that
	// ends the player's input without the client's own Completed ever arriving.
	UE_API void Server_ReleaseSimulatedProxyInputs();

	// Simulated proxy copy: raises the inputs the RPC received since the last tick, in arrival order.
	UE_API void SimulatedProxy_ApplyReceivedInputs();
	// Simulated proxy copy: raises a forwarded input and remembers it as the player's current input for the action.
	void SimulatedProxy_ApplyInput(const UInputAction* InputAction, const FVerseReplicatedInputEntry& Input);
	// Simulated proxy copy: raises the held inputs that received nothing this frame at their last value, and releases the
	// ones that are stale past verse.input.simproxy.ReleaseSeconds.
	UE_API void SimulatedProxy_ExtrapolateInputs();
	// True while the copy extrapolates a held input or has received inputs its tick has not raised yet: the frames it must tick.
	UE_API bool HasActiveSimulatedProxyInput() const;
	// True when a player controller on this machine has the owning PlayerState, before GetOwningPlayerController knows it.
	bool IsOwnedByLocalPlayer() const;

	// Client inputs are aggregated and sent periodically to avoid overloading the network.
	UE_API void ClientAddAggregatedInput(const UInputAction* InputAction, const FVector InputValue, const ETriggerEvent TriggerEvent, const float ElapsedTime);
	UE_API void ClientSendAggregatedInput();

	// Drops the oldest unacknowledged inputs, edge inputs last, until at most MaxInputs remain.
	void ClientTrimInputsToBudget(int32 MaxInputs);

	// Raises every pending input whose frame the server has reached. Called by the input frame tick.
	void Server_RaiseInputsForFrame();

#if WITH_DEV_AUTOMATION_TESTS
public:
	// Counts one more client send and returns its SendIndex, for tests that call NotifyServerOfNewInputs directly.
	uint64 AdvanceClientSendCounter() { return ++ClientSendCounter; }

	// Defined by the VerseInputTests plugin; gives its specs access to the send, acknowledgment and hold state.
	friend struct FVerseInputTestAccess;

protected:
#endif

	// The client's inputs per input action: those not yet sent, and those sent that the server has not acknowledged,
	// which every send repeats until VerseInput.InputResendSeconds or VerseInput.MaxInputsPerSend drops them.
	TMap<TObjectKey<UInputAction>, TArray<FVerseReplicatedInputEntry>> ClientAggregatedInputMap;

	// How many sends the client has made.
	uint64 ClientSendCounter = 0;

	// The latest send the server acknowledged. Inputs at or below it are no longer repeated.
	uint64 ClientSyncedSendIndex = 0;

	// The latest server frame the client stamped on an input.
	int32 LastStampedServerFrame = INDEX_NONE;

	// The latest SendIndex the server has accepted. Inputs at or below it are repeats.
	uint64 ServerSendIndex = 0;

	// Inputs stamped for a frame the server has not reached, sorted by frame. Same-frame inputs keep arrival order.
	TArray<TPair<TObjectKey<UInputAction>, FVerseReplicatedInputEntry>> PendingInputs;

	// Server: the last input forwarded to the simulated proxies for each active action. Only a change, an edge event or
	// a due heartbeat is forwarded; the proxies hold the rest.
	struct FServerForwardedInput
	{
		FVector InputValue = FVector::ZeroVector;
		ETriggerEvent TriggerEvent = ETriggerEvent::None;
		float ElapsedTime = 0.0f;
		double TimeSeconds = 0.0;
		// The server frame the forward was raised on, or the owner's own frame and step fraction when the scheduler forwards the owner's entry. A repeated release keeps the first's.
		int32 ServerFrame = INDEX_NONE;
		uint8 ServerFrameFraction = 0;
		// The forward's index (see ServerForwardSendIndex); a repeated release keeps the index of the first.
		uint64 SendIndex = 0;
		// The flags the last forward carried; a repeated release keeps the first's.
		EVerseForwardedInputFlags ForwardFlags = EVerseForwardedInputFlags::None;
		// The owner's stream of this phase: when it last raised it, how many times in a row within the stream gap, and
		// whether that makes it streaming now and as last forwarded (a change is forwarded at once).
		double LastRaiseTimeSeconds = 0.0;
		ETriggerEvent LastRaisePhase = ETriggerEvent::None;
		int32 StreamRaiseCount = 0;
		bool bStreaming = false;
		bool bForwardedStreaming = false;
		// Whether the activation began with a Started, and whether it is a held input (begun with a Started, or streaming),
		// which a reset or a lost owner releases; a lone one-shot is forgotten instead.
		bool bBeganWithStarted = false;
		bool bHeld = false;
		// For a release: how many more heartbeats repeat it before the input is forgotten.
		int32 ReleaseResendsLeft = 0;
	};
	TMap<TObjectKey<UInputAction>, FServerForwardedInput> ServerForwardedInputs;

	// Server: forwards that are not releases and not streaming, which the next heartbeats repeat unchanged
	// (verse.input.simproxy.RepeatEdges). A release is repeated from its record in ServerForwardedInputs instead.
	struct FServerRepeatedForward
	{
		TObjectKey<UInputAction> InputAction;
		FVerseReplicatedInputEntry Entry;
		double TimeSeconds = 0.0;
		int32 RepeatsLeft = 0;
	};
	TArray<FServerRepeatedForward> ServerRepeatedForwards;

	// Server: counts the forwards, so a proxy can order them and apply a repeated release once.
	uint64 ServerForwardSendIndex = 0;

	// Server: turns a forwarded input into a release the next heartbeats repeat, and queues the first Completed.
	UE_API void Server_ForwardRelease(const UInputAction* InputAction, FServerForwardedInput& Forwarded, double Now);

	// Server: the inputs raised this frame that the next MulticastSimulatedProxyInputs carries.
	UPROPERTY(Transient)
	TArray<FVerseReplicatedActionInputs> ServerQueuedSimulatedProxyInputs;

	// Simulated proxy copy: forwarded inputs received since the last tick, raised by it (see MulticastSimulatedProxyInputs).
	UPROPERTY(Transient)
	TArray<FVerseReplicatedActionInputs> SimulatedProxyReceivedInputs;

	// Simulated proxy copy: the player's current input per action, from the last forwarded input. Gone once released.
	struct FSimulatedProxyInput
	{
		FVector InputValue = FVector::ZeroVector;
		ETriggerEvent TriggerEvent = ETriggerEvent::None;
		float ElapsedTime = 0.0f;
		double ReceivedTimeSeconds = 0.0;
		// The value last raised for the action, received or extrapolated, for debugging.
		FVector LastRaisedValue = FVector::ZeroVector;
		// The client's upcoming server frame when the action was last raised; extrapolation raises once per server frame.
		int32 LastRaisedServerFrame = INDEX_NONE;
		// Whether the server marked the last input as streaming (EVerseForwardedInputFlags::Streaming): a held input this
		// copy keeps raising while nothing new arrives. Anything else waits for its release, or is a one-shot.
		bool bStreaming = false;
		// Set by an arriving input and cleared by the frame's extrapolation, which skips the action.
		bool bReceivedThisFrame = false;
		// Whether this activation began with a Started. One that did waits for its release however long it is silent;
		// a lone Triggered is a one-shot, forgotten once a repeat can no longer continue it.
		bool bBeganWithStarted = false;
		// Ongoing and Triggered inputs received since the activation began. An input forwarded twice is held, and is
		// extrapolated; a lone Triggered is a one-shot, such as a Pressed trigger, and is not.
		int32 HeldEventCount = 0;
	};
	TMap<TObjectKey<UInputAction>, FSimulatedProxyInput> SimulatedProxyInputs;

	// Simulated proxy copy: what it last applied for an action, kept after the input is gone.
	struct FSimulatedProxyForwardMark
	{
		// The index of the last forward applied; an older or repeated one is ignored.
		uint64 LastAppliedSendIndex = 0;
		// Whether this copy ended the last activation itself, so that the server's release of it, if one follows, is swallowed.
		bool bEndedByProxy = false;
	};
	TMap<TObjectKey<UInputAction>, FSimulatedProxyForwardMark> SimulatedProxyForwardMarks;
	uint32 SimulatedProxyRaisedInputCount = 0;

	// Simulated proxy copy: the upcoming server frame last seen, and whether it has been seen to advance, which is what
	// lets extrapolation pace itself to it rather than to the client frame.
	int32 SimulatedProxyLastServerFrame = INDEX_NONE;
	bool bSimulatedProxyServerFrameAdvances = false;

	UPROPERTY()
	FCadenceInputFrameTickFunction InputFrameTick;

	friend struct FCadenceInputFrameTickFunction;
};

#undef UE_API
