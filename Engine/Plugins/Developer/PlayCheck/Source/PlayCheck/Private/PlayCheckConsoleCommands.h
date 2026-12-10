// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#include "PlayCheckCameraDirectorSubsystem.h"

class IConsoleObject;
class SWidget;
class UGameViewportClient;
class UWorld;
struct FPlayCheckCaptureOptions;

// Parsed `camera.stage` options. Values are Unreal units (centimetres) and degrees, everywhere,
// with no conversion at any boundary. The defaults frame a subject from behind and
// slightly above; a caller that cares states its own.
struct FPlayCheckCameraStageOptions
{
	FString ActorNameFilter;
	FString ActorClassPath = TEXT("/Script/Engine.Actor");
	bool bActorClassSet = false;
	FName SocketName = NAME_None;
	FVector Offset = FVector(-300.0, 0.0, 120.0);
	FRotator OffsetRotation = FRotator(-10.0, 0.0, 0.0);
	int32 Frames = 0;
	// The 5 s default applies unless frames= is given above zero: frames= alone budgets on frames.
	float Seconds = 5.0f;
	bool bSecondsSet = false;

	// What the shot does when its subject stops existing. End is the default because ending is the
	// conservative behaviour; the other two are deliberate choices. `fallback` with no transform is
	// refused by name.
	EPlayCheckSubjectLostPolicy SubjectLostPolicy = EPlayCheckSubjectLostPolicy::End;
	FVector FallbackLocation = FVector::ZeroVector;
	FRotator FallbackRotation = FRotator::ZeroRotator;
	bool bFallbackTransformSupplied = false;
	// Tracked separately from the rotation because it is the LOCATION the refusal is about: a
	// fallback_rotation on its own left the location at ZeroVector, and a fallback armed on the
	// world origin is not the fallback anybody asked for.
	bool bFallbackLocationSupplied = false;
};

// `camera.track` and `camera.orbit` parse straight into FPlayCheckCameraTrackRequest and
// FPlayCheckCameraOrbitRequest (PlayCheckCameraDirectorSubsystem.h) rather than into
// option structs of their own, and that is the whole fix for a shot being silently reframed: those
// requests carry one "was this field NAMED" companion per value, the parse loop below sets a
// companion only when the key actually appeared, and the merge then leaves every unnamed field
// exactly as the armed shot had it. A struct of neutral DEFAULTS could not express the difference
// between "the caller left anchor= out" and "the caller asked for bounds", so the defaults were
// copied over the armed shot -- the contract these verbs publish is the opposite.
//
// The arc of `camera.orbit` stays a TOTAL over the shot rather than a rate, because a total
// composes with a frame budget and a rate does not.

// Parsed `camera.lens` options: the GEOMETRIC set and nothing else. A negative default
// means "the caller did not name this one, leave it alone", so a deliberate zero still reaches
// its own bound and is rejected by name rather than mistaken for absence.
//
// There is no far-clip member here, and there must never be one: the far plane is deliberately
// not a lens option, so `far` is an unknown option key and is refused exactly like any other typo.
struct FPlayCheckCameraLensOptions
{
	double FieldOfViewDegrees = -1.0;
	double AspectRatio = -1.0;
	bool bSetProjectionMode = false;
	bool bProjectionIsOrthographic = false;
	double OrthoWidthUu = -1.0;
	double NearClipUu = -1.0;
	// `constrain_aspect=0|1`, the same "was this named" shape as the projection mode: the pair is
	// only handed on when the key was given, so omitting it leaves the constraint alone.
	bool bSetAspectConstraint = false;
	bool bConstrainAspectRatio = false;
};

// Registers the capture.* and camera.* console commands. This is the entry point that needs nothing of a project
// but a console: it works from the in-editor console, from a `-ExecCmds=` launch argument, and from
// any tool that can already run console commands, in a project with no scripting framework at all.
//
// `capture.start <tag> seconds=N ...` is deliberately one-shot-friendly: given `seconds` it arms an
// auto-stop, so a whole capture is a single command and needs no second round trip to end it.
class FPlayCheckConsoleCommands
{
public:
	FPlayCheckConsoleCommands();
	~FPlayCheckConsoleCommands();

	FPlayCheckConsoleCommands(const FPlayCheckConsoleCommands&) = delete;
	FPlayCheckConsoleCommands& operator=(const FPlayCheckConsoleCommands&) = delete;

	// Fill Options from `key=value` tokens. Returns false with a logged reason on an unknown key or an
	// unparseable value, so a typo in a launch argument fails loudly instead of capturing with
	// silently-default settings. Ranges are not checked here: StartCapture validates the result.
	static bool ParseOptions(const TArray<FString>& Args, const int32 FirstOptionIndex,
		FPlayCheckCaptureOptions& Options);

private:
	// capture.start takes the world as well as the args, so a capture typed in a client's own console films
	// that client. player= overrides it; the Output Log, the editor world or no world films the first client.
	void OnStartCommand(const TArray<FString>& Args, UWorld* World);
	void OnStopCommand(const TArray<FString>& Args);
	void OnStatusCommand(const TArray<FString>& Args);

