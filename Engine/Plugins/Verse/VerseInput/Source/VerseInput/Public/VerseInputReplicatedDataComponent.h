// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CadenceInputReplicationComponent.h"
#include "Containers/Map.h"
#include "EnhancedInputComponent.h"
#include "Input.available_input_devices.gen.h"
#include "Input.screen_orientation.gen.h"
#include "UObject/ObjectKey.h"
#include "VerseInputReplicatedBindingData.h"
#include "VerseInputEventsBase.h"
#include "VerseInputBoundInputActionData.h"
#include "VerseValue.h"

#include "VerseInputReplicatedDataComponent.generated.h"

#define UE_API VERSEINPUT_API

struct FInputActionInstance;
struct FInputDeviceId;
struct FPlatformUserId;
class APlayerController;
class IPlugin;
class UEnhancedInputLocalPlayerSubsystem;
class ULocalPlayer;
class UInputMappingContext;
class UVerseReplicatedInputDataComponent;
enum class ECommonInputType : uint8;
enum class EInputDeviceConnectionState : uint8;

/**
 * Struct used for ServerSetAvailableInputDevices RPC. Mirrors verse::available_input_devices field-for-field;
 * the server-side RPC handler copies straight across into the Verse runtime representation.
 */
USTRUCT()
struct FVerseAvailableInputDevices
{
	GENERATED_BODY()

	UPROPERTY()
	bool Gamepad = false;
	UPROPERTY()
	bool Keyboard = false;
	UPROPERTY()
	bool Mouse = false;
	UPROPERTY()
	bool Touch = false;

	bool operator==(const FVerseAvailableInputDevices& Other) const
	{
		return Gamepad  == Other.Gamepad
			&& Keyboard == Other.Keyboard
			&& Mouse    == Other.Mouse
			&& Touch    == Other.Touch;
	}
};

namespace verse
{
	class player;

	// C++ binding for the Verse `available_input_devices` struct declared in PlayerInput.native.verse.
	struct available_input_devices
	{
		AVAILABLE_INPUT_DEVICES_BODY()
		bool Gamepad = false;
		bool Keyboard = false;
		bool Mouse = false;
		bool Touch = false;
	};
}

DECLARE_MULTICAST_DELEGATE_OneParam(FOnVerseMappingContextChanged, const UInputMappingContext*)
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnVersePlayerInputCreated, const APlayerController*, UVerseReplicatedInputDataComponent*)

/** One input event of the player a UVerseReplicatedInputDataComponent serves: raised on the server from any source, or executed by the owning client in a forward frame. */
DECLARE_MULTICAST_DELEGATE_FiveParams(FOnVerseInputRaised, UVerseReplicatedInputDataComponent& /*Component*/, const UInputAction* /*Action*/, const FVector& /*Value*/, ETriggerEvent /*TriggerEvent*/, float /*ElapsedTime*/)

/**
* Component responsible for the replication of input data from the client to the server so that Verse code can respond to player input.
* The replication itself is UCadenceInputReplicationComponent's; this component raises the input to Verse.
*
* Verse code only executes on the server (until <predicts>) so there will be noticeable network latency when using input in Verse.
*/
UCLASS(Abstract, MinimalAPI)
class UVerseReplicatedInputDataComponent : public UCadenceInputReplicationComponent
{
	GENERATED_BODY()

public:
	UE_API UVerseReplicatedInputDataComponent();

	/** Client: signal this component's player with one input event another system delivered, such as another player's fanned-out input or the local player's recorded input in a resimulation; never sent to the server. */
	UE_API void Client_SignalExternallyDeliveredInput(const UInputAction* InputAction, const FVector& InputValue, ETriggerEvent TriggerEvent, float ElapsedTime);

	/** Server: every input event raised for a component's player, whatever delivered it, broadcast before it is signalled. */
	UE_API static FOnVerseInputRaised& OnServerInputRaised();

