// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "InputActionValue.h"
#include "PlayCheckDriveManager.h"
#include "PlayCheckPlacement.h"
#include "PlayCheckPlayers.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "PlayCheckDriveToolset.generated.h"

class UAnimMontage;
class UAsyncFunctionResultFloat;

/** One input action a player can trigger right now. */
USTRUCT(BlueprintType)
struct FPlayCheckInputActionInfo
{
	GENERATED_BODY()

	/** The action's name, usable as the Action of the drive tools. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Name;

	/** The action's object path. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Path;

	/** What X, Y, Z of a value mean: Boolean (pressed when X != 0), Axis1D (X), Axis2D (X, Y), Axis3D (X, Y, Z). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	EInputActionValueType ValueType = EInputActionValueType::Boolean;

	/** The keys mapped to it, player remaps included. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Keys;

	/** Whether an input component in the player's input stack binds it: the pawn's or the controller's while its input is enabled, or an actor's or widget's that enabled input. False is a hint: a game can read an action without binding it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bBound = false;
};

/** One key of a legacy mapping. */
USTRUCT(BlueprintType)
struct FPlayCheckLegacyKeyInfo
{
	GENERATED_BODY()

	/** The key as the engine names it, which HoldKey and a key input take. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Key;

	/** An axis key's scale: a driven key's value reaches the axis multiplied by it. 1 for an action key. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	float Scale = 1.0f;

	/** The modifier keys an action key needs held with it (LeftShift, LeftControl, LeftAlt, LeftCommand): drive them in the same DriveInputs call. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Modifiers;
};

/** One legacy action or axis mapping, which only its keys drive. */
USTRUCT(BlueprintType)
struct FPlayCheckLegacyMappingInfo
{
	GENERATED_BODY()

	/** The mapping's name, e.g. Turn or LookUp. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Name;

	/** An axis mapping, whose keys take values, rather than an action mapping, whose keys are pressed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bAxis = false;

	/** The keys mapped to it, player remaps included. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckLegacyKeyInfo> Keys;

	/** Whether an input component in the player's input stack binds it, as an action or an axis to match; a pawn's or controller's counts only while its input is enabled. False is a hint: a game can read a mapping without binding it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bBound = false;

	/** One of the engine's own mappings (what a DefaultPawn or a spectator binds) rather than the project's. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bEngineDefined = false;

	/** The player inverts this axis: every key's value reaches its bindings negated. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bInverted = false;
};

/** A debug exec binding: a console command a press of the key runs, outside shipping builds, whether a person or PlayCheck presses it. */
USTRUCT(BlueprintType)
struct FPlayCheckDebugBindingInfo
{
	GENERATED_BODY()

	/** The key as the engine names it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Key;

	/** The console command it runs, e.g. ToggleDebugCamera, which hands the player to a debug camera's controller and fails every drive of it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Command;

	/** The modifier keys it needs held; empty runs it on the key alone. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Modifiers;
};

/** The actions a player can trigger, and what the well-known roles resolve to. */
USTRUCT(BlueprintType)
struct FPlayCheckInputActions
{
	GENERATED_BODY()

	/** The player whose mappings these are. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FPlayCheckPlayerRef Player;

	/** Every action the applied mapping contexts map, highest priority first. Empty when the pawn does not use Enhanced Input. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckInputActionInfo> Actions;

	/** move, look and jump, each mapped to the action name it resolves to, or to the reason it does not resolve. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TMap<FString, FString> Roles;

	/** The legacy action and axis mappings the player input maps (project defaults with player remaps, then the engine's own) that LegacyFilter picks, bound ones first. Input still bound this way (a look on Turn/LookUp axes, say) has no action to inject: drive its keys with HoldKey or a key input. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckLegacyMappingInfo> LegacyMappings;

	/** How many legacy mappings LegacyFilter left out of LegacyMappings. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 UnlistedLegacyMappings = 0;

	/** Keys the player's input components (the pawn's and the controller's while its input is enabled, and any an actor or widget pushed) bind directly rather than through a mapping. HoldKey drives them; a paired 2D axis (Gamepad_Left2D) through its own X and Y keys. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> BoundKeys;

	/** The debug exec bindings a driven button runs as a real one would. A drive that presses one says so in its notes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckDebugBindingInfo> DebugBindings;
};

/** One action, or one key, and the value to drive it at. */
USTRUCT(BlueprintType)
struct FPlayCheckDriveInput
{
	GENERATED_BODY()