	// playcheck.players logs every live player's number and facts, as ListPlayers reports them.
	void OnPlayersCommand(const TArray<FString>& Args, UWorld* World);

	// playcheck.render <full|light|headless> [player=N[,N...]]: the SetRenderMode tool. Typed in a client's own
	// console it acts on that client; from the Output Log on the first client; player= overrides both.
	void OnRenderCommand(const TArray<FString>& Args, UWorld* World);

	// playcheck.window [player=N] rect=X,Y,W,H | minimize | restore: the ArrangeWindows tool for one window, with the same
	// typed-in-window rule as playcheck.render.
	void OnWindowCommand(const TArray<FString>& Args, UWorld* World);

	// playcheck.preset save | clear | show: the per-user UPlayCheckSessionPreset applied on a plain Play.
	void OnPresetCommand(const TArray<FString>& Args);

	// capture.OverlayProbe player=N on|off: a self-check that saved show-UI frames leave PlayCheck's own overlays out
	// and keep game UI. Shows, in player N's viewport, a solid magenta marker registered with FPlayCheckOverlayRegistry
	// (a stand-in for a PlayCheck overlay) and a solid cyan marker that is not (a stand-in for game UI), or removes both.
	void OnOverlayProbeCommand(const TArray<FString>& Args, UWorld* World);

	// Takes player PlayerNumber's probe markers out of its viewport and the registry. False when none were shown.
	bool RemoveOverlayProbe(const int32 PlayerNumber);

	// The camera.* verbs take the world as well as the args. A handed PIE or Game world is the one they
	// act on -- in multi-client PIE, the console's own client. Any other world falls back to the plugin's
	// own play-world scan: `-ExecCmds` with no local player hands the console the EDITOR world.
	void OnCameraStageCommand(const TArray<FString>& Args, UWorld* World);
	void OnCameraStatusCommand(const TArray<FString>& Args, UWorld* World);
	void OnCameraStopCommand(const TArray<FString>& Args, UWorld* World);
	void OnCameraTrackCommand(const TArray<FString>& Args, UWorld* World);
	void OnCameraOrbitCommand(const TArray<FString>& Args, UWorld* World);
	void OnCameraLensCommand(const TArray<FString>& Args, UWorld* World);

	// Fill Options from `key=value` tokens, shaped exactly like ParseOptions above: logs and
	// returns false on an unknown key or an unparseable value, so a typo in a launch argument
	// stages nothing instead of staging a shot with silently-default settings.
	static bool ParseCameraOptions(const TArray<FString>& Args, FPlayCheckCameraStageOptions& Options);

	// Same loud-on-unknown-key contract, for the two shot-primitive verbs. Each sets the request's
	// per-field "was this named" companion as it consumes the key, so a field the caller never
	// typed reaches the merge unnamed and keeps whatever the armed shot had.
	static bool ParseCameraTrackOptions(const TArray<FString>& Args,
		FPlayCheckCameraTrackRequest& Request);
	static bool ParseCameraOrbitOptions(const TArray<FString>& Args,
		FPlayCheckCameraOrbitRequest& Request);
	static bool ParseCameraLensOptions(const TArray<FString>& Args,
		FPlayCheckCameraLensOptions& Options);

	IConsoleObject* StartCommand = nullptr;
	IConsoleObject* StopCommand = nullptr;
	IConsoleObject* StatusCommand = nullptr;

	IConsoleObject* PlayersCommand = nullptr;
	IConsoleObject* RenderCommand = nullptr;
	IConsoleObject* WindowCommand = nullptr;
	IConsoleObject* PresetCommand = nullptr;
	IConsoleObject* OverlayProbeCommand = nullptr;
	IConsoleObject* CameraStageCommand = nullptr;
	IConsoleObject* CameraStatusCommand = nullptr;
	IConsoleObject* CameraStopCommand = nullptr;
	IConsoleObject* CameraTrackCommand = nullptr;
	IConsoleObject* CameraOrbitCommand = nullptr;
	IConsoleObject* CameraLensCommand = nullptr;

	// The markers capture.OverlayProbe is showing, by player number. Weak: the viewport's overlay slot owns
	// the widgets, so a viewport torn down with its world takes them with it.
	struct FOverlayProbeMarkers
	{
		TWeakObjectPtr<UGameViewportClient> ViewportClient;
		TWeakPtr<SWidget> RegisteredMarker;
		TWeakPtr<SWidget> UnregisteredMarker;
	};
	TMap<int32, FOverlayProbeMarkers> OverlayProbes;
};