	/** Owning client: every input event the local player executed in a forward frame, after it was signalled locally; a resimulated frame does not fire it. */
	UE_API static FOnVerseInputRaised& OnClientInputExecuted();

protected:
	//~ Begin UActorComponent interface
	UE_API virtual void InitializeComponent() override;
	UE_API virtual void UninitializeComponent() override;
	UE_API virtual void OnRegister() override;
	UE_API virtual void RegisterComponentTickFunctions(bool bRegister) override;
	UE_API virtual void TickComponent(float DeltaTime, enum ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	//~ End UActorComponent interface

public:
	/**
	* Delegate fired when an IMC is added via Verse code.
	* 
	* Executes only on the client.
	*/
	inline FOnVerseMappingContextChanged& GetOnVerseMappingContextAdded() { return OnVerseMappingContextAdded; }

	/**
	* Delegate fired when an IMC is removed via Verse code.
	* 
	* Executes only on the client.
	*/
	inline FOnVerseMappingContextChanged& GetOnVerseMappingContextRemoved() { return OnVerseMappingContextRemoved; }

	/**
	* Delegate fired when an IMC added via Verse code becomes active, not on every add call.
	*
	* Executes only on the server.
	*/
	inline FOnVerseMappingContextChanged& GetOnServerMappingContextAdded() { return OnServerMappingContextAdded; }

	/**
	* Delegate fired when an IMC added via Verse code stops being active: its last hold is released,
	* or a reset clears it. Not fired for an IMC that was not active, nor when the component shuts down.
	*
	* Executes only on the server.
	*/
	inline FOnVerseMappingContextChanged& GetOnServerMappingContextRemoved() { return OnServerMappingContextRemoved; }

	/**
	* Returns an array of IMC objects which have been specifically added via Verse code.
	* 
	* Client only.
	*/
	const TArray<TObjectPtr<const UInputMappingContext>>& GetInputMappingContexts() const { return InputMappings; }

	/** Appends every component serving Controller's player, whether it is on the controller or on its PlayerState. */
	UE_API static void GetComponentsForController(const APlayerController* Controller, TArray<UVerseReplicatedInputDataComponent*>& OutComponents);

protected:

	/**
	* An RPC which is called from the Verse Code (on the server) and ran on the client when we want to add a mapping context
	* 
	* @param InputMapping	The IMC to add to the player.
	* @param Priority		The priority of which to add this IMC at. If -1, then the default value set in the CVar "VerseInput.InputMappingDefaultPriority" will be used.
	*/
	UFUNCTION(Reliable, Client)
	UE_API void AddMappingContextFromVerse(UInputMappingContext* InputMapping, const int32 Priority = -1);
	void ClientOnInputMappingAdded(const UInputMappingContext* InputMapping);

	/**
	* An RPC which is called from the verse code (on the server) and runs on the client when we want to remove a mapping context
	* 
	* @param InputMapping	The IMC to remove from the player.
	*/
	UFUNCTION(Reliable, Client)
	UE_API void RemoveMappingContextFromVerse(UInputMappingContext* InputMapping);
	void ClientOnInputMappingRemoved(const UInputMappingContext* InputMapping);

	/** The kind of hold on a Verse-added mapping. */
	enum class EMappingHold : uint8
	{
		// Taken by AddMapping and released by cancelling its handle.
		Handle,
		// Taken by the pre-existing AddInputMapping and released by RemoveInputMapping.
		Legacy,
	};

	/**
	 * Counts one more hold of the given kind on InputMapping. When this makes the mapping active,
	 * tells the client to add it and then broadcasts OnServerMappingContextAdded.
	 */
	void NotifyServerOfMappingContextAdd(UInputMappingContext* InputMapping, EMappingHold Hold);

	/**
	 * Releases one Handle hold, or every Legacy hold, on InputMapping. When this makes the mapping
	 * inactive, tells the client to remove it and then broadcasts OnServerMappingContextRemoved.
	 */
	void NotifyServerOfMappingContextRemove(UInputMappingContext* InputMapping, EMappingHold Hold);

	UVerseInputEventsBase* GetInputEventsNative(const UInputAction* InputAction);
	virtual UVerseInputEventsBase* GetInputEvents_Internal(const UInputAction* NativeInputAction) PURE_VIRTUAL(UVerseReplicatedInputDataComponent::GetInputEvents_Internal, return nullptr;);

public:
	/**
	 * Client-side lazy allocator: looks up an input_events instance for InputAction in
	 * InputEventMap; if absent, creates one (without going through Server_HandleInput-
	 * ActionEventBindingChange or VersePredicts().ServerAddEventTriggers — those are server-only).
	 *
	 * Used by the managed-object handler's ClientFindObjectWithID so that when the predicts
	 * runtime asks "do you have an event-set object for this action?", we materialize a matching
	 * client-side instance the runtime can populate with <predicts> event fields.
	 *
	 * Returns nullptr if the concrete subclass cannot allocate one (e.g. unknown ValueType).
	 */
	UE_API UVerseInputEventsBase* GetOrCreateInputEventsForClient(const UInputAction* InputAction);

protected:
	// Default: no client allocation (returns nullptr). The deprecated `player_input_vni_alt`
	// subclass intentionally doesn't override this. The modern `verse::player_input` overrides
	// this to allocate a (now <predicts>-enabled) `input_events`.
	virtual UVerseInputEventsBase* AllocateInputEvents_Client(const UInputAction* InputAction) { return nullptr; }

	/**
	 * Routes a native input event to Scene Graph input subscribers. Overridden by verse::player_input;
	 * the base is a no-op. Returns true if a subscriber consumed the event; the caller then skips the
	 * input_events delegates, which run after all subscribers. Server-only.
	 */
	virtual bool DispatchSceneGraphInputEvent(verse::player* Player, const UInputAction* InputAction, const FVector& InputValue, ETriggerEvent TriggerEvent, float ElapsedTime) { return false; }

	/**
	 * Called from Server_RequestResetVerseInputState so verse::player_input can drop the Scene Graph
	 * mapping registry along with the mappings themselves. Subscriptions are left alone: they are not
	 * mappings, and simply receive nothing until a mapping is added again.
	 */
	virtual void ResetSceneGraphInputState() {}

	/**
	 * Called from ReleaseAssetsUnder so verse::player_input can drop the Scene Graph mapping handles
	 * for mappings under MountedAssetPath. Their holds are already gone, so nothing is released.
	 */
	virtual void ReleaseSceneGraphAssetsUnder(FStringView MountedAssetPath) {}

	/** True when Asset's package is under MountedAssetPath, such as "/SiegeWorks/". "/Foo/" never matches "/FooBar/". */
	static bool IsAssetUnderMountedPath(const UObject* Asset, FStringView MountedAssetPath);

	/** Bound to ISolarisModule::OnVersePluginDismounted. */
	void OnVersePluginDismounted(const IPlugin& Plugin);

	/**
	 * Follows the owning player controller, called every tick. When it changes, releases what was set up for the previous
	 * controller and sets up the new one: tick dependencies, OnVersePlayerInputCreated, and the local input component.
	 * On a client the component can replicate before the reference to its controller does, and a PlayerState can outlive
	 * its controller and get a new one on reconnect.
	 */
	void RefreshOwningController();

	/** Readies the server for the new client connection behind a replacement owning controller. */
	void Server_ResetForNewOwningController();

	/** Slows the tick while a client has no owning controller for this component; see OwningControllerPollSeconds. */
	UE_API virtual void UpdateTickInterval() override;

	void InitializeInputComponent();
	UE_API virtual void ShutdownInputComponent();

	/** Pops the local input component and drops the local input delegates, leaving the Verse mappings applied. */
	void Client_ReleaseLocalInput();

	/**
	 * Orders ticks around the owning player controller's tick: this component ticks after it, the server's InputFrameTick
	 * before it, and the Verse PrePhysics phase after it where its input is raised locally.
	 */
	void AddControllerTickDependencies();
	void RemoveControllerTickDependencies();

	/** The Enhanced Input subsystem of the local player this component serves, even after its controller is gone. */
	UEnhancedInputLocalPlayerSubsystem* GetLocalInputSubsystem() const;

	/** The Verse player this component serves. Null until the player's agent exists on this machine. */
	verse::player* ResolveVersePlayer() const;

	/**
	 * Called when the player's input method changes (e.g. switching from keyboard to gamepad).
	 * Converts the native input type to a Verse input method and notifies the server via RPC.
	 *
	 * Client only.
	 */
	void Client_OnInputTypeChanged(ECommonInputType NewInputType);

	/**
	 * RPC called on the client to notify the server of the player's preferred input method.
	 */
	UFUNCTION(Reliable, Server, WithValidation)
	UE_API void ServerSetPreferredInputMethod(uint8 NewMethod);

	/**
	 * Called on the server when a new preferred input method has been received from the client.
	 */
	virtual void Server_OnPreferredInputMethodReceived(uint8 NewMethod) {}

	/**
	 * RPC called on the client to notify the server of currently available input devices.
	 * Fired on component init and again whenever the set of usable devices changes
	 */
	UFUNCTION(Reliable, Server)
	UE_API void ServerSetAvailableInputDevices(const FVerseAvailableInputDevices& NewDevices);

	/**
	 * Called on the server when the client's available input devices have been received.
	 */
	virtual void Server_OnAvailableInputDevicesReceived(const FVerseAvailableInputDevices& NewDevices) {}

	void Client_RefreshAvailableInputDevices();

	/** Bound to IPlatformInputDeviceMapper::GetOnInputDeviceConnectionChange(); refreshes the device set. */
	void Client_OnInputDeviceConnectionChanged(EInputDeviceConnectionState NewConnectionState, FPlatformUserId UserId, FInputDeviceId DeviceId);

	/** Last set of devices the client reported to the server. Used to de-duplicate RPCs. Client-only. */
	FVerseAvailableInputDevices LastReportedDevices;

	/** Set when a device connection change arrives; consumed on the next tick. Client-only. */
	bool bAvailableInputDevicesDirty = false;

	/** Next time Client_ProcessTick re-checks keyboard/mouse attachment on consoles and mobile. Client-only. */
	double NextKeyboardMousePollTime = 0.0;

	/** Reads the portrait support Verse code currently requests; false when the subclass has no Verse-side screen-orientation surface. */
	virtual bool Server_TryReadSupportsPortrait(bool& bOutSupportsPortrait) const { return false; }

	/** Whether this subclass exposes a Verse-side screen-orientation surface. */
	virtual bool HasVerseScreenOrientationSurface() const { return false; }

	/** True only for a local player's component; the platform orientation is process-global, so a net-mode check alone passes remote players on a listen server. */
	bool HasLocalOrientationControl() const;

	/** Pushes the Verse-requested portrait support to the client when it changes. Polled per tick because a plain Verse var gives native code no write notification. Server only. */
	void Server_ProcessSupportsPortraitRequest();

	/** An RPC which is called from the server and runs on the client to apply the requested portrait support. */
	UFUNCTION(Reliable, Client)
	UE_API void ClientSetSupportsPortrait(bool bNewSupportsPortrait);

	/** Hands the requested portrait support to the platform and reports the orientation the device settles into. Client only. */
	void Client_ApplySupportsPortrait(bool bNewSupportsPortrait);

	/** RPC notifying the server of the orientation the client device settled into; travels as uint8 because VNI enums are not UENUMs. Validation rejects non-constants. */
	UFUNCTION(Reliable, Server, WithValidation)
	UE_API void ServerSetScreenOrientation(uint8 NewOrientation);

	/** Called on the server when a screen orientation report was accepted; NewOrientation is an Escreen_orientation value. */
	virtual void Server_OnScreenOrientationReceived(uint8 NewOrientation) {}

	/** Bound to FCoreDelegates::ApplicationReceivedScreenOrientationChangedNotificationDelegate. */
	void Client_OnScreenOrientationChanged(int32 NewDeviceOrientation);

	/** Reads the device's current orientation and reports it to the server if it changed. Client only. */
	void Client_RefreshScreenOrientation();

	/** Last portrait support pushed to the client. Seeded to the Verse-side default, so nothing is pushed until a creator opts in. Server-only. */
	bool bLastPushedSupportsPortrait = false;

	/** Last orientation the client reported to the server. Used to de-duplicate RPCs. Client-only. */
	Escreen_orientation LastReportedOrientation = Escreen_orientation::Landscape;

	/** Last orientation accepted from the client. The server decides what is new; a client cannot be trusted to. */
	Escreen_orientation LastAcceptedReportedOrientation = Escreen_orientation::Landscape;

	/** Handle for the platform orientation-changed delegate. Client-only. */
	FDelegateHandle ScreenOrientationChangedHandle;

	/** Handle for ISolarisModule::OnVersePluginDismounted, bound while the component is initialized. */
	FDelegateHandle VersePluginDismountedHandle;

	/**
	* This is the callback which we will bind any input action events to on the client to our UInputComponent.
	*/
	void Client_HandleInputEvent(const FInputActionInstance& Instance);

	//~ Begin UCadenceInputReplicationComponent interface
	UE_API virtual void InputMappingActionTriggered(const UInputAction* InputAction, const FVector InputValue, ETriggerEvent TriggerEvent, float ElapsedTime) override;
	//~ End UCadenceInputReplicationComponent interface

	FVerseValue MakeVerseValueForInput(verse::player* Player, const UInputAction* InputAction, const FVector& InputValue, const float ElapsedTime = -1.0f) const;

	/**
	 * Called when some verse code has modified its subscription to the given input action's event.
	 * 
	 * For example, when verse code first calls the "GetInputEvents" function for an input action, this will be called.
	 *
	 * This runs only on the server.
	 */
	UE_API void Server_HandleInputActionEventBindingChange(const UInputAction* ActionWithNewEvents);

	/**
	 * Processes the pending list of input actions who have had their bindings in verse code changed.
	 * 
	 * This runs only on the server.
	 */
	void Server_ProcessPendingInputActionBindingChanges();

	void Server_ProcessTick();
	void Client_ProcessTick();

public:

	// These functions will be called on the client when the desired bindings to an input action have changed in verse.
	void Client_NotifyRemoveBindingsToAction(const UInputAction* InputAction);
	void Client_NotifyBindingsChangedToAction(const UInputAction* InputAction, const ETriggerEvent TriggerEvents);

	/**
	 * @return An array of UInputAction's which have subscriptions in Verse code. 
	 */
	UFUNCTION(BlueprintCallable, BlueprintCosmetic, Category = "Verse Input", meta=(DisplayName="Get Input Actions Bound In Verse", ReturnDisplayName="Actions"))
	UE_API TArray<UInputAction*> Client_GetInputActionsBoundInVerse() const;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FVerseInputActionsBoundInVerseChanged);