	/** A role (move, look, jump) or an action's own name from ListInputActions. Set exactly one of Action and Key. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Action;

	/** A key, named as the engine names keys (W, SpaceBar, LeftMouseButton, MouseX, Gamepad_RightX), reaching the player controller as its device would, so its legacy mappings, input-component bindings and Enhanced Input mappings all run; the console, UI widgets and CommonUI actions never see it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Key;

	/** The value, in the action's own space: {x, y, z}. The third-person template's IA_Move is (right, forward); a Boolean is pressed when x != 0. A key takes x alone: an axis key's value each tick (a mouse axis is a per-tick device delta, which the engine and the game scale further); a button is pressed when x != 0. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FVector Value = FVector::ZeroVector;
};

/** One player's own inputs, for DriveInputs' PlayerInputs. */
USTRUCT(BlueprintType)
struct FPlayCheckPlayerInputs
{
	GENERATED_BODY()

	/** The player's number, as its PIE window title shows it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 Player = INDEX_NONE;

	/** The actions and values that player is driven with, resolved against that player's own mappings; each action at most once. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckDriveInput> Inputs;
};

/** One player's own route, for DriveAlongPath's PlayerRoutes. */
USTRUCT(BlueprintType)
struct FPlayCheckPlayerRoute
{
	GENERATED_BODY()

	/** The player's number, as its PIE window title shows it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 Player = INDEX_NONE;

	/** That player's points in the order walked: world locations at feet height, each with an optional radius. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckRoutePoint> Points;
};

/** One player's drive, started by a call that drove one or several players. */
USTRUCT(BlueprintType)
struct FPlayCheckPlayerDrive
{
	GENERATED_BODY()

	/** The player driven. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FPlayCheckPlayerRef Player;

	/** Pass to WaitForDrive to wait for this player's last input frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 DriveId = 0;

	/** The actions, keys (or direct channels) it holds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Inputs;

	/** The engine frame it started on; every drive one call starts shares it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int64 StartFrame = 0;

	/** What its input will do that a real player's would not, or beyond what was asked: a debug binding a button runs, a UI-only input mode, a key mapped to an action the same drive injects. Its WaitForDrive result repeats them, with anything found as it ran. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Notes;
};

/** A drive that has started. With several players, the top-level fields describe the first one and Drives lists each. */
USTRUCT(BlueprintType)
struct FPlayCheckDriveStarted
{
	GENERATED_BODY()

	/** Pass to WaitForDrive to wait for its last input frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 DriveId = 0;

	/** The actions, keys (or direct channels) it holds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Inputs;

	/** The engine frame it started on; the next frame carries its first input. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int64 StartFrame = 0;

	/** The player DriveId runs on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FPlayCheckPlayerRef Player;

	/** DriveId's notes; each of Drives carries its own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Notes;

	/** One drive per player driven, the first one included, all started on the same engine frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckPlayerDrive> Drives;

	/** Every live player this call did not drive. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<int32> OtherPlayers;
};

/** A running drive. */
USTRUCT(BlueprintType)
struct FPlayCheckActiveDrive
{
	GENERATED_BODY()

	/** The id to pass to WaitForDrive. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 DriveId = 0;

	/** What the drive does, in words. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Description;

	/** The player it runs on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FPlayCheckPlayerRef Player;

	/** The inputs it still carries. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Inputs;

	/** The ticks so far its input reached the game on while the player's input mode or game viewport kept a real player's out. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 PlayerBlockedFrames = 0;
};

/** Whether anything is playing, and the drives running in it. */
USTRUCT(BlueprintType)
struct FPlayCheckDriveStatus
{
	GENERATED_BODY()

	/** Whether anything is playing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bHasPlayWorld = false;

	/** The running drives. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FPlayCheckActiveDrive> Drives;
};

/** What the player view is on, and the pawn's camera rig. Facts only. */
USTRUCT(BlueprintType)
struct FPlayCheckViewTarget
{
	GENERATED_BODY()