	/**
	 * This delegate is fired on the client when we have been notified that the input actions bound to in verse have changed.
	 *
	 * This will only execute on the client!
	 */
	UPROPERTY(BlueprintAssignable, Category = "Verse Input")
	FVerseInputActionsBoundInVerseChanged OnVerseInputActionsBoundInVerseChanged;

	UE_API static FOnVersePlayerInputCreated& GetVersePlayerInputCreatedDelegate();

	/**
	 * Called on the server when we want to remove any verse-added IMC assets
	 * and clear any bindings on both the client and the server.
	 *
	 * This will reset the state of the server immediately, and trigger an RPC to notify the client
	 * to clear its bindings
	 *
	 * Calling this on the client will do nothing.
	 */
	UE_API void Server_RequestResetVerseInputState();

	/**
	 * Drops every reference this component keeps to input assets under MountedAssetPath (such as "/SiegeWorks/"),
	 * so a Verse plugin that unmounts can be garbage collected. Each machine releases its own state and the client
	 * is sent nothing. Server listeners hear each released mapping that was active removed, once. Verse code keeps
	 * its handles to released mappings; cancelling one afterwards does nothing.
	 */
	UE_API void ReleaseAssetsUnder(FStringView MountedAssetPath);

#if WITH_DEV_AUTOMATION_TESTS
	// Defined by the VerseInputTests plugin; gives its specs access to the Verse binding and mapping state.
	friend struct FVerseInputTestAccess;
#endif

	/** Overridden by verse::player_input to report whether it currently has any Scene Graph input subscribers. */
	virtual bool HasAnySceneGraphInputSubscribers() const { return false; }
	
protected:
	
	/**
	 * An RPC which is executed on the client that will remove any IMC assets which have been added from verse
	 * and unbind any listeners that are bound to enhanced input from verse.
	 */
	UFUNCTION(Reliable, Client)
	UE_API void ResetVerseInputState();

	/**
	 * Clears all server-side input event bindings and client-side binding handles.
	 * Empties the InputEventMap, InputActionBindingData, ActionsPendingBindingUpdate,
	 * ClientAggregatedInputMap, and removes any active binding handles from the InputComponent.
	 *
	 * Called automatically by ShutdownInputComponent. The data this function resets will only exist on the client,
	 * but it is safe to call on both the server and client.
	 */
	void Client_ResetInputBindings();

	/**
	 * Removes all Input Mapping Contexts that were added to the client via Verse code.
	 * Iterates InputMappings and removes each from the Enhanced Input subsystem.
	 *
	 * Client only (no-op on dedicated server). Called automatically by ShutdownInputComponent if "VerseInput.RemoveMappingsOnShutdownComp" is true.
	 */
	void Client_RemoveInputMappingContexts();

	void Client_HandleInputActionBindingChange(const UInputAction* Action, const ETriggerEvent Events);