	/** Whether anything is playing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bHasPlayWorld = false;

	/** The player whose view this is. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FPlayCheckPlayerRef Player;

	/** The view target actor's name, empty when there is no player controller. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString ViewTarget;

	/** The possessed pawn's name. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Pawn;

	/** Whether the view is on the possessed pawn. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bViewTargetIsPawn = false;

	/** Whether the pawn has a camera component. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bPawnOwnsCamera = false;

	/** The pawn camera's distance from the actor origin in Unreal units, -1 when it has none. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double PawnCameraOffsetFromActor = -1.0;

	/** The PlayCheck staged camera the player's viewport draws from, else empty. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString StagedCamera;

	/** Whether the player's viewport draws from a PlayCheck staged camera. The view target, and the aim, stay the player's own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bViewIsStaged = false;

	/** The horizontal heading a forward move input walks (the control rotation's yaw), as a unit X/Y vector: pass it to MeasureClearRun. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FVector2D ControlForward = FVector2D::ZeroVector;
};

/** What WaitForDrive returns: the finished drive's frames and world time. */
UCLASS(BlueprintType)
class UPlayCheckDriveAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	bool SetValue(const FPlayCheckDriveResult& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FPlayCheckDriveResult(InValue), Value);
	}

	/** The finished drive. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckDriveResult Value;
};

/** What WaitFrames returns: the engine frame reached, as 64-bit as every other frame number PlayCheck reports. */
UCLASS(BlueprintType)
class UPlayCheckFrameAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	bool SetValue(const int64 InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(int64(InValue), Value);
	}

	/** The engine frame reached. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 Value = 0;
};

/** What PlacePlayer returns: where the pawn landed, on the server and on its owning client. */
UCLASS(BlueprintType)
class UPlayCheckPlaceAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	bool SetValue(const FPlayCheckPlacedPlayer& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FPlayCheckPlacedPlayer(InValue), Value);
	}

	/** The placement. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckPlacedPlayer Value;
};

/**
 * Plays the player in the running game through the project's own input (Enhanced Input actions, keys, legacy mappings)
 * for a budget of frames or world seconds, on one or several players, so a PlayCheck capture shows real gameplay.
 * Also aims the view at a target, walks a character along a route, places a pawn at a spot from the server, waits on
 * frames, checks a clear path, plays montages and sets time dilation. Prefer
 * it to InputToolset when filming: captures record what it sends. In the editor, read the PlayCheck skill
 * (AgentSkillToolset) first.
 */
UCLASS(MinimalAPI)
class UPlayCheckDriveToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Reports the input actions a player can trigger right now, what move, look and jump resolve to, the legacy
	 * action and axis mappings and directly bound keys, whose keys HoldKey drives, and the debug exec bindings a
	 * driven button runs. Read this before driving. With no actions, no legacy mappings and no bound keys, the pawn
	 * takes no input PlayCheck can send: use DriveDirect.
	 * @param Players One player number (ListPlayers); empty reads the first client. Several are refused.
	 * @param LegacyFilter Which legacy mappings to list: empty lists those the player's input binds, * lists every one, and any other text lists those whose name contains it.
	 * @return The actions, roles, legacy mappings, bound keys and debug bindings.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Players = ""), Category = "PlayCheck")
	static FPlayCheckInputActions ListInputActions(const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>(), const FString& LegacyFilter = TEXT(""));