	/**
	* Client only. Keeps track of IMC assets which have been added via Verse code.
	* An IMC is pushed to this array when Verse makes it active on the server, and removed when
	* nothing on the server holds it any more.
	*/
	UPROPERTY(Transient)
	TArray<TObjectPtr<const UInputMappingContext>> InputMappings;

	/**
	* Server-only count of holders per mapping context active via Verse, maintained by the
	* NotifyServerOfMappingContextAdd/Remove choke points. Each AddMapping handle and each
	* AddInputMapping call is one holder, and the mapping stays active until the last one is
	* released. RemoveInputMapping releases the AddInputMapping holders only; an AddMapping hold goes
	* only when its handle is cancelled. The client is only told on the inactive-to-active and
	* active-to-inactive edges. Also used to derive the binding mask for Scene Graph input subscribers,
	* which covers every action in every active mapping.
	*/
	UPROPERTY(Transient)
	TMap<TObjectPtr<const UInputMappingContext>, int32> ServerActiveMappings;

	/** Server only. How many of a mapping's ServerActiveMappings holders came from AddInputMapping. */
	UPROPERTY(Transient)
	TMap<TObjectPtr<const UInputMappingContext>, int32> ServerLegacyMappingHolds;

	/**
	* Client only. The priority each IMC was applied at when Verse removed it, so "AddInputMapping" restores it
	* instead of moving it to the Verse default and reordering it against contexts that share its keys.
	*/
	UPROPERTY(Transient)
	TMap<TObjectPtr<const UInputMappingContext>, int32> RemovedInputMappingPriorities;

	/**
	 * The actual input component that will get pushed to the owning Player Controller's input stack.
	 *
	 * DuplicateTransient because this should always be reset to the default value during any type of duplication (copy/paste, binary duplication, etc.)
	 *
	 * Client only.
	 */
	UPROPERTY(Transient, DuplicateTransient)
	TObjectPtr<UEnhancedInputComponent> InputComponent;

	/**
	 * A map of Input Actions to their associated Verse events (verse::input_events).
	 *
	 * This exists on the server and is not replicated. The map is cleared when ShutdownInputComponent is called
	 */
	UPROPERTY(Transient)
	TMap<TObjectPtr<const UInputAction>, TObjectPtr<UObject>> InputEventMap;

	/**
	 * A server only set of input actions who have had their "input_events" accessed in Verse code.
	 * On the next tick, we need to check these and process them to see if any new input events have been
	 * bound, or if the bindings to this input action can now be removed.
	 *
	 * @see Server_ProcessPendingInputActionBindingChanges
	 */
	UPROPERTY(Transient)
	TSet<TObjectPtr<const UInputAction>> ActionsPendingBindingUpdate;

	// Server: per action, the trigger events the owner reports only so they can be forwarded (the release of an action
	// Verse listens to without subscribing to its release). Nothing on the server raises them.
	TMap<TObjectKey<UInputAction>, ETriggerEvent> ServerForwardOnlyEvents;

	/**
	 * Data about what input events should be bound on the client for a given input action.
	 *
	 * Depending on the entries in this array, the client will bind/unbind to specific ETriggerEvents
	 * on the associated UInputAction.
	 */
	UPROPERTY(Replicated)
	FVerseReplicatedInputBindingDataArray InputActionBindingData;

	/**
	 * Client only data to track the handles of any bound input events for a given InputAction
	 */
	UPROPERTY(Transient)
	TMap<TObjectPtr<const UInputAction>, FVerseInputBoundInputActionData> ClientInputActionBindingHandles;

	// The owning controller that RefreshOwningController last set up. Kept so the setup can be released after the owner
	// no longer leads to that controller.
	TWeakObjectPtr<APlayerController> OwningController;

	// Whether there has been an owning controller before, so a later one is known to replace it.
	bool bHasHadOwningController = false;

	// The controller and local player the input component was pushed to and the local delegates were bound for. Client only.
	TWeakObjectPtr<APlayerController> LocalInputController;
	TWeakObjectPtr<ULocalPlayer> LocalInputPlayer;

	// Portrait support the server pushed before the owning controller was known. Client only.
	TOptional<bool> PendingSupportsPortrait;

	// Only broadcasted on the client
	FOnVerseMappingContextChanged OnVerseMappingContextAdded;
	FOnVerseMappingContextChanged OnVerseMappingContextRemoved;

	// Only broadcasted on the server
	FOnVerseMappingContextChanged OnServerMappingContextAdded;
	FOnVerseMappingContextChanged OnServerMappingContextRemoved;

	/**
	 * Delegate fired each time a UVerseReplicatedInputDataComponent gets a new owning player controller: when it is first
	 * known, and when a PlayerState that outlived its controller gets another. Never fires for a component whose
	 * controller does not exist on this machine.
	 */
	static FOnVersePlayerInputCreated OnVersePlayerInputCreated;

	static FOnVerseInputRaised ServerInputRaised;
	static FOnVerseInputRaised ClientInputExecuted;
};

#undef UE_API