	/**
	 * Holds one input action at a value for a budget, then releases it; starts on the next tick and returns at once
	 * (WaitForDrive waits). Move input is relative to the control rotation, not a world axis. An action the player
	 * already holds through a running drive is taken over at this value and budget with no release between; that drive
	 * completes once it holds nothing else, its result saying where the action went. When its value was already queued
	 * for the next tick, that tick still carries it and the new value covers one tick less than the budget (a note says so).
	 * @param Action A role (move, look, jump) or an action's own name.
	 * @param Value The value in the action's space; a component the action does not have must be 0.
	 * @param Seconds World seconds to hold for, at most 120, or 0 to budget on frames alone. One of Seconds and Frames must be positive.
	 * @param Frames Ticks to hold for, at most 7200, or 0 to budget on seconds alone.
	 * @param Players Player numbers as ListPlayers reports them; empty drives the first client.
	 * @return The started drive, one per player.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static FPlayCheckDriveStarted HoldInput(const FString& Action, FVector Value, float Seconds = 0.0f, int32 Frames = 0,
		const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Presses a Boolean input action, such as jump: for one frame, or held down for a budget. A press held for a budget
	 * takes over an action the player already holds through a running drive, with its own budget and no release between;
	 * a one-frame press of a held action is refused.
	 * @param Action A role or an action name; the action must be Boolean.
	 * @param Seconds World seconds to hold it down; with Frames also 0, one frame.
	 * @param Frames Ticks to hold it down.
	 * @param Players Player numbers as ListPlayers reports them; empty drives the first client.
	 * @return The started drive, one per player.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static FPlayCheckDriveStarted PressInput(const FString& Action, float Seconds = 0.0f, int32 Frames = 0,
		const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Holds one key for a budget, then releases it, as its device would at the player controller: for input with no
	 * action to inject, such as a look still bound to legacy Turn/LookUp axes. Its legacy mappings, input-component
	 * bindings, Enhanced Input mappings and debug exec bindings all run (the notes name the last); the console, UI
	 * widgets and CommonUI never see it, so it presses no menu button, and a gamepad key does not switch CommonUI's
	 * input type (CommonUIToolset SetInputTypeLock does). An axis key carries Value every tick; a mouse
	 * axis is a device delta the engine scales by sensitivity, field of view and smoothing, so measure the turn a value
	 * gives rather than compute it, or use a gamepad stick key for a steadier look (its dead zone still applies). A
	 * button is held down. It lands from the next tick whatever the UI input mode or window focus (the result's
	 * PlayerBlockedFrames counts the ticks under a mode that keeps a real player's out), and is refused while
	 * the game has not yet read the key's last release. A key the player already holds through a running drive is taken
	 * over at this value and budget with no release between (a button is not pressed again); when the old value was
	 * already queued, the first tick still carries it and the new value covers one tick less (a note says so). A
	 * one-frame tap of a held key is refused.
	 * @param Key The key as the engine names it: W, SpaceBar, LeftShift, LeftMouseButton, MouseX, MouseY, Gamepad_RightX, Gamepad_FaceButton_Bottom.
	 * @param Value An axis key's value, any finite number a float holds; a button is pressed when it is not 0.
	 * @param Seconds World seconds to hold for, at most 120, or 0 to budget on frames alone.
	 * @param Frames Ticks to hold for, at most 7200, or 0 to budget on seconds alone; 1 taps a button.
	 * @param Players Player numbers as ListPlayers reports them; empty drives the first client.
	 * @return The started drive, one per player, with its notes.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static FPlayCheckDriveStarted HoldKey(const FString& Key, float Value = 1.0f, float Seconds = 0.0f, int32 Frames = 0,
		const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Drives several actions or keys starting on the same tick, e.g. move and look together, and returns at once;
	 * WaitForDrive waits for the last input frame. Axis values are held for the budget; a Boolean action or a button
	 * key with X != 0 is pressed for one frame at the start (HoldKey or PressInput hold one down). A budget of F frames
	 * covers exactly F ticks (but for a taken-over input, below); seconds are world (dilated) seconds; whichever comes
	 * first ends it, and input is also released by ReleaseInputs, when play ends and when the world changes. Move input
	 * is relative to the control rotation, so pick the direction from where the camera looks, and check the path with
	 * MeasureClearRun first: a pawn that runs off a floor falls. A drive fails when something else stops or changes the input it holds, and
	 * holding an action something else injects is refused. An axis action or axis key the player already holds through
	 * a running drive is taken over at its new value and budget with no release between; when the old value was already
	 * queued, the first tick still carries it and the new value covers one tick less (a note says so). The one-frame
	 * press of a Boolean or button on a held one is refused. A key queues a tick ahead, so when mixing keys and actions
	 * budget in frames to end them on the same tick. Pass exactly one of Inputs and PlayerInputs.
	 * @param Inputs The actions or keys and their values, e.g. [{action: move, value: {x:0, y:1, z:0}}, {key: MouseX, value: {x:2, y:0, z:0}}]; each at most once.
	 * @param Seconds World seconds the axis values last.
	 * @param Frames Ticks the axis values last.
	 * @param Players Player numbers as ListPlayers reports them, each driven with Inputs on the same tick; empty drives the first client. Only with Inputs; a player no call names is never touched.
	 * @param PlayerInputs Per player: its number and its own inputs, resolved against that player's own mappings.
	 * @return The started drives, one per player.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = "", CPP_Default_PlayerInputs = "", CPP_Default_Inputs = ""), Category = "PlayCheck")
	static FPlayCheckDriveStarted DriveInputs(const TOptional<TArray<FPlayCheckDriveInput>>& Inputs, float Seconds = 0.0f, int32 Frames = 0,
		const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>(),
		const TOptional<TArray<FPlayCheckPlayerInputs>>& PlayerInputs = TOptional<TArray<FPlayCheckPlayerInputs>>());

	/**
	 * FALLBACK for a pawn with no input PlayCheck can send -- no Enhanced Input actions, legacy mappings or bound
	 * keys in ListInputActions (a DefaultPawn or a spectator binds the engine's own legacy mappings, which HoldKey
	 * drives): writes movement input, the control rotation and Jump straight onto the pawn, so none of the
	 * project's bindings, triggers or abilities run. A move or turn on a pawn a running DriveDirect still moves takes
	 * over with its own values and budget, without a gap; when the old ones were already applied for the next tick, that
	 * tick still carries them (a note says so). A jump while the last one is still pressed is refused.
	 * @param MoveRight Movement input to the right of the control rotation, -1..1.
	 * @param MoveForward Movement input along the control rotation, -1..1.
	 * @param YawPerSecond Degrees of control yaw added per world second.
	 * @param PitchPerSecond Degrees of control pitch added per world second; pitch stays within +/-89.
	 * @param bJump Press Jump for one frame at the start (a Character only).
	 * @param Seconds World seconds the move and turn last.
	 * @param Frames Ticks the move and turn last.
	 * @param Players Player numbers as ListPlayers reports them; empty drives the first client.
	 * @return The started drive, one per player.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static FPlayCheckDriveStarted DriveDirect(float MoveRight = 0.0f, float MoveForward = 0.0f, float YawPerSecond = 0.0f,
		float PitchPerSecond = 0.0f, bool bJump = false, float Seconds = 0.0f, int32 Frames = 0,
		const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Turns a player's view onto an actor or a world location through the project's own look input, in a closed loop:
	 * each tick it drives the action the look role resolves to (or, for a look still on legacy Turn/LookUp axes, the
	 * MouseX and MouseY keys), measures how far the view actually turned, and adapts the value's sign and scale to the
	 * game's response, until the view is within Tolerance of the target or Frames run out. It never sets the control
	 * rotation. Starts on the next tick and returns at once; WaitForDrive waits, and its result's AimErrorDegrees is the
	 * angle left and a note gives the degrees per unit of look it measured, the scale a later HoldInput look turns by.
	 * Running out of frames off target fails it, naming the angle left. An actor is aimed at the middle of its root shape
	 * (a character's capsule), and followed and led as it moves. A look a running drive holds is refused (WaitForDrive or
	 * ReleaseInputs first), and so is a drive on the look an aim steers.
	 * @param Actor An actor's object name, matched case-insensitively in each player's own world, not its editor label (for a SceneQueryToolset result, the last segment of its Actor reference). Set exactly one of Actor and Location.
	 * @param Location A world location in Unreal units, e.g. {x: 0, y: 0, z: 100}.
	 * @param Tolerance Degrees between the view and the target that count as on target, 0.1..30.
	 * @param Frames Ticks to aim for at most, 1..7200; the drive ends as soon as the view is on target and has stopped turning.
	 * @param Action The look action to drive, when ListInputActions says the look role is ambiguous; empty resolves the look role.
	 * @param Players Player numbers as ListPlayers reports them; empty aims the first client.
	 * @return The started drive, one per player.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Location = "", CPP_Default_Players = ""), Category = "PlayCheck")
	static FPlayCheckDriveStarted AimAt(const FString& Actor = TEXT(""), const TOptional<FVector>& Location = TOptional<FVector>(), float Tolerance = 1.0f,
		int32 Frames = 120, const FString& Action = TEXT(""), const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Walks a player's character along world points through the project's own 2D move input (the move role), steering a little ahead on the
	 * path every tick and sending the move relative to the control yaw as it stands. It never sets the control rotation, never moves the pawn
	 * itself and never jumps. A point is reached within its radius with the feet within the character's step height of its height, or once
	 * passed; steps up to the step height and walking down to a lower point just work; Speed 1 runs at full speed and less walks. To sprint
	 * or crouch while it walks, HoldInput that action alongside it as a second drive. The look: what the camera shows is the game's own
	 * (its controller decides how the view follows the pawn), so pick what the route does with the look input -- Travel (the default) turns
	 * the view toward where it walks at most 6 degrees a tick, as AimAt turns it, for following the walk from the player's camera; Keep sends
	 * no look input, so the character strafes or turns itself as the game makes it, for a fixed heading or a camera the game drives; Target
	 * holds the view on lookTarget (an actor) or lookLocation, one of which it needs, for staging a shot. Starts on the next tick and returns
	 * at once. WaitForDrive completes once it stands on the ground within the last point's radius and will come to rest there (it brakes
	 * until it will), and fails with a report when it stalls, never assisting it: no progress over StallSeconds; blocked by something taller
	 * than the step height (named, with the height of its top);
	 * 3 m off its path, or fallen below it; moved by something else; its move ignored, or not read as (right, forward); or out of time.
	 * GetRouteStatus gives the points reached, the events and that report, while it walks and after; UpdateRoute changes the points;
	 * ReleaseInputs cancels it. Points are WORLD coordinates at FEET height (a navmesh path's points are), so points laid out in a level
	 * placed turned or moved must be transformed first. A Character with CharacterMovement only. Its move and look are refused to other
	 * drives while it walks, and it is refused a move or look a running drive holds. Pass exactly one of Points and PlayerRoutes.
	 * @param Points The route, in walking order, e.g. [{location: {x: 1200, y: 0, z: 0}}, {location: {x: 1200, y: 800, z: 32}, radius: 40}]; given with Players, each player walks it.
	 * @param Options How to walk it, every field optional: look (Travel, Keep or Target; Default is Travel), lookTarget (an actor's object name) or lookLocation for Target, speed (more than 0, at most 1: 1 is full speed), acceptRadius (0 is the capsule radius + 30), finalRadius (0 is acceptRadius), stallSeconds (2), timeoutSeconds (0 is twice the walk at the speed asked plus 10, at most 300), moveAction and lookAction when a role is ambiguous.
	 * @param Players Player numbers as ListPlayers reports them, each walking Points from the same frame; empty walks the first client. Only with Points.
	 * @param PlayerRoutes Per player: its number and its own points, e.g. [{player: 1, points: [...]}, {player: 2, points: [...]}], all starting on the same frame.
	 * @return The started drives, one per player; pass a DriveId to WaitForDrive, GetRouteStatus or UpdateRoute.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Points = "", CPP_Default_Options = "", CPP_Default_Players = "",
		CPP_Default_PlayerRoutes = ""), Category = "PlayCheck")
	static FPlayCheckDriveStarted DriveAlongPath(const TOptional<TArray<FPlayCheckRoutePoint>>& Points = TOptional<TArray<FPlayCheckRoutePoint>>(),
		const TOptional<FPlayCheckRouteOptions>& Options = TOptional<FPlayCheckRouteOptions>(), const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>(),
		const TOptional<TArray<FPlayCheckPlayerRoute>>& PlayerRoutes = TOptional<TArray<FPlayCheckPlayerRoute>>());

	/**
	 * Replaces the points a running DriveAlongPath route has left, walked from the first of them (one the character already stands at is
	 * reached on the next tick): to re-plan around something, or to walk a long route in parts. The drive, its timeout and its input go on
	 * unbroken, and its progress is measured afresh. Refused for a drive that has ended or is not a route.
	 * @param DriveId The route's drive id, as DriveAlongPath returned it.
	 * @param Points The new points in walking order, world coordinates at feet height, as DriveAlongPath takes them.
	 * @return True once the route walks the new points.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static bool UpdateRoute(int32 DriveId, const TArray<FPlayCheckRoutePoint>& Points);

	/**
	 * Reports a DriveAlongPath route, while it walks and after it ends: its state (Walking, Arrived, Stalled, TimedOut, Cancelled,
	 * Failed), the point it walks to and how many it reached, where the character's feet are and how fast it goes, every point reached
	 * with its frame, and a stall's report: the reason, where it stopped, the point it was walking to, the floor under it and what blocks
	 * the way. Starts and changes nothing.
	 * @param DriveId The route's drive id, as DriveAlongPath returned it.
	 * @return The route's status.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static FPlayCheckRouteStatus GetRouteStatus(int32 DriveId);

	/**
	 * Completes once a drive's last input frame has ticked -- at once when it already finished. Fails if the
	 * drive was cancelled or interfered with, released by the safety ceiling (input still held after 7200 frames
	 * and 240 real seconds; a route's scales with its timeout), or play ended under it; an aim that ends off target
	 * and a route that stalls or times out fail too. PlayerBlockedFrames counts the ticks its input reached the game while
	 * the player's input mode (UI only, or a CommonUI menu) or game viewport kept a real player's out: above 0, the drive
	 * shows what the game does with the input, not that a player could give it.
	 * @param DriveId The id a drive tool returned; it names its player.
	 * @return The frames and world seconds the drive covered, the player it ran on, and PlayerBlockedFrames with its reasons.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static UPlayCheckDriveAsyncResult* WaitForDrive(int32 DriveId);

	/**
	 * Ends running drives now, releasing their input: every drive PlayCheck started, or only the named players'.
	 * @param Players Player numbers as ListPlayers reports them; empty ends every PlayCheck drive.
	 * @return How many drives were ended.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static int32 ReleaseInputs(const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Reports the running drives. Starts and changes nothing.
	 * @param Players Player numbers as ListPlayers reports them, to list only their drives; empty lists every drive.
	 * @return Whether anything is playing, and each drive with its player, the inputs it still carries and its PlayerBlockedFrames so far.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Players = ""), Category = "PlayCheck")
	static FPlayCheckDriveStatus GetDriveStatus(const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Waits until this many more engine frames have ticked: the counter a drive's frames and a manifest
	 * row's engine_frame use. A paused world still counts frames.
	 * @param Frames 1..7200.
	 * @param Players One player number (ListPlayers), whose world ending fails the wait; empty is the first client. Several are refused.
	 * @return The engine frame reached.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Players = ""), Category = "PlayCheck")
	static UPlayCheckFrameAsyncResult* WaitFrames(int32 Frames, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Waits until the world's game clock has advanced this far: dilated game time, which a paused world
	 * does not advance and which slow motion stretches. Under a Fixed capture one frame is exactly
	 * 1/FixedFps of it. Fails once the clock has stood still for 10 wall seconds (play paused, or the world
	 * stopped ticking); WaitFrames counts frames while paused. A modal dialog holds the wait until it closes.
	 * @param Seconds Greater than 0, at most 120.
	 * @param Players One player number (ListPlayers), whose world clock is waited on; empty is the first client. Several are refused.
	 * @return The world seconds that elapsed.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Players = ""), Category = "PlayCheck")
	static UAsyncFunctionResultFloat* WaitWorldSeconds(float Seconds, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Reports how far the pawn can travel along a heading before the stage runs out: the pawn's own
	 * collision shape is swept from where it stands, so a crate or low wall it cannot step over blocks
	 * as surely as a wall, and the floor is checked every step, so a floor that ends counts too.
	 * @param DirectionX World X of the heading; normalised here.
	 * @param DirectionY World Y of the heading.
	 * @param MaxDistance How far to look, in Unreal units, at most 20000.
	 * @param Players One player number (ListPlayers), whose pawn is measured; empty is the first client. Several are refused.
	 * @return The clear distance, MaxDistance when nothing blocks the span.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Players = ""), Category = "PlayCheck")
	static double MeasureClearRun(double DirectionX, double DirectionY, double MaxDistance,
		const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Puts a player's pawn at a spot to stage a test, as the game's own teleport would rather than as a cheat: on the server
	 * for a network client (its owning client then takes the position, as a move of only the client's copy never sticks),
	 * with collision on and a character stopped and walking. The engine moves the pawn clear of geometry its collision would
	 * overlap; a spot where it cannot fit is refused, naming what blocks it. Completes once the pawn has landed on its floor and
	 * stopped and its owning client's copy is where the server's is, reporting the facing each ended with (a game can turn its character itself); a spot with nothing to
	 * stand on fails as not landed. Refused for the dedicated server, a player with no pawn or with drives running on it, a
	 * network client whose server is not in this editor or whose pawn is not a character, and a pawn whose movement trusts
	 * the client's position (the server would take the old one back). Unlike BugItGo it leaves collision and walking on, so
	 * movement checks from the spot hold.
	 * @param Location Where to put the pawn's root, in world units: for a character, its capsule's centre, so put it a capsule's half height above the floor.
	 * @param Rotation Which way to face, as {"pitch", "yaw", "roll"}: a character turns to the yaw and the player's view to all three. Unset keeps both.
	 * @param MaxFrames The most frames of the player's world to wait for the pawn to land and its client to take the position, 1..600.
	 * @param Players One player number (ListPlayers), a client or a listen host; empty is the first client. Several are refused.
	 * @return The requested and landed locations, how far the engine moved the pawn to fit and how far it fell, the owning client's own location, the pawn's and the view's rotation, the movement mode, whether collision is on, the frames waited, and the world and pawn placed.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Rotation = "", CPP_Default_Players = ""), Category = "PlayCheck")
	static UPlayCheckPlaceAsyncResult* PlacePlayer(FVector Location, const TOptional<FRotator>& Rotation = TOptional<FRotator>(), int32 MaxFrames = 120,
		const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Blends the player view onto an actor already in the play world by making it the view target, so the
	 * player's aim follows it too. A staged shot on the player ends first. Nothing restores the previous view target. Framing the possessed pawn
	 * gives the view FROM its camera, not a view OF it; to film the pawn from outside without moving its
	 * aim, stage PlayCheck's camera instead.
	 * @param ActorName The actor's object name, matched case-insensitively in each player's own world: not its editor label (for a SceneQueryToolset result, the last segment of its Actor reference, not its Name).
	 * @param BlendTime Seconds to blend over, 0 for a cut, at most 10.
	 * @param Players Player numbers as ListPlayers reports them; empty frames on the first client.
	 * @return True once every named player's view target is set.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static bool FrameActor(const FString& ActorName, float BlendTime = 0.0f, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Reports what the player view is on and the pawn's camera rig. Facts only, no verdict on whether
	 * framing the pawn is safe.
	 * @param Players One player number (ListPlayers); empty reads the first client. Several are refused.
	 * @return The view target facts.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Players = ""), Category = "PlayCheck")
	static FPlayCheckViewTarget DescribeViewTarget(const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Slows down or speeds up the world clock until set again; 1 restores normal speed. For filming,
	 * prefer the capture's own Slomo, which restores the clock when the capture ends. A network client's
	 * clock is its server's, so naming a client sets its in-process server, which slows every client of it.
	 * @param Dilation Clock rate, 0.01..10.
	 * @param Players Player numbers as ListPlayers reports them; empty is the first client's governing world.
	 * @return True once set; an error, with every clock left as it was, when a world's own limits would clamp it.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static bool SetTimeDilation(float Dilation, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Shows or hides the engine's on-screen debug text during play; hide it before filming. It is one
	 * process-wide setting, so it affects every client at once and takes no player. Needs a play world;
	 * the setting from before the first call comes back once the last play world is torn down -- when play
	 * ends, and also at a -game level travel, so call it again after one -- unless something else changed it
	 * meanwhile.
	 * @param bEnabled True to show on-screen debug text.
	 * @return True once set.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static bool SetScreenMessages(bool bEnabled);

	/**
	 * Shows or hides PlayCheck's live input display (on by default) in every driven player's window. A Realtime
	 * capture with bInputBurnIn shows it for the capture's duration either way, and Fixed and Dilation frames never
	 * contain it (bInputBurnIn burns a copy into them). One process-wide setting: takes no player and needs no play world.
	 * @param bEnabled True to show the live input display.
	 * @return True once set; an error when the capture.InputDisplay console variable was set from the console, which a tool cannot override.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static bool SetInputDisplay(bool bEnabled);

	/**
	 * Plays an animation montage on the possessed character, once.
	 * @param Montage An AnimMontage asset, e.g. /Game/Characters/Mannequins/Animations/AM_Jump.AM_Jump.
	 * @param PlayRate Playback rate, greater than 0; 1 is the authored speed.
	 * @param Players Player numbers as ListPlayers reports them; empty plays on the first client's character.
	 * @return The montage's length in seconds at that rate (with several players, the first one's).
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static float PlayMontage(UAnimMontage* Montage, float PlayRate = 1.0f, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Draws the engine's animation diagnostics (ShowDebug Animation) into the rendered frame -- the only
	 * route to anim state names -- captured with bShowUI. It draws in the engine's tiny font, so read it
	 * from full-resolution frames, not contact-sheet tiles. Idempotent. The display outlives the capture:
	 * run ClearAnimationDebug afterwards.
	 * @param SubCategories Names from SyncGroups, Montages, Graph, Curves, Notifies, FullGraph, FullBlendspaceDisplay; every other one is turned off. Montages, Curves, Notifies is a good default.
	 * @param Players Player numbers as ListPlayers reports them; empty arms the first client.
	 * @return True once armed.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static bool ArmAnimationDebug(const TArray<FString>& SubCategories, const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());

	/**
	 * Clears the on-screen debug display and every sub-category toggle.
	 * @param Players Player numbers as ListPlayers reports them; empty clears the first client.
	 * @return True once cleared.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Players = ""), Category = "PlayCheck")
	static bool ClearAnimationDebug(const TOptional<TArray<int32>>& Players = TOptional<TArray<int32>>());
};

namespace UE::PlayCheckToolset
{
	// Puts back the on-screen message setting SetScreenMessages recorded, if any: when the last play world goes,
	// and at module shutdown.
	void RestoreScreenMessages();
}
