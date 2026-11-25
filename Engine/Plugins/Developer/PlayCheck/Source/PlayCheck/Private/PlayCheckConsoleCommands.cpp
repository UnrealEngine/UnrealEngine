// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckConsoleCommands.h"
#include "PlayCheckModule.h"
#include "PlayCheckBurstManager.h"
#include "PlayCheckCameraDirectorSubsystem.h"
#include "PlayCheckCaptureSubsystem.h"
#include "PlayCheckOverlayRegistry.h"
#include "PlayCheckPlayers.h"
#include "PlayCheckSessionControl.h"
#include "PlayCheckSessionPreset.h"
#include "PlayCheckSessionTypes.h"
#include "PlayCheckSceneParsing.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Slate/SceneViewport.h"
#include "Slate/SGameLayerManager.h"
#include "Styling/CoreStyle.h"
#include "UnrealClient.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/SWindow.h"

#if WITH_EDITOR
#include "Editor.h"
#endif

// Strict number and flag parsing, shared with the scene console commands.
using UE::PlayCheckScene::ParseFiniteNumber;
using UE::PlayCheckScene::ParseWholeNumber;
using UE::PlayCheckScene::ParseFlag;

// A shot's seconds budget narrowed as the director takes it, clamped first while it is still a double:
// past float range the narrowing is undefined behaviour, which the director's own clamp would then read
// as a non-finite budget.
static float NarrowShotSeconds(const TCHAR* const VerbName, const double Seconds)
{
	const double Ceiling = static_cast<double>(UPlayCheckCameraDirectorSubsystem::MaxShotSeconds);
	if (Seconds > Ceiling)
	{
		UE_LOGF(LogPlayCheck, Warning, "%ls: seconds=%g clamped to the ceiling of %g", VerbName, Seconds, Ceiling);
	}
	return static_cast<float>(FMath::Min(Seconds, Ceiling));
}

static bool ParseFiniteTriplet(const FString& Value, double& OutFirst, double& OutSecond, double& OutThird)
{
	// Empty components are kept, so `1,,2,3` is refused rather than read as 1,2,3.
	TArray<FString> Parts;
	Value.ParseIntoArray(Parts, TEXT(","), false);
	if (Parts.Num() != 3)
	{
		return false;
	}
	return ParseFiniteNumber(Parts[0], OutFirst)
		&& ParseFiniteNumber(Parts[1], OutSecond)
		&& ParseFiniteNumber(Parts[2], OutThird);
}

// capture.OverlayProbe's marker geometry. Sized in the viewport's own pixels: the game layer scales its content
// by a resolution-based UI scale (about 0.45 in a 640x484 client window under the default DPI curve), which
// would shrink a fixed size in Slate units to a different pixel count in every window, and the probe counts
// pixels.
static constexpr float OverlayProbeMarkerWidth = 200.0f;
static constexpr float OverlayProbeMarkerHeight = 120.0f;
static constexpr float OverlayProbeMarkerInset = 40.0f;
// Above anything a project adds to the viewport, so neither marker is covered.
static constexpr int32 OverlayProbeZOrder = 10000;

// One solid marker, inset from the top corner HorizontalAlignment names. The outer scaler undoes the game
// layer's UI scale so the marker is exactly OverlayProbeMarkerWidth x OverlayProbeMarkerHeight viewport pixels,
// and it never takes the mouse.
static TSharedRef<SWidget> MakeOverlayProbeMarker(const FLinearColor& Color, const EHorizontalAlignment HorizontalAlignment,
	const TSharedRef<SGameLayerManager>& GameLayerManager)
{
	const TWeakPtr<SGameLayerManager> WeakGameLayerManager = GameLayerManager;
	const FMargin Inset = HorizontalAlignment == HAlign_Left
		? FMargin(OverlayProbeMarkerInset, OverlayProbeMarkerInset, 0.0f, 0.0f)
		: FMargin(0.0f, OverlayProbeMarkerInset, OverlayProbeMarkerInset, 0.0f);
	return SNew(SDPIScaler)
		.Visibility(EVisibility::HitTestInvisible)
		.DPIScale_Lambda([WeakGameLayerManager]()
		{
			// The marker lives in the game layer's own hierarchy, so the layer outlives every paint of it.
			const TSharedPtr<SGameLayerManager> PinnedGameLayerManager = WeakGameLayerManager.Pin();
			check(PinnedGameLayerManager.IsValid());
			return 1.0f / PinnedGameLayerManager->GetGameViewportUIScale();
		})
		[
			SNew(SBox)
			.HAlign(HorizontalAlignment)
			.VAlign(VAlign_Top)
			.Padding(Inset)
			[
				SNew(SBox)
				.WidthOverride(OverlayProbeMarkerWidth)
				.HeightOverride(OverlayProbeMarkerHeight)
				[
					SNew(SBorder)
					.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
					.BorderBackgroundColor(Color)
				]
			]
		];
}

// Takes a camera verb's player keys out of its arguments, so the verb's own parser never sees them:
// player=N[,N...] names the players to act on, and subject_player=N (camera.stage only, when
// OutSubjectPlayer is given) the player whose pawn to film. Parsed as strictly as capture.start's
// player=; false, with the reason logged, on a malformed value.
static bool ExtractCameraPlayerKeys(const TCHAR* const VerbName, TArray<FString>& Args, TArray<int32>& OutPlayers,
	int32* const OutSubjectPlayer)
{
	for (int32 ArgIndex = Args.Num() - 1; ArgIndex >= 0; --ArgIndex)
	{
		FString Key;
		FString Value;
		if (!Args[ArgIndex].Split(TEXT("="), &Key, &Value))
		{
			continue;
		}
		Key = Key.ToLower();
		if (Key == TEXT("player"))
		{
			// Empty components are kept, so `2,,3` is refused rather than read as 2,3.
			TArray<FString> PlayerTexts;
			Value.ParseIntoArray(PlayerTexts, TEXT(","), false);
			if (PlayerTexts.IsEmpty())
			{
				UE_LOGF(LogPlayCheck, Error, "%ls: player= needs a player number or a comma list of them such as player=2,3", VerbName);
				return false;
			}
			for (const FString& PlayerText : PlayerTexts)
			{
				int32 PlayerNumber = INDEX_NONE;
				if (!ParseWholeNumber(PlayerText, PlayerNumber) || PlayerNumber < 0)
				{
					UE_LOGF(LogPlayCheck, Error,
						"%ls: player must be a player number of zero or more, or a comma list of them such as player=2,3, got '%ls' -- playcheck.players lists the live numbers",
						VerbName, *Value);
					return false;
				}
				OutPlayers.AddUnique(PlayerNumber);
			}
			Args.RemoveAt(ArgIndex);
		}
		else if (Key == TEXT("subject_player") && OutSubjectPlayer != nullptr)
		{
			if (!ParseWholeNumber(Value, *OutSubjectPlayer) || *OutSubjectPlayer < 0)
			{
				UE_LOGF(LogPlayCheck, Error, "%ls: subject_player must be a player number of zero or more, got '%ls'", VerbName, *Value);
				return false;
			}
			Args.RemoveAt(ArgIndex);
		}
	}
	return true;
}

// One camera director a verb acts on, and the number of the player whose world it lives in (INDEX_NONE for
// a play world no PIE or Game context names, such as an automation world).
struct FCameraVerbTarget
{
	int32 PlayerNumber = INDEX_NONE;
	UPlayCheckCameraDirectorSubsystem* Director = nullptr;
};

// The directors a camera verb acts on, logging the reason when there are none. player= wins; otherwise the
// world the console handed us when it is a play world -- typed in a client's own console, that client -- and
// otherwise the default player, through the resolver. `-ExecCmds` with no local player hands the console the
// EDITOR world (UnrealEngine.cpp:2793), and staging there would dirty a level someone is editing, so an editor
// world is never acted on. False when nothing is playing, a named player is not, or a world is being cleaned up
// and its subsystems are already gone -- a timing a console command (or -ExecCmds) can hit, not a defect.
static bool ResolveCameraTargets(UWorld* const HandedWorld, const TArray<int32>& PlayerNumbers, const TCHAR* const VerbName,
	TArray<FCameraVerbTarget>& OutTargets)
{
	TArray<UWorld*> Worlds;
	TArray<int32> Numbers;
	FString Error;
	if (!PlayerNumbers.IsEmpty())
	{
		TArray<FPlayCheckPlayer> Players;
		if (!UE::PlayCheck::ResolvePlayers(PlayerNumbers, Players, Error))
		{
			UE_LOGF(LogPlayCheck, Error, "%ls: %ls", VerbName, *Error);
			return false;
		}
		for (const FPlayCheckPlayer& Player : Players)
		{
			Worlds.Add(Player.World.Get());
			Numbers.Add(Player.Number);
		}
	}
	else if (HandedWorld != nullptr && (HandedWorld->WorldType == EWorldType::PIE || HandedWorld->WorldType == EWorldType::Game))
	{
		FPlayCheckPlayer TypedInPlayer;
		Worlds.Add(HandedWorld);
		Numbers.Add(UE::PlayCheck::FindPlayerForWorld(*HandedWorld, TypedInPlayer) ? TypedInPlayer.Number : INDEX_NONE);
	}
	else
	{
		TArray<FPlayCheckPlayer> DefaultPlayers;
		const bool bResolved = UE::PlayCheck::ResolvePlayers(TArray<int32>(), DefaultPlayers, Error);
		check(bResolved);
		for (const FPlayCheckPlayer& Player : DefaultPlayers)
		{
			Worlds.Add(Player.World.Get());
			Numbers.Add(Player.Number);
		}
	}
	if (Worlds.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Error, "%ls: no PIE or Game world is live -- start play first", VerbName);
		return false;
	}
	for (int32 WorldIndex = 0; WorldIndex < Worlds.Num(); ++WorldIndex)
	{
		UWorld* const PlayWorld = Worlds[WorldIndex];
		check(PlayWorld);
		UPlayCheckCameraDirectorSubsystem* const Director = PlayWorld->GetSubsystem<UPlayCheckCameraDirectorSubsystem>();
		if (Director == nullptr)
		{
			UE_LOGF(LogPlayCheck, Error,
				"%ls: world '%ls' is being torn down and has no camera director any more -- run it once play has started again",
				VerbName, *PlayWorld->GetName());
			return false;
		}
		OutTargets.Add({ Numbers[WorldIndex], Director });
	}
	return true;
}

// Every player a verb amending its armed shot names is checked before any changes, as the camera toolset's verbs do: the
// director refuses a player with no armed shot, or with its staged camera destroyed (ending that shot), only on reaching it,
// after the players before it had already changed. False, logging the first such player, when any is.
static bool RequireArmedCameraTargets(const TArray<FCameraVerbTarget>& Targets, const TCHAR* const VerbName)
{
	for (const FCameraVerbTarget& Target : Targets)
	{
		if (!Target.Director->IsShotArmed())
		{
			UE_LOGF(LogPlayCheck, Error, "%ls: player %d has no armed shot -- camera.stage one for it first; no player was changed",
				VerbName, Target.PlayerNumber);
			return false;
		}
		if (Target.Director->GetStagedCamera() == nullptr)
		{
			UE_LOGF(LogPlayCheck, Error,
				"%ls: player %d's staged camera no longer exists, so its shot is ending -- camera.stage for it again; no player was changed",
				VerbName, Target.PlayerNumber);
			return false;
		}
	}
	return true;
}

FPlayCheckConsoleCommands::FPlayCheckConsoleCommands()
{
	StartCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("capture.start"),
		TEXT("capture.start <tag> [seconds=N] [pacing=realtime|worldtime] [fps=N] [timing=dilation|fixed|realtime] [fixed_fps=N] [slomo=F] "
		     "[realtime=1] [record_fps=N] [bitrate_kbps=N] [sample_every=N] [stills=auto|sheets|none] [every=N] "
		     "[sheet_cols=N] [sheet_rows=N] [tile_width=N] [tile_height=N] [playback_fps=N] "
		     "[overview_tiles=N] [overview_tile_height=N] [overview_cols=N] "
		     "[warmup_frames=N] [res=WxH|native] [show_ui=0|1] [timecode=0|1] [timecode_scale=N] "
		     "[camera_telemetry=0|1] [input_data=0|1] [input_burn_in=0|1] [settle_lighting=0|1] [label=S] [player=N[,N...]]\n"
		     "Flags take 0, 1, true or false.\n"
		     "res=WxH films every player at that size (default 1920x1080; even, 320..4096 by 180..2304); res=native "
		     "films each viewport at its own size. show_ui=1 films the viewport as shown at its on-screen size, and "
		     "cannot be combined with res=WxH.\n"
		     "Begin a capture. With seconds=N it stops itself after N seconds -- of wall clock, or under "
		     "timing=fixed of world time, round(N * fixed_fps) ticks, which can take far longer to film; "
		     "without, end it with capture.stop. Artifacts land under <Project>/Saved/Capture/<tag>/<timestamp>/.\n"
		     "pacing= replaces timing= (deprecated, read only without it): worldtime advances every world exactly 1/fps "
		     "times its time dilation per engine frame (timing=fixed at fixed_fps=fps), realtime records at wall-clock speed at fps; fps defaults to 30.\n"
		     "Every key is a property of FPlayCheckCaptureOptions (Python: unreal.PlayCheckCaptureOptions, "
		     "same names) and is validated by the same rules as StartCapture.\n"
		     "overview_tiles (default 12) writes ONE extra strided sheet spanning the whole run "
		     "beside the dense sheets, sized by overview_tile_height (default 180) in an "
		     "overview_cols-wide grid (default 4); overview_tiles=0 writes no overview sheet.\n"
		     "camera_telemetry (default 1) burns the staged camera's lens position, rotation, "
		     "field of view, and the subject's identity, distance and bearing into every frame, "
		     "beside the timecode. Turn it off for presentation-quality footage: it suppresses "
		     "the PIXELS only, and manifest.json's per-frame camera fields are written either way.\n"
		     "input_data (default 1) publishes the inputs PlayCheck injected into the filmed player in manifest.json: "
		     "each frame_timings[] row's input_held, input_events and input_unregistered, and the top-level input "
		     "object. input_data=0 writes them as null.\n"
		     "input_burn_in (default 1) puts the inputs in this capture's pixels: timing=realtime turns the live input "
		     "display on for the capture's duration (even with capture.InputDisplay 0) in every filmed window PlayCheck "
		     "drives, so the mp4 and its stills record it; timing=fixed or dilation burns it into the saved frames after capture.\n"
		     "player= names the players to film by the number in their PIE window titles (Client 2 is 2), one "
		     "number or a comma list such as player=2,3; playcheck.players lists the live numbers. Without it, "
		     "capture.start films the player whose window it was typed in, and typed in the editor's Output Log "
		     "it films the first client."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateRaw(this, &FPlayCheckConsoleCommands::OnStartCommand));

	StopCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("capture.stop"),
		TEXT("capture.stop -- end the in-flight capture, compose contact sheets, and emit the mp4."),
		FConsoleCommandWithArgsDelegate::CreateRaw(this, &FPlayCheckConsoleCommands::OnStopCommand));

	StatusCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("capture.status"),
		TEXT("capture.status -- report the capture lifecycle state and the active run token."),
		FConsoleCommandWithArgsDelegate::CreateRaw(this, &FPlayCheckConsoleCommands::OnStatusCommand));

	ComposeCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("capture.compose"),
		TEXT("capture.compose <reel|sidebyside> <run-dir> <run-dir> [...] -- re-encode finished Fixed or "
		     "Dilation runs from their PNG frames into one H.264 mp4 under Saved/Capture/_compose/. "
		     "Inputs are run directories holding manifest.json; an .mp4 or a Realtime run is refused. "
		     "sidebyside takes exactly 2 inputs. Blocks until the encode finishes."),
		FConsoleCommandWithArgsDelegate::CreateRaw(this, &FPlayCheckConsoleCommands::OnComposeCommand));

	PlayersCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("playcheck.players"),
		TEXT("playcheck.players -- list every live player of the play session, one line each, ascending by the "
		     "number in its PIE window title: its role (DedicatedServer, ListenHost, Client or Standalone), net "
		     "mode, its viewport's size (the size a capture films it at; no without one), its render mode, render "
		     "fraction and Light show flags, whether its world is rendering, its window's size "
		     "and position (and whether that window is the main editor window or minimized), its world, its pawn "
		     "and whether it has a local controller, and which player an empty player= picks. These are the "
		     "numbers capture.start's player= takes, and the facts the ListPlayers tool reports. Starts and "
		     "changes nothing."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateRaw(this, &FPlayCheckConsoleCommands::OnPlayersCommand));

	RenderCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("playcheck.render"),
		TEXT("playcheck.render <full|light|headless> [player=N[,N...]] -- switch players' render modes live, the "
		     "SetRenderMode tool's console form.\n"
		     "full: renders as always.\n"
		     "light: Lumen global illumination, Lumen reflections and virtual-shadow-map caching off in that client's "
		     "own show flags, and its render width capped at playcheck.LightMaxRenderWidth (default 1280), upscaled to "
		     "the window. Cheaper, still filmable.\n"
		     "headless: two tiny frames, then world rendering off and the client's view histories released; its HUD "
		     "still draws, and it keeps simulating, animating and taking input like a rendered client, but cannot be "
		     "filmed until it is switched to light or full. A loading screen turning world rendering back on is undone.\n"
		     "The first switch of a play session also sizes each window's scene buffers to that window "
		     "(r.SceneRenderTargetResizeMethodForceOverride 1 and r.SceneRenderTargetResizeMethod 0); everything is "
		     "handed back when play ends.\n"
		     "player=N[,N...] names the players by the number in their PIE window titles (Client 2 is 2); "
		     "playcheck.players lists them with their modes, render fractions and show flags. Without it, typed in a "
		     "client's own console it acts on that client, and from the Output Log on the first client. Every player "
		     "is checked before any switches; the dedicated server has no viewport and is refused."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateRaw(this, &FPlayCheckConsoleCommands::OnRenderCommand));

	WindowCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("playcheck.window"),
		TEXT("playcheck.window [player=N] rect=X,Y,W,H | minimize | restore -- move, resize, minimize or restore one client's "
		     "window live, the ArrangeWindows tool's console form.\n"
		     "rect=X,Y,W,H: the window's top-left corner at X,Y in desktop pixels, its client area (the viewport, the size a "
		     "capture films at) W by H, each 1..16384; the rect must touch a monitor's work area.\n"
		     "minimize: the client keeps running and draws nothing. restore: brings a minimized window back.\n"
		     "player=N names the client by the number in its PIE window title (Client 2 is 2); playcheck.players lists them "
		     "with their windows. Without it, typed in a client's own console it acts on that client, and from the Output Log "
		     "on the first client. The dedicated server has no window, and the client playing in the level editor's viewport "
		     "is refused: its window is the editor itself. A window is never closed (closing one ends the whole session). The "
		     "window positions the editor saves when play ends are put back to what they were before PlayCheck placed any."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateRaw(this, &FPlayCheckConsoleCommands::OnWindowCommand));

	PresetCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("playcheck.preset"),
		TEXT("playcheck.preset save | clear | show -- your own PlayCheck layout for a plain Play.\n"
		     "save: stores the running session's per-client render modes and floating-window rects (a minimized window keeps "
		     "its mode but no rect) and turns the preset on, so every later Play opens each client that way from its window's "
		     "creation, until it is cleared.\n"
		     "clear: turns the preset off and empties it; Play is untouched again.\n"
		     "show: logs the preset.\n"
		     "It is stored per user and per project (EditorPerProjectUserSettings, PlayCheck Session Preset), off until "
		     "someone saves one, and never applied to a session StartSession starts."),
		FConsoleCommandWithArgsDelegate::CreateRaw(this, &FPlayCheckConsoleCommands::OnPresetCommand));

	OverlayProbeCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("capture.OverlayProbe"),
		TEXT("capture.OverlayProbe player=N on|off -- shows a PlayCheck-owned marker in player N's window, "
		     "registered for exclusion, plus an unregistered marker standing in for game UI, to check that saved "
		     "show-UI frames leave PlayCheck's overlays out and keep everything else. on puts a solid magenta "
		     "(255,0,255) marker of 200x120 viewport pixels 40 pixels in from the top-left corner of the player's "
		     "viewport, registered with the overlay registry, and a solid cyan (0,255,255) marker of the same size "
		     "40 pixels in from the top-right corner, not registered. A Fixed or Dilation capture with show_ui=1 "
		     "should then hold the cyan marker and no magenta, a show_ui=0 capture neither, and a Realtime capture "
		     "both. off removes both markers. A player with no viewport, such as a dedicated server, is refused."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateRaw(this, &FPlayCheckConsoleCommands::OnOverlayProbeCommand));

	CameraStageCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("camera.stage"),
		TEXT("camera.stage [actor=<name-substring>] [class=<class-path>] [socket=<name>] "
		     "[offset=<X,Y,Z>] [rotation=<P,Y,R>] [frames=<N>] [seconds=<N>] "
		     "[on_subject_lost=hold|end|fallback] [fallback_location=<X,Y,Z>] [fallback_rotation=<P,Y,R>] "
		     "[subject_player=N] [player=N[,N...]]\n"
		     "Spawn a capture-owned camera into the LIVE play world, make it the view target, and "
		     "hold the offset rigidly to the resolved subject until a budget expires. Offsets are "
		     "Unreal units and degrees. End it with camera.stop; whichever of frames/seconds is "
		     "reached first ends it on its own. Without seconds= or a positive frames= it lasts 5 world "
		     "seconds; frames= alone budgets on frames only. subject_player=N films player N's own pawn as each "
		     "filming player's world replicates it (matched by player id, never a bot); class= then filters it, "
		     "defaulting to /Script/Engine.Pawn, and actor= is refused.\n"
		     "player=N[,N...] acts on those players' directors, by the number in their PIE window titles; without it "
		     "the verb acts on the window it was typed in, and typed in the editor's Output Log on the first client."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateRaw(
			this, &FPlayCheckConsoleCommands::OnCameraStageCommand));

	CameraStatusCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("camera.status"),
		TEXT("camera.status [player=N[,N...]] -- report the staged shot as JSON-shaped facts, including the nested "
		     "framing_diagnostics object carrying the three per-tick framing measurements (does "
		     "the subject project inside the frame, did the lens-to-subject distance hold its "
		     "band, did the subject handle stay valid) and their rolling per-shot counts. Those "
		     "are DIAGNOSTICS: none of them can fail, end or alter a capture. No verdict. With several "
		     "players it logs one line each.\n"
		     "player=N[,N...] acts on those players' directors, by the number in their PIE window titles; without it "
		     "the verb acts on the window it was typed in, and typed in the editor's Output Log on the first client."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateRaw(
			this, &FPlayCheckConsoleCommands::OnCameraStatusCommand));

	CameraStopCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("camera.stop"),
		TEXT("camera.stop [player=N[,N...]] -- end the staged shot, hand back the view target and the controller's "
		     "auto-manage flag as they were recorded at stage time, and destroy the staged camera.\n"
		     "player=N[,N...] acts on those players' directors, by the number in their PIE window titles; without it "
		     "the verb acts on the window it was typed in, and typed in the editor's Output Log on the first client."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateRaw(
			this, &FPlayCheckConsoleCommands::OnCameraStopCommand));

	CameraTrackCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("camera.track"),
		TEXT("camera.track [offset=<X,Y,Z>] [rotation=<P,Y,R>] [anchor=bounds|origin] "
		     "[anchor_offset=<X,Y,Z>] [anchor_space=local|world] [radius=<uu>] [frames=<N>] [seconds=<N>] [player=N[,N...]]\n"
		     "Amend the armed shot's rigid-offset follow and its framing. Merges into the running "
		     "shot rather than restarting it, so a field left out keeps whatever the shot had. "
		     "anchor=bounds frames on the subject's COLLISION bounds, or with nothing colliding on its "
		     "drawn extent, else its origin; radius=0 uses the offset verbatim. frames= and seconds= "
		     "only extend a clock the shot already runs on. Unreal units and degrees.\n"
		     "player=N[,N...] acts on those players' directors, by the number in their PIE window titles; without it "
		     "the verb acts on the window it was typed in, and typed in the editor's Output Log on the first client."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateRaw(
			this, &FPlayCheckConsoleCommands::OnCameraTrackCommand));

	CameraOrbitCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("camera.orbit"),
		TEXT("camera.orbit [radius=<uu>] [arc=<deg>] [elevation=<deg>] [aim_offset=P,Y,R] [frames=<N>] [seconds=<N>] [player=N[,N...]]\n"
		     "Swing the camera around the framing anchor at a FIXED radius. arc is the TOTAL "
		     "degrees over the shot, not a rate. The first orbit on a shot starts at the staged "
		     "lens's bearing and takes a radius or elevation left out from the staged lens; with both "
		     "left out it takes the lens's aim too, so arming moves nothing. Otherwise, and with "
		     "aim_offset=0,0,0, it looks straight at the anchor. The subject is never rotated. "
		     "Merges into the running shot; frames= and seconds= only extend a clock it already runs on.\n"
		     "player=N[,N...] acts on those players' directors, by the number in their PIE window titles; without it "
		     "the verb acts on the window it was typed in, and typed in the editor's Output Log on the first client."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateRaw(
			this, &FPlayCheckConsoleCommands::OnCameraOrbitCommand));

	CameraLensCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("camera.lens"),
		TEXT("camera.lens [fov=<deg>] [aspect=<ratio>] [constrain_aspect=0|1] "
		     "[projection=perspective|orthographic] [ortho_width=<uu>] [near=<uu>] [player=N[,N...]]\n"
		     "Amend the armed shot's GEOMETRIC lens. fov= is the HORIZONTAL field of view, "
		     "constrained or not. The staged camera starts unconstrained and fills the viewport, "
		     "so the window's height decides how much shows above and below. An explicit aspect "
		     "constrains to that ratio, so the framing is identical whatever the window size. "
		     "constrain_aspect=1 constrains at the aspect in force -- the camera's 16:9 default "
		     "when none was named; constrain_aspect=0 lifts the constraint, even after an aspect "
		     "was named, and that aspect then only waits for a later constrain_aspect=1. "
		     "near= is taken at the engine "
		     "near-clipping-plane global and handed back on stop. There is no far= key, and no "
		     "depth-of-field, focus or exposure control here. Every client shares that one near plane, so a "
		     "near= different from the one another player's shot holds is refused naming that player.\n"
		     "player=N[,N...] acts on those players' directors, by the number in their PIE window titles; without it "
		     "the verb acts on the window it was typed in, and typed in the editor's Output Log on the first client."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateRaw(
			this, &FPlayCheckConsoleCommands::OnCameraLensCommand));
}

FPlayCheckConsoleCommands::~FPlayCheckConsoleCommands()
{
	// The module resets the overlay registry after this object, so the probe's markers are still unregistered
	// from it here.
	TArray<int32> ProbedPlayerNumbers;
	OverlayProbes.GetKeys(ProbedPlayerNumbers);
	for (const int32 PlayerNumber : ProbedPlayerNumbers)
	{
		RemoveOverlayProbe(PlayerNumber);
	}

	IConsoleManager::Get().UnregisterConsoleObject(StartCommand);
	IConsoleManager::Get().UnregisterConsoleObject(StopCommand);
	IConsoleManager::Get().UnregisterConsoleObject(StatusCommand);
	IConsoleManager::Get().UnregisterConsoleObject(ComposeCommand);
	IConsoleManager::Get().UnregisterConsoleObject(PlayersCommand);
	IConsoleManager::Get().UnregisterConsoleObject(RenderCommand);
	IConsoleManager::Get().UnregisterConsoleObject(WindowCommand);
	IConsoleManager::Get().UnregisterConsoleObject(PresetCommand);
	IConsoleManager::Get().UnregisterConsoleObject(OverlayProbeCommand);
	IConsoleManager::Get().UnregisterConsoleObject(CameraStageCommand);
	IConsoleManager::Get().UnregisterConsoleObject(CameraStatusCommand);
	IConsoleManager::Get().UnregisterConsoleObject(CameraStopCommand);
	IConsoleManager::Get().UnregisterConsoleObject(CameraTrackCommand);
	IConsoleManager::Get().UnregisterConsoleObject(CameraOrbitCommand);
	IConsoleManager::Get().UnregisterConsoleObject(CameraLensCommand);
}

bool FPlayCheckConsoleCommands::ParseCameraOptions(const TArray<FString>& Args,
	FPlayCheckCameraStageOptions& Options)
{
	for (int32 ArgIndex = 0; ArgIndex < Args.Num(); ++ArgIndex)
	{
		FString Key;
		FString Value;
		if (!Args[ArgIndex].Split(TEXT("="), &Key, &Value) || Key.IsEmpty() || Value.IsEmpty())
		{
			UE_LOGF(LogPlayCheck, Error,
				"camera.stage: expected key=value, got '%ls'", *Args[ArgIndex]);
			return false;
		}

		Key = Key.ToLower();
		if (Key == TEXT("actor"))       { Options.ActorNameFilter = Value; }
		else if (Key == TEXT("class"))  { Options.ActorClassPath = Value; Options.bActorClassSet = true; }
		else if (Key == TEXT("socket")) { Options.SocketName = FName(*Value); }
		else if (Key == TEXT("offset"))
		{
			double OffsetX = 0.0;
			double OffsetY = 0.0;
			double OffsetZ = 0.0;
			if (!ParseFiniteTriplet(Value, OffsetX, OffsetY, OffsetZ))
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.stage: offset must be three finite numbers as X,Y,Z, got '%ls'", *Value);
				return false;
			}
			Options.Offset = FVector(OffsetX, OffsetY, OffsetZ);
		}
		else if (Key == TEXT("rotation"))
		{
			double Pitch = 0.0;
			double Yaw = 0.0;
			double Roll = 0.0;
			if (!ParseFiniteTriplet(Value, Pitch, Yaw, Roll))
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.stage: rotation must be three finite numbers as Pitch,Yaw,Roll, got '%ls'", *Value);
				return false;
			}
			Options.OffsetRotation = FRotator(Pitch, Yaw, Roll);
		}
		else if (Key == TEXT("frames"))
		{
			int32 Frames = 0;
			if (!ParseWholeNumber(Value, Frames) || Frames < 0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.stage: frames must be a whole number of zero or more, got '%ls'", *Value);
				return false;
			}
			Options.Frames = Frames;
		}
		else if (Key == TEXT("seconds"))
		{
			double Seconds = 0.0;
			if (!ParseFiniteNumber(Value, Seconds) || Seconds < 0.0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.stage: seconds must be a finite number of zero or more, got '%ls'", *Value);
				return false;
			}
			Options.Seconds = NarrowShotSeconds(TEXT("camera.stage"), Seconds);
			Options.bSecondsSet = true;
		}
		else if (Key == TEXT("on_subject_lost"))
		{
			const FString PolicyValue = Value.ToLower();
			if (PolicyValue == TEXT("hold"))
			{
				Options.SubjectLostPolicy = EPlayCheckSubjectLostPolicy::Hold;
			}
			else if (PolicyValue == TEXT("end"))
			{
				Options.SubjectLostPolicy = EPlayCheckSubjectLostPolicy::End;
			}
			else if (PolicyValue == TEXT("fallback"))
			{
				Options.SubjectLostPolicy = EPlayCheckSubjectLostPolicy::FallbackTransform;
			}
			else
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.stage: on_subject_lost must be 'hold', 'end' or 'fallback', got '%ls'", *Value);
				return false;
			}
		}
		else if (Key == TEXT("fallback_location"))
		{
			double FallbackX = 0.0;
			double FallbackY = 0.0;
			double FallbackZ = 0.0;
			if (!ParseFiniteTriplet(Value, FallbackX, FallbackY, FallbackZ))
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.stage: fallback_location must be three finite numbers as X,Y,Z, got '%ls'", *Value);
				return false;
			}
			Options.FallbackLocation = FVector(FallbackX, FallbackY, FallbackZ);
			Options.bFallbackLocationSupplied = true;
			Options.bFallbackTransformSupplied = true;
		}
		else if (Key == TEXT("fallback_rotation"))
		{
			double FallbackPitch = 0.0;
			double FallbackYaw = 0.0;
			double FallbackRoll = 0.0;
			if (!ParseFiniteTriplet(Value, FallbackPitch, FallbackYaw, FallbackRoll))
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.stage: fallback_rotation must be three finite numbers as Pitch,Yaw,Roll, got '%ls'", *Value);
				return false;
			}
			Options.FallbackRotation = FRotator(FallbackPitch, FallbackYaw, FallbackRoll);
			Options.bFallbackTransformSupplied = true;
		}
		else
		{
			UE_LOGF(LogPlayCheck, Error, "camera.stage: unknown option '%ls'", *Key);
			return false;
		}
	}

	// Refused BEFORE anything is staged, naming the missing option: a fallback policy with
	// nothing to fall back to would silently degrade to holding.
	//
	// The LOCATION is what the test asks about, not "some part of a transform". fallback_rotation
	// alone used to satisfy this refusal and arm a fallback whose location was ZeroVector -- the
	// world origin -- so the shot silently teleported the lens to the origin on subject loss, which
	// is exactly the "quietly did something other than what it was told" case the verb refuses.
	if (Options.SubjectLostPolicy == EPlayCheckSubjectLostPolicy::FallbackTransform
		&& !Options.bFallbackLocationSupplied)
	{
		UE_LOGF(LogPlayCheck, Error,
			"camera.stage: on_subject_lost=fallback needs a fallback transform and 'fallback_location' was not supplied (a fallback_rotation on its own would put the lens at the world origin)");
		return false;
	}

	// Name nothing and TActorIterator's FIRST actor is staged -- in practice a WorldSettings, a
	// GameModeBase or whatever light the level happens to hold -- and it is logged as a success. A
	// perfectly framed wrong subject is indistinguishable from a correct shot, so a query that names
	// neither the class nor the name is refused rather than answered. The StageCamera tool always
	// requires a class, so the exposure is this verb alone.
	// Keyed on whether class= was typed, not on its spelling: `class=Actor` resolves to AActor too.
	if (Options.ActorNameFilter.IsEmpty() && !Options.bActorClassSet)
	{
		UE_LOGF(LogPlayCheck, Error,
			"camera.stage: name nothing and you get the first actor in iteration order -- pass actor=<name-substring> or class=<class-path>");
		return false;
	}

	// A shot ends on whichever budget runs out first, so the default seconds would silently cut a
	// frames= shot short.
	if (Options.Frames > 0 && !Options.bSecondsSet)
	{
		Options.Seconds = 0.0f;
	}
	if (Options.Frames <= 0 && Options.Seconds <= 0.0f)
	{
		UE_LOGF(LogPlayCheck, Error,
			"camera.stage: a shot needs frames= or seconds= to be greater than zero; both were zero");
		return false;
	}
	return true;
}

void FPlayCheckConsoleCommands::OnCameraStageCommand(const TArray<FString>& Args, UWorld* World)
{
	TArray<FString> VerbArgs = Args;
	TArray<int32> PlayerNumbers;
	int32 SubjectPlayer = INDEX_NONE;
	if (!ExtractCameraPlayerKeys(TEXT("camera.stage"), VerbArgs, PlayerNumbers, &SubjectPlayer))
	{
		return;
	}
	if (SubjectPlayer >= 0)
	{
		const bool bActorNamed = VerbArgs.ContainsByPredicate([](const FString& Arg) { return Arg.StartsWith(TEXT("actor="), ESearchCase::IgnoreCase); });
		if (bActorNamed)
		{
			UE_LOGF(LogPlayCheck, Error, "camera.stage: subject_player=%d films that player's own pawn, so actor= must be left out", SubjectPlayer);
			return;
		}
		if (!VerbArgs.ContainsByPredicate([](const FString& Arg) { return Arg.StartsWith(TEXT("class="), ESearchCase::IgnoreCase); }))
		{
			VerbArgs.Add(TEXT("class=/Script/Engine.Pawn"));
		}
	}

	FPlayCheckCameraStageOptions Options;
	if (!ParseCameraOptions(VerbArgs, Options))
	{
		return;
	}

	TArray<FCameraVerbTarget> Targets;
	if (!ResolveCameraTargets(World, PlayerNumbers, TEXT("camera.stage"), Targets))
	{
		return;
	}

	// Found in memory first, which also takes a short name; a full path to a class that is not loaded yet
	// (a Blueprint's /Game/.../BP_Hero.BP_Hero_C) is then loaded, as the toolset's TSubclassOf parameter is.
	UClass* const FoundClass = UClass::TryFindTypeSlow<UClass>(Options.ActorClassPath);
	UClass* const SubjectActorClass = FoundClass != nullptr || !FPackageName::IsValidObjectPath(Options.ActorClassPath)
		? FoundClass
		: StaticLoadClass(AActor::StaticClass(), nullptr, *Options.ActorClassPath, nullptr, LOAD_NoWarn);
	if (SubjectActorClass == nullptr || !SubjectActorClass->IsChildOf(AActor::StaticClass()))
	{
		UE_LOGF(LogPlayCheck, Error,
			"camera.stage: class='%ls' is not an actor class that is loaded or can be loaded -- use a full path such as /Script/Engine.StaticMeshActor or /Game/Characters/BP_Hero.BP_Hero_C",
			*Options.ActorClassPath);
		return;
	}

	// Every player's subject is found and checked before any shot is staged, as the camera toolset's StageCamera does, so a
	// refusal stages nothing.
	TArray<USceneComponent*> SubjectComponents;
	for (const FCameraVerbTarget& Target : Targets)
	{
		USceneComponent* SubjectComponent = nullptr;
		if (SubjectPlayer >= 0)
		{
			FString Error;
			APawn* const SubjectPawn = UE::PlayCheck::FindPlayerPawnInWorld(SubjectPlayer, *Target.Director->GetWorld(), Error);
			if (SubjectPawn == nullptr || !SubjectPawn->IsA(SubjectActorClass))
			{
				UE_LOGF(LogPlayCheck, Error, "camera.stage: player %d: %ls -- no shot was staged", Target.PlayerNumber,
					SubjectPawn == nullptr ? *Error : *FString::Printf(TEXT("player %d's pawn %s is not a %s"), SubjectPlayer, *SubjectPawn->GetName(), *SubjectActorClass->GetName()));
				return;
			}
			SubjectComponent = Target.Director->ResolveSubjectComponentOnActor(*SubjectPawn, Options.SocketName);
		}
		else
		{
			SubjectComponent = Target.Director->ResolveSubjectComponent(SubjectActorClass, Options.ActorNameFilter, Options.SocketName);
		}
		if (SubjectComponent == nullptr)
		{
			UE_LOGF(LogPlayCheck, Error,
				"camera.stage: player %d: no actor of class '%ls' matched filter '%ls' -- no shot was staged",
				Target.PlayerNumber, *Options.ActorClassPath, *Options.ActorNameFilter);
			return;
		}
		FString Refusal;
		if (!Target.Director->CanStageCamera(SubjectComponent, Refusal))
		{
			UE_LOGF(LogPlayCheck, Error, "camera.stage: player %d: %ls -- no shot was staged", Target.PlayerNumber, *Refusal);
			return;
		}
		SubjectComponents.Add(SubjectComponent);
	}

	for (int32 TargetIndex = 0; TargetIndex < Targets.Num(); ++TargetIndex)
	{
		const FCameraVerbTarget& Target = Targets[TargetIndex];
		USceneComponent* const SubjectComponent = SubjectComponents[TargetIndex];
		const bool bStaged = Target.Director->StageCamera(SubjectComponent, Options.SocketName, Options.Offset,
			Options.OffsetRotation, Options.Frames, Options.Seconds);

		// The policy is a property of the shot, so it is applied to the shot the call above armed.
		// StageCamera's own signature is left byte-identical, because it is published and callers
		// already call it positionally.
		bool bPolicySet = false;
		if (bStaged)
		{
			bPolicySet = Target.Director->SetSubjectLostPolicy(Options.SubjectLostPolicy,
				Options.bFallbackTransformSupplied, Options.FallbackLocation, Options.FallbackRotation);
		}

		UE_LOGF(LogPlayCheck, Display,
			"camera.stage: player %d staged=%d subject='%ls' (%ls) socket='%ls' offset=%ls rotation=%ls frames=%d seconds=%.2f on_subject_lost=%ls policy_set=%d",
			Target.PlayerNumber, bStaged ? 1 : 0, *SubjectComponent->GetName(), *GetNameSafe(SubjectComponent->GetOwner()), *Options.SocketName.ToString(),
			*Options.Offset.ToString(), *Options.OffsetRotation.ToString(), Options.Frames, Options.Seconds,
			Options.SubjectLostPolicy == EPlayCheckSubjectLostPolicy::Hold ? TEXT("hold")
				: Options.SubjectLostPolicy == EPlayCheckSubjectLostPolicy::End ? TEXT("end")
				: TEXT("fallback"),
			bPolicySet ? 1 : 0);
		if (!bStaged)
		{
			// Past the checks above only the options refuse, and they refuse the first player alike.
			ensureMsgf(TargetIndex == 0, TEXT("camera.stage: player %d was refused after %d player(s) had been staged"), Target.PlayerNumber, TargetIndex);
			UE_LOGF(LogPlayCheck, Error, "camera.stage: refused for player %d -- no shot was staged", Target.PlayerNumber);
			return;
		}
	}
}

bool FPlayCheckConsoleCommands::ParseCameraTrackOptions(const TArray<FString>& Args,
	FPlayCheckCameraTrackRequest& Request)
{
	for (int32 ArgIndex = 0; ArgIndex < Args.Num(); ++ArgIndex)
	{
		FString Key;
		FString Value;
		if (!Args[ArgIndex].Split(TEXT("="), &Key, &Value) || Key.IsEmpty() || Value.IsEmpty())
		{
			UE_LOGF(LogPlayCheck, Error,
				"camera.track: expected key=value, got '%ls'", *Args[ArgIndex]);
			return false;
		}

		// Every branch below sets the request's companion for the field it consumed. That flag, and
		// not the value, is what tells the merge the caller NAMED this field -- so `camera.track
		// offset=...` no longer drags a default anchor, anchor offset and radius along with it.
		Key = Key.ToLower();
		if (Key == TEXT("offset"))
		{
			double OffsetX = 0.0;
			double OffsetY = 0.0;
			double OffsetZ = 0.0;
			if (!ParseFiniteTriplet(Value, OffsetX, OffsetY, OffsetZ))
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.track: offset must be three finite numbers as X,Y,Z, got '%ls'", *Value);
				return false;
			}
			Request.Offset = FVector(OffsetX, OffsetY, OffsetZ);
			Request.bOffsetSet = true;
		}
		else if (Key == TEXT("rotation"))
		{
			double Pitch = 0.0;
			double Yaw = 0.0;
			double Roll = 0.0;
			if (!ParseFiniteTriplet(Value, Pitch, Yaw, Roll))
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.track: rotation must be three finite numbers as Pitch,Yaw,Roll, got '%ls'", *Value);
				return false;
			}
			Request.OffsetRotation = FRotator(Pitch, Yaw, Roll);
			Request.bOffsetRotationSet = true;
		}
		else if (Key == TEXT("anchor"))
		{
			const FString AnchorValue = Value.ToLower();
			if (AnchorValue == TEXT("bounds"))
			{
				Request.Anchor = EPlayCheckFramingAnchor::StableBounds;
			}
			else if (AnchorValue == TEXT("origin"))
			{
				Request.Anchor = EPlayCheckFramingAnchor::ActorOrigin;
			}
			else
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.track: anchor must be 'bounds' or 'origin', got '%ls'", *Value);
				return false;
			}
			Request.bAnchorSet = true;
		}
		else if (Key == TEXT("anchor_offset"))
		{
			double AnchorOffsetX = 0.0;
			double AnchorOffsetY = 0.0;
			double AnchorOffsetZ = 0.0;
			if (!ParseFiniteTriplet(Value, AnchorOffsetX, AnchorOffsetY, AnchorOffsetZ))
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.track: anchor_offset must be three finite numbers as X,Y,Z, got '%ls'", *Value);
				return false;
			}
			Request.AnchorOffset = FVector(AnchorOffsetX, AnchorOffsetY, AnchorOffsetZ);
			Request.bAnchorOffsetSet = true;
		}
		else if (Key == TEXT("anchor_space"))
		{
			const FString SpaceValue = Value.ToLower();
			if (SpaceValue == TEXT("world"))
			{
				Request.bAnchorOffsetIsWorldSpace = true;
			}
			else if (SpaceValue == TEXT("local"))
			{
				Request.bAnchorOffsetIsWorldSpace = false;
			}
			else
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.track: anchor_space must be 'local' or 'world', got '%ls'", *Value);
				return false;
			}
			Request.bAnchorOffsetSpaceSet = true;
		}
		else if (Key == TEXT("radius"))
		{
			double Radius = 0.0;
			if (!ParseFiniteNumber(Value, Radius) || Radius < 0.0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.track: radius must be a finite number of zero or more Unreal units, got '%ls'", *Value);
				return false;
			}
			Request.FramingRadius = Radius;
			// Named even at zero: `radius=0` is the documented way to go back to taking the offset
			// at its own magnitude, and a companion driven by the VALUE could not express that.
			Request.bFramingRadiusSet = true;
		}
		else if (Key == TEXT("frames"))
		{
			int32 Frames = 0;
			if (!ParseWholeNumber(Value, Frames) || Frames < 0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.track: frames must be a whole number of zero or more, got '%ls'", *Value);
				return false;
			}
			Request.Frames = Frames;
		}
		else if (Key == TEXT("seconds"))
		{
			double Seconds = 0.0;
			if (!ParseFiniteNumber(Value, Seconds) || Seconds < 0.0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.track: seconds must be a finite number of zero or more, got '%ls'", *Value);
				return false;
			}
			Request.Seconds = NarrowShotSeconds(TEXT("camera.track"), Seconds);
		}
		else
		{
			UE_LOGF(LogPlayCheck, Error, "camera.track: unknown option '%ls'", *Key);
			return false;
		}
	}
	return true;
}

bool FPlayCheckConsoleCommands::ParseCameraOrbitOptions(const TArray<FString>& Args,
	FPlayCheckCameraOrbitRequest& Request)
{
	for (int32 ArgIndex = 0; ArgIndex < Args.Num(); ++ArgIndex)
	{
		FString Key;
		FString Value;
		if (!Args[ArgIndex].Split(TEXT("="), &Key, &Value) || Key.IsEmpty() || Value.IsEmpty())
		{
			UE_LOGF(LogPlayCheck, Error,
				"camera.orbit: expected key=value, got '%ls'", *Args[ArgIndex]);
			return false;
		}

		// As in the track parse above: the companion, not the value, records that the caller named
		// this field, so `camera.orbit radius=400 arc=90` cannot zero an armed elevation.
		Key = Key.ToLower();
		if (Key == TEXT("radius"))
		{
			double Radius = 0.0;
			if (!ParseFiniteNumber(Value, Radius) || Radius <= 0.0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.orbit: radius must be a finite, strictly positive number of Unreal units, got '%ls'", *Value);
				return false;
			}
			Request.Radius = Radius;
			Request.bRadiusSet = true;
		}
		else if (Key == TEXT("arc"))
		{
			double ArcDegrees = 0.0;
			if (!ParseFiniteNumber(Value, ArcDegrees))
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.orbit: arc must be a finite number of TOTAL degrees over the shot, got '%ls'", *Value);
				return false;
			}
			Request.ArcDegrees = ArcDegrees;
			// Named even at zero: `arc=0` is how a caller asks for an aim-only gimbal, and that is
			// a request rather than an absence.
			Request.bArcSet = true;
		}
		else if (Key == TEXT("elevation"))
		{
			double ElevationDegrees = 0.0;
			if (!ParseFiniteNumber(Value, ElevationDegrees))
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.orbit: elevation must be a finite number of degrees, got '%ls'", *Value);
				return false;
			}
			Request.ElevationDegrees = ElevationDegrees;
			Request.bElevationSet = true;
		}
		else if (Key == TEXT("aim_offset"))
		{
			double Pitch = 0.0;
			double Yaw = 0.0;
			double Roll = 0.0;
			if (!ParseFiniteTriplet(Value, Pitch, Yaw, Roll))
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.orbit: aim_offset must be three finite numbers as Pitch,Yaw,Roll, got '%ls'", *Value);
				return false;
			}
			Request.AimOffset = FRotator(Pitch, Yaw, Roll);
			Request.bAimOffsetSet = true;
		}
		else if (Key == TEXT("frames"))
		{
			int32 Frames = 0;
			if (!ParseWholeNumber(Value, Frames) || Frames < 0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.orbit: frames must be a whole number of zero or more, got '%ls'", *Value);
				return false;
			}
			Request.Frames = Frames;
		}
		else if (Key == TEXT("seconds"))
		{
			double Seconds = 0.0;
			if (!ParseFiniteNumber(Value, Seconds) || Seconds < 0.0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.orbit: seconds must be a finite number of zero or more, got '%ls'", *Value);
				return false;
			}
			Request.Seconds = NarrowShotSeconds(TEXT("camera.orbit"), Seconds);
		}
		else
		{
			UE_LOGF(LogPlayCheck, Error, "camera.orbit: unknown option '%ls'", *Key);
			return false;
		}
	}

	// An unnamed radius is the director's to resolve: the first orbit on a shot takes it from the
	// staged lens, and a later amendment keeps the armed one.
	return true;
}

void FPlayCheckConsoleCommands::OnCameraTrackCommand(const TArray<FString>& Args, UWorld* World)
{
	TArray<FString> VerbArgs = Args;
	TArray<int32> PlayerNumbers;
	FPlayCheckCameraTrackRequest Request;
	if (!ExtractCameraPlayerKeys(TEXT("camera.track"), VerbArgs, PlayerNumbers, nullptr) || !ParseCameraTrackOptions(VerbArgs, Request))
	{
		return;
	}

	TArray<FCameraVerbTarget> Targets;
	if (!ResolveCameraTargets(World, PlayerNumbers, TEXT("camera.track"), Targets) || !RequireArmedCameraTargets(Targets, TEXT("camera.track")))
	{
		return;
	}
	// Whether a radius has a direction to scale depends on each player's own armed offset, so every player is checked before
	// any shot is amended.
	for (const FCameraVerbTarget& Target : Targets)
	{
		FString Refusal;
		if (!Target.Director->CanTrackSubject(Request, Refusal))
		{
			UE_LOGF(LogPlayCheck, Error, "camera.track: player %d: %ls -- no player was changed", Target.PlayerNumber, *Refusal);
			return;
		}
	}

	for (const FCameraVerbTarget& Target : Targets)
	{
		const bool bTracked = Target.Director->TrackSubjectFromRequest(Request);
		ensureMsgf(bTracked, TEXT("camera.track: player %d was refused after every check passed"), Target.PlayerNumber);
		UE_LOGF(LogPlayCheck, Display,
			"camera.track: player %d tracked=%d offset=%ls(named=%d) rotation=%ls(named=%d) anchor=%ls(named=%d) anchor_offset=%ls(named=%d) anchor_space=%ls(named=%d) radius_uu=%.3f(named=%d) frames=%d seconds=%.2f -- a field with named=0 keeps whatever the armed shot had",
			Target.PlayerNumber, bTracked ? 1 : 0, *Request.Offset.ToString(), Request.bOffsetSet ? 1 : 0,
			*Request.OffsetRotation.ToString(), Request.bOffsetRotationSet ? 1 : 0,
			Request.Anchor == EPlayCheckFramingAnchor::StableBounds ? TEXT("bounds") : TEXT("origin"),
			Request.bAnchorSet ? 1 : 0,
			*Request.AnchorOffset.ToString(), Request.bAnchorOffsetSet ? 1 : 0,
			Request.bAnchorOffsetIsWorldSpace ? TEXT("world") : TEXT("local"),
			Request.bAnchorOffsetSpaceSet ? 1 : 0,
			Request.FramingRadius, Request.bFramingRadiusSet ? 1 : 0, Request.Frames, Request.Seconds);
	}
}

void FPlayCheckConsoleCommands::OnCameraOrbitCommand(const TArray<FString>& Args, UWorld* World)
{
	TArray<FString> VerbArgs = Args;
	TArray<int32> PlayerNumbers;
	FPlayCheckCameraOrbitRequest Request;
	if (!ExtractCameraPlayerKeys(TEXT("camera.orbit"), VerbArgs, PlayerNumbers, nullptr) || !ParseCameraOrbitOptions(VerbArgs, Request))
	{
		return;
	}

	TArray<FCameraVerbTarget> Targets;
	if (!ResolveCameraTargets(World, PlayerNumbers, TEXT("camera.orbit"), Targets) || !RequireArmedCameraTargets(Targets, TEXT("camera.orbit")))
	{
		return;
	}
	// A first orbit takes what it leaves out from each player's own staged lens, so every player is checked before any
	// orbit is armed.
	for (const FCameraVerbTarget& Target : Targets)
	{
		FString Refusal;
		if (!Target.Director->CanOrbitSubject(Request, Refusal))
		{
			UE_LOGF(LogPlayCheck, Error, "camera.orbit: player %d: %ls -- no player was changed", Target.PlayerNumber, *Refusal);
			return;
		}
	}

	for (const FCameraVerbTarget& Target : Targets)
	{
		const bool bOrbiting = Target.Director->OrbitSubjectFromRequest(Request);
		ensureMsgf(bOrbiting, TEXT("camera.orbit: player %d was refused after every check passed"), Target.PlayerNumber);
		UE_LOGF(LogPlayCheck, Display,
			"camera.orbit: player %d orbiting=%d radius_uu=%.3f(named=%d) total_arc_deg=%.3f(named=%d) elevation_deg=%.3f(named=%d) aim_offset=%ls(named=%d) frames=%d seconds=%.2f -- a field with named=0 keeps whatever the armed shot had, or on the first orbit is taken from the staged lens",
			Target.PlayerNumber, bOrbiting ? 1 : 0, Request.Radius, Request.bRadiusSet ? 1 : 0,
			Request.ArcDegrees, Request.bArcSet ? 1 : 0,
			Request.ElevationDegrees, Request.bElevationSet ? 1 : 0,
			*Request.AimOffset.ToString(), Request.bAimOffsetSet ? 1 : 0, Request.Frames, Request.Seconds);
	}
}

bool FPlayCheckConsoleCommands::ParseCameraLensOptions(const TArray<FString>& Args,
	FPlayCheckCameraLensOptions& Options)
{
	for (int32 ArgIndex = 0; ArgIndex < Args.Num(); ++ArgIndex)
	{
		FString Key;
		FString Value;
		if (!Args[ArgIndex].Split(TEXT("="), &Key, &Value) || Key.IsEmpty() || Value.IsEmpty())
		{
			UE_LOGF(LogPlayCheck, Error,
				"camera.lens: expected key=value, got '%ls'", *Args[ArgIndex]);
			return false;
		}

		// "Not named" is a property of the token's ABSENCE, never of its sign. The negative default
		// in the options struct means "the caller did not name this one", so a negative VALUE that
		// arrived from the console used to be swallowed by that same convention: `camera.lens
		// fov=-90`, `near=-1` and `ortho_width=-2048` all logged set=1 and applied nothing. Each
		// key below is refused by name instead.
		Key = Key.ToLower();
		if (Key == TEXT("fov"))
		{
			double FieldOfViewDegrees = 0.0;
			if (!ParseFiniteNumber(Value, FieldOfViewDegrees) || FieldOfViewDegrees <= 0.0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.lens: fov must be a finite, strictly positive number of degrees -- omit the key to leave the armed value alone, got '%ls'", *Value);
				return false;
			}
			Options.FieldOfViewDegrees = FieldOfViewDegrees;
		}
		else if (Key == TEXT("aspect"))
		{
			double AspectRatio = 0.0;
			if (!ParseFiniteNumber(Value, AspectRatio) || AspectRatio <= 0.0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.lens: aspect must be a finite, strictly positive width/height ratio -- omit the key to leave the armed value alone, got '%ls'", *Value);
				return false;
			}
			Options.AspectRatio = AspectRatio;
		}
		else if (Key == TEXT("constrain_aspect"))
		{
			// Strict, as capture.start's flags are: a typo read as 0 would silently unconstrain a shot
			// the caller meant to pin.
			if (!ParseFlag(Value, Options.bConstrainAspectRatio))
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.lens: constrain_aspect must be 0, 1, true or false -- omit the key to leave the constraint alone, got '%ls'", *Value);
				return false;
			}
			Options.bSetAspectConstraint = true;
		}
		else if (Key == TEXT("projection"))
		{
			const FString ProjectionValue = Value.ToLower();
			if (ProjectionValue == TEXT("orthographic"))
			{
				Options.bProjectionIsOrthographic = true;
			}
			else if (ProjectionValue == TEXT("perspective"))
			{
				Options.bProjectionIsOrthographic = false;
			}
			else
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.lens: projection must be 'perspective' or 'orthographic', got '%ls'", *Value);
				return false;
			}
			Options.bSetProjectionMode = true;
		}
		else if (Key == TEXT("ortho_width"))
		{
			double OrthoWidthUu = 0.0;
			if (!ParseFiniteNumber(Value, OrthoWidthUu) || OrthoWidthUu <= 0.0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.lens: ortho_width must be a finite, strictly positive number of Unreal units -- omit the key to leave the armed value alone, got '%ls'", *Value);
				return false;
			}
			Options.OrthoWidthUu = OrthoWidthUu;
		}
		else if (Key == TEXT("near"))
		{
			double NearClipUu = 0.0;
			if (!ParseFiniteNumber(Value, NearClipUu) || NearClipUu <= 0.0)
			{
				UE_LOGF(LogPlayCheck, Error,
					"camera.lens: near must be a finite, strictly positive number of Unreal units -- omit the key to leave the armed value alone, got '%ls'", *Value);
				return false;
			}
			Options.NearClipUu = NearClipUu;
		}
		else
		{
			// `far` lands here, and that is the WHOLE treatment it gets. The far plane is deliberately
			// not a lens option, so there is no far parameter to accept, reject, validate or
			// defer -- a `far=` token is a typo like any other, and this is the typo path.
			UE_LOGF(LogPlayCheck, Error, "camera.lens: unknown option '%ls'", *Key);
			return false;
		}
	}
	return true;
}

void FPlayCheckConsoleCommands::OnCameraLensCommand(const TArray<FString>& Args, UWorld* World)
{
	TArray<FString> VerbArgs = Args;
	TArray<int32> PlayerNumbers;
	FPlayCheckCameraLensOptions Options;
	if (!ExtractCameraPlayerKeys(TEXT("camera.lens"), VerbArgs, PlayerNumbers, nullptr) || !ParseCameraLensOptions(VerbArgs, Options))
	{
		return;
	}

	TArray<FCameraVerbTarget> Targets;
	if (!ResolveCameraTargets(World, PlayerNumbers, TEXT("camera.lens"), Targets))
	{
		return;
	}

	// The director's other lens refusals depend on the options alone, and the near clip arbiter discounts every director
	// this call names, so they refuse the first player before anything changes.
	if (!RequireArmedCameraTargets(Targets, TEXT("camera.lens")))
	{
		return;
	}

	TArray<const UPlayCheckCameraDirectorSubsystem*> SameCallDirectors;
	for (const FCameraVerbTarget& Target : Targets)
	{
		SameCallDirectors.Add(Target.Director);
	}
	for (int32 TargetIndex = 0; TargetIndex < Targets.Num(); ++TargetIndex)
	{
		const FCameraVerbTarget& Target = Targets[TargetIndex];
		FString Refusal;
		const bool bLensSet = Target.Director->SetLensWithReason(Options.FieldOfViewDegrees, Options.AspectRatio,
			Options.bSetProjectionMode, Options.bProjectionIsOrthographic, Options.OrthoWidthUu,
			Options.NearClipUu, Options.bSetAspectConstraint, Options.bConstrainAspectRatio, Refusal, SameCallDirectors);
		UE_LOGF(LogPlayCheck, Display,
			"camera.lens: player %d set=%d fov_deg=%.3f aspect=%.3f constrain_aspect=%ls projection=%ls ortho_width_uu=%.3f near_uu=%.3f (a negative value means the caller did not name that one)%ls",
			Target.PlayerNumber, bLensSet ? 1 : 0, Options.FieldOfViewDegrees, Options.AspectRatio,
			Options.bSetAspectConstraint
				? (Options.bConstrainAspectRatio ? TEXT("1") : TEXT("0"))
				: TEXT("unchanged"),
			Options.bSetProjectionMode
				? (Options.bProjectionIsOrthographic ? TEXT("orthographic") : TEXT("perspective"))
				: TEXT("unchanged"),
			Options.OrthoWidthUu, Options.NearClipUu, Refusal.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" -- %s"), *Refusal));
		if (!bLensSet)
		{
			// Past the check above only the options or the near clip refuse, and either refuses the first player alike.
			ensureMsgf(TargetIndex == 0, TEXT("camera.lens: player %d was refused after %d player(s) had taken the lens"), Target.PlayerNumber, TargetIndex);
			UE_LOGF(LogPlayCheck, Error, "camera.lens: refused for player %d -- no player was changed", Target.PlayerNumber);
			return;
		}
	}
}

void FPlayCheckConsoleCommands::OnCameraStatusCommand(const TArray<FString>& Args, UWorld* World)
{
	TArray<FString> VerbArgs = Args;
	TArray<int32> PlayerNumbers;
	TArray<FCameraVerbTarget> Targets;
	if (!ExtractCameraPlayerKeys(TEXT("camera.status"), VerbArgs, PlayerNumbers, nullptr)
		|| !ResolveCameraTargets(World, PlayerNumbers, TEXT("camera.status"), Targets))
	{
		return;
	}
	for (const FCameraVerbTarget& Target : Targets)
	{
		UE_LOGF(LogPlayCheck, Display, "camera.status: player %d: %ls", Target.PlayerNumber, *Target.Director->GetShotStatus());
	}
}

void FPlayCheckConsoleCommands::OnCameraStopCommand(const TArray<FString>& Args, UWorld* World)
{
	TArray<FString> VerbArgs = Args;
	TArray<int32> PlayerNumbers;
	TArray<FCameraVerbTarget> Targets;
	if (!ExtractCameraPlayerKeys(TEXT("camera.stop"), VerbArgs, PlayerNumbers, nullptr)
		|| !ResolveCameraTargets(World, PlayerNumbers, TEXT("camera.stop"), Targets))
	{
		return;
	}
	for (const FCameraVerbTarget& Target : Targets)
	{
		const bool bStopped = Target.Director->StopShot();
		UE_LOGF(LogPlayCheck, Display, "camera.stop: player %d stopped=%d", Target.PlayerNumber, bStopped ? 1 : 0);
	}
}

bool FPlayCheckConsoleCommands::ParseOptions(const TArray<FString>& Args, const int32 FirstOptionIndex,
	FPlayCheckCaptureOptions& Options)
{
	// Text to value only. Every range rule lives in FPlayCheckCaptureOptions::ToBurstOptions, which
	// StartCapture applies, so this verb and the reflected API cannot disagree about what is allowed.
	bool bRealtimeFlag = false;
	bool bRealtimeNamed = false;
	bool bTimingNamed = false;
	for (int32 ArgIndex = FirstOptionIndex; ArgIndex < Args.Num(); ++ArgIndex)
	{
		FString Key;
		FString Value;
		if (!Args[ArgIndex].Split(TEXT("="), &Key, &Value) || Key.IsEmpty() || Value.IsEmpty())
		{
			UE_LOGF(LogPlayCheck, Error,
				"capture.start: expected key=value, got '%ls'", *Args[ArgIndex]);
			return false;
		}

		Key = Key.ToLower();
		int32* WholeNumberTarget = nullptr;
		float* NumberTarget = nullptr;
		bool* FlagTarget = nullptr;
		if (Key == TEXT("seconds"))                   { NumberTarget = &Options.Seconds; }
		else if (Key == TEXT("slomo"))                { NumberTarget = &Options.Slomo; }
		else if (Key == TEXT("every"))                { WholeNumberTarget = &Options.Every; }
		else if (Key == TEXT("fps"))                  { WholeNumberTarget = &Options.Fps; }
		else if (Key == TEXT("fixed_fps"))            { WholeNumberTarget = &Options.FixedFps; }
		else if (Key == TEXT("record_fps"))           { WholeNumberTarget = &Options.RecordFps; }
		else if (Key == TEXT("bitrate_kbps"))         { WholeNumberTarget = &Options.BitrateKbps; }
		else if (Key == TEXT("sample_every"))         { WholeNumberTarget = &Options.SampleEvery; }
		else if (Key == TEXT("sheet_cols"))           { WholeNumberTarget = &Options.SheetCols; }
		else if (Key == TEXT("sheet_rows"))           { WholeNumberTarget = &Options.SheetRows; }
		else if (Key == TEXT("tile_width"))           { WholeNumberTarget = &Options.TileWidth; }
		else if (Key == TEXT("tile_height"))          { WholeNumberTarget = &Options.TileHeight; }
		else if (Key == TEXT("overview_tiles"))       { WholeNumberTarget = &Options.OverviewTiles; }
		else if (Key == TEXT("overview_tile_height")) { WholeNumberTarget = &Options.OverviewTileHeight; }
		else if (Key == TEXT("overview_cols"))        { WholeNumberTarget = &Options.OverviewCols; }
		else if (Key == TEXT("playback_fps"))         { WholeNumberTarget = &Options.PlaybackFps; }
		else if (Key == TEXT("warmup_frames"))        { WholeNumberTarget = &Options.WarmupFrames; }
		else if (Key == TEXT("timecode_scale"))       { WholeNumberTarget = &Options.TimecodeScale; }
		else if (Key == TEXT("show_ui"))              { FlagTarget = &Options.bShowUI; }
		else if (Key == TEXT("timecode"))             { FlagTarget = &Options.bTimecode; }
		// The PIXELS only. manifest.json's per-frame camera fields are written either way, so a
		// reviewer who wants clean presentation footage never loses the record to get it.
		else if (Key == TEXT("camera_telemetry"))     { FlagTarget = &Options.bCameraTelemetry; }
		else if (Key == TEXT("input_data"))           { FlagTarget = &Options.bInputData; }
		else if (Key == TEXT("input_burn_in"))        { FlagTarget = &Options.bInputBurnIn; }
		else if (Key == TEXT("settle_lighting"))      { FlagTarget = &Options.bSettleLighting; }
		else if (Key == TEXT("realtime"))             { FlagTarget = &bRealtimeFlag; bRealtimeNamed = true; }
		else if (Key == TEXT("label"))                { Options.Label = Value; }
		else if (Key == TEXT("res"))
		{
			// Two whole numbers around one x, or native for 0,0. Whether the size is allowed is ToBurstOptions' call.
			FString WidthText;
			FString HeightText;
			FIntPoint Resolution = FIntPoint::ZeroValue;
			const bool bNative = Value.Equals(TEXT("native"), ESearchCase::IgnoreCase);
			if (!bNative
				&& (!Value.Split(TEXT("x"), &WidthText, &HeightText, ESearchCase::IgnoreCase)
					|| !ParseWholeNumber(WidthText, Resolution.X) || !ParseWholeNumber(HeightText, Resolution.Y)))
			{
				UE_LOGF(LogPlayCheck, Error,
					"capture.start: res must be WxH, such as res=1920x1080, or res=native, got '%ls'", *Value);
				return false;
			}
			Options.Resolution = Resolution;
		}
		else if (Key == TEXT("player"))
		{
			// Empty components are kept, so `2,,3` is refused rather than read as 2,3. Whether each number is
			// playing is the resolver's call, made when the capture starts.
			TArray<FString> PlayerTexts;
			Value.ParseIntoArray(PlayerTexts, TEXT(","), false);
			Options.Players.Reset();
			for (const FString& PlayerText : PlayerTexts)
			{
				int32 PlayerNumber = INDEX_NONE;
				if (!ParseWholeNumber(PlayerText, PlayerNumber) || PlayerNumber < 0)
				{
					UE_LOGF(LogPlayCheck, Error,
						"capture.start: player must be a player number of zero or more, or a comma list of them such as player=2,3, got '%ls' -- playcheck.players lists the live numbers",
						*Value);
					return false;
				}
				Options.Players.Add(PlayerNumber);
			}
		}
		else if (Key == TEXT("stills"))
		{
			const FString StillsMode = Value.ToLower();
			if (StillsMode == TEXT("auto"))        { Options.Stills = EPlayCheckCaptureStills::Auto; }
			else if (StillsMode == TEXT("sheets")) { Options.Stills = EPlayCheckCaptureStills::Sheets; }
			else if (StillsMode == TEXT("none"))   { Options.Stills = EPlayCheckCaptureStills::None; }
			else
			{
				UE_LOGF(LogPlayCheck, Error,
					"capture.start: stills must be 'auto', 'sheets' or 'none', got '%ls'", *Value);
				return false;
			}
		}
		else if (Key == TEXT("pacing"))
		{
			const FString PacingName = Value.ToLower();
			if (PacingName == TEXT("realtime"))       { Options.Pacing = EPlayCheckCapturePacing::Realtime; }
			else if (PacingName == TEXT("worldtime")) { Options.Pacing = EPlayCheckCapturePacing::WorldTime; }
			else
			{
				UE_LOGF(LogPlayCheck, Error,
					"capture.start: pacing must be 'realtime' or 'worldtime', got '%ls'", *Value);
				return false;
			}
		}
		else if (Key == TEXT("timing"))
		{
			const FString TimingMode = Value.ToLower();
			if (TimingMode == TEXT("dilation"))      { Options.Timing = EPlayCheckCaptureTiming::Dilation; }
			else if (TimingMode == TEXT("fixed"))    { Options.Timing = EPlayCheckCaptureTiming::Fixed; }
			else if (TimingMode == TEXT("realtime")) { Options.Timing = EPlayCheckCaptureTiming::Realtime; }
			else
			{
				UE_LOGF(LogPlayCheck, Error,
					"capture.start: timing must be 'dilation', 'fixed' or 'realtime', got '%ls'", *Value);
				return false;
			}
			bTimingNamed = true;
		}
		else
		{
			UE_LOGF(LogPlayCheck, Error, "capture.start: unknown option '%ls'", *Key);
			return false;
		}

		if (NumberTarget != nullptr)
		{
			double Number = 0.0;
			// Past float range the narrowing below is undefined behaviour, not a large value.
			if (!ParseFiniteNumber(Value, Number) || FMath::Abs(Number) > static_cast<double>(TNumericLimits<float>::Max()))
			{
				UE_LOGF(LogPlayCheck, Error,
					"capture.start: %ls must be a finite number within float range, got '%ls'", *Key, *Value);
				return false;
			}
			// Nor may a nonzero value round to 0 on the way: seconds=0 means open-ended, so a tiny request
			// would silently film until capture.stop.
			if (Number != 0.0 && static_cast<float>(Number) == 0.0f)
			{
				UE_LOGF(LogPlayCheck, Error,
					"capture.start: %ls=%ls is too small to represent and would become 0; pass 0 if that is meant", *Key, *Value);
				return false;
			}
			*NumberTarget = static_cast<float>(Number);
		}
		if (WholeNumberTarget != nullptr && !ParseWholeNumber(Value, *WholeNumberTarget))
		{
			UE_LOGF(LogPlayCheck, Error,
				"capture.start: %ls must be a whole number, got '%ls'", *Key, *Value);
			return false;
		}
		if (FlagTarget != nullptr && !ParseFlag(Value, *FlagTarget))
		{
			UE_LOGF(LogPlayCheck, Error,
				"capture.start: %ls must be 0, 1, true or false, got '%ls'", *Key, *Value);
			return false;
		}
	}

	Options.bDeprecatedTiming |= bTimingNamed || bRealtimeNamed;
	// The keys pacing replaces are not read, so neither is a conflict between them.
	if (Options.Pacing.IsSet())
	{
		return true;
	}
	// `realtime=1` predates timing=realtime and is kept. The options struct cannot express two
	// timings at once, so the conflict has to be refused here, where both keys are still visible.
	if (bRealtimeFlag)
	{
		if (bTimingNamed && Options.Timing != EPlayCheckCaptureTiming::Realtime)
		{
			UE_LOGF(LogPlayCheck, Error,
				"capture.start: realtime=1 and timing=%ls are mutually exclusive -- pick one",
				*UEnum::GetValueAsString(Options.Timing));
			return false;
		}
		Options.Timing = EPlayCheckCaptureTiming::Realtime;
	}
	// An explicit realtime=0 beside timing=realtime contradicts it as much as realtime=1 beside another
	// timing does, and is refused the same way rather than dropped.
	else if (bRealtimeNamed && bTimingNamed && Options.Timing == EPlayCheckCaptureTiming::Realtime)
	{
		UE_LOGF(LogPlayCheck, Error,
			"capture.start: realtime=0 and timing=realtime contradict each other -- pick one");
		return false;
	}
	return true;
}

void FPlayCheckConsoleCommands::OnStartCommand(const TArray<FString>& Args, UWorld* World)
{
	if (Args.Num() < 1)
	{
		UE_LOGF(LogPlayCheck, Error, "capture.start: needs a tag. See `capture.start ?`");
		return;
	}
	// A forgotten tag would make the first option the tag and drop it, and `capture.start seconds=4`
	// would then film open-ended into Saved/Capture/seconds=4/.
	if (Args[0].Contains(TEXT("=")))
	{
		UE_LOGF(LogPlayCheck, Error,
			"capture.start: the first argument is the tag, got the option '%ls' -- name a tag first, e.g. `capture.start mytag %ls`",
			*Args[0], *Args[0]);
		return;
	}

	FPlayCheckCaptureOptions Options;
	Options.Tag = Args[0];
	if (!ParseOptions(Args, 1, Options))
	{
		return;
	}

	// Typed in a client's own console, the console hands that client's world: film that client, as camera.*
	// stages in it. The editor's Output Log runs a command as the engine's debug local player, the first
	// context with a local player (FConsoleCommandExecutor::ExecInternal), so it hands the first client's
	// world and films the first client too. -ExecCmds or a scripted command may hand the editor world or no
	// world at all; both leave the selector empty, which films the first client. player= wins over all of it.
	if (!Options.Players.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Log, "capture.start: player= names %d player(s), which override the window it was typed in", Options.Players.Num());
	}
	else if (World != nullptr && (World->WorldType == EWorldType::PIE || World->WorldType == EWorldType::Game))
	{
		// Only a player with a viewport is named: a viewport-less world (a dedicated server's console) keeps the
		// empty selector and its default-player behaviour, rather than being refused as a named player would be.
		FPlayCheckPlayer TypedInPlayer;
		if (UE::PlayCheck::FindPlayerForWorld(*World, TypedInPlayer) && TypedInPlayer.HasViewport())
		{
			Options.Players.Add(TypedInPlayer.Number);
			UE_LOGF(LogPlayCheck, Log, "capture.start: typed in the window of %ls -- filming that player", *UE::PlayCheck::DescribePlayer(TypedInPlayer));
		}
		else
		{
			UE_LOGF(LogPlayCheck, Log, "capture.start: the console handed world '%ls', which is no player with a viewport -- filming the first client", *World->GetName());
		}
	}
	else
	{
		UE_LOGF(LogPlayCheck, Log, "capture.start: typed outside any player's window (%ls) -- filming the first client",
			World != nullptr ? *World->GetName() : TEXT("no world"));
	}

	// The same entry point Blueprint and Python use: one refusal rule for a run in flight, one
	// validation, one watch-and-auto-stop. It logs its own reason on refusal.
	FString Error;
	const int64 RunToken = UPlayCheckCaptureSubsystem::GetPlayCheckCaptureSubsystem()->StartCapture(Options, Error);
	if (RunToken == 0)
	{
		return;
	}
	UE_LOGF(LogPlayCheck, Log, "capture.start: tag=%ls token=%lld -- %ls", *Options.Tag, RunToken,
		Options.Seconds > 0.0f ? TEXT("stopping automatically") : TEXT("end it with capture.stop"));
}

void FPlayCheckConsoleCommands::OnStopCommand(const TArray<FString>& Args)
{
	FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
	const uint64 RunToken = Manager.GetActiveRunToken();
	if (RunToken == 0)
	{
		UE_LOGF(LogPlayCheck, Display, "capture.stop: no capture is in flight");
		return;
	}

	const bool bAccepted = Manager.RequestEnd(RunToken);
	UE_LOGF(LogPlayCheck, Log,
		"capture.stop: token=%llu accepted=%d -- artifacts are logged when composition finishes",
		RunToken, bAccepted ? 1 : 0);
}

void FPlayCheckConsoleCommands::OnStatusCommand(const TArray<FString>& Args)
{
	const FPlayCheckBurstManager& Manager = FPlayCheckModule::Get();
	const UPlayCheckCaptureSubsystem* const Subsystem = UPlayCheckCaptureSubsystem::GetPlayCheckCaptureSubsystem();
	UE_LOGF(LogPlayCheck, Display,
		"capture.status: state=%ls capturing=%d idle=%d active_token=%llu",
		*UEnum::GetValueAsString(Subsystem->GetCaptureState()), Manager.IsCapturing() ? 1 : 0,
		Manager.IsIdle() ? 1 : 0, Manager.GetActiveRunToken());
}

void FPlayCheckConsoleCommands::OnComposeCommand(const TArray<FString>& Args)
{
	if (Args.Num() < 2)
	{
		UE_LOGF(LogPlayCheck, Error,
			"capture.compose: needs a mode and at least two inputs. See `capture.compose ?`");
		return;
	}

	const FString Mode = Args[0].ToLower();
	if (Mode != TEXT("reel") && Mode != TEXT("sidebyside"))
	{
		UE_LOGF(LogPlayCheck, Error,
			"capture.compose: mode must be 'reel' or 'sidebyside', got '%ls'", *Args[0]);
		return;
	}

	TArray<FString> Inputs;
	for (int32 ArgIndex = 1; ArgIndex < Args.Num(); ++ArgIndex)
	{
		Inputs.Add(Args[ArgIndex]);
	}

	if (Inputs.Num() < 2)
	{
		UE_LOGF(LogPlayCheck, Error, "capture.compose: needs at least two inputs, got %d", Inputs.Num());
		return;
	}

	if (Mode == TEXT("sidebyside") && Inputs.Num() != 2)
	{
		UE_LOGF(LogPlayCheck, Error,
			"capture.compose: sidebyside needs exactly 2 inputs, got %d", Inputs.Num());
		return;
	}

	// Compose blocks the game thread while its worker encodes; that is acceptable for a deliberately
	// invoked dev command.
	const FPlayCheckComposeResult Result = FPlayCheckModule::Get().Compose(Inputs, Mode, FString());
	UE_LOGF(LogPlayCheck, Display,
		"capture.compose: mode=%ls success=%d status=%ls output=%ls frames=%d %dx%d @ %d fps",
		*Result.Mode, Result.bSuccess ? 1 : 0, *Result.Status, *Result.OutputPath, Result.FrameCount,
		Result.Width, Result.Height, Result.Fps);
	if (!Result.bSuccess)
	{
		UE_LOGF(LogPlayCheck, Error, "capture.compose: %ls", *Result.FailureReason);
	}
}

void FPlayCheckConsoleCommands::OnRenderCommand(const TArray<FString>& Args, UWorld* World)
{
	TArray<FString> RemainingArgs = Args;
	TArray<int32> PlayerNumbers;
	if (!ExtractCameraPlayerKeys(TEXT("playcheck.render"), RemainingArgs, PlayerNumbers, nullptr))
	{
		return;
	}
	if (RemainingArgs.Num() != 1)
	{
		UE_LOGF(LogPlayCheck, Error, "playcheck.render: needs exactly one mode, full, light or headless, and optionally player=N[,N...]; got '%ls'",
			*FString::Join(Args, TEXT(" ")));
		return;
	}
	const FString ModeText = RemainingArgs[0].ToLower();
	EPlayCheckRenderMode Mode = EPlayCheckRenderMode::Full;
	if (ModeText == TEXT("full"))
	{
		Mode = EPlayCheckRenderMode::Full;
	}
	else if (ModeText == TEXT("light"))
	{
		Mode = EPlayCheckRenderMode::Light;
	}
	else if (ModeText == TEXT("headless"))
	{
		Mode = EPlayCheckRenderMode::Headless;
	}
	else
	{
		UE_LOGF(LogPlayCheck, Error, "playcheck.render: unknown mode '%ls' -- expected full, light or headless", *RemainingArgs[0]);
		return;
	}
	// player= wins; otherwise the client whose console it was typed in; otherwise (the Output Log, -ExecCmds) the
	// first client.
	FPlayCheckPlayer TypedInPlayer;
	if (PlayerNumbers.IsEmpty() && World != nullptr && (World->WorldType == EWorldType::PIE || World->WorldType == EWorldType::Game)
		&& UE::PlayCheck::FindPlayerForWorld(*World, TypedInPlayer))
	{
		PlayerNumbers.Add(TypedInPlayer.Number);
	}
	TArray<FPlayCheckPlayer> Switched;
	FString Error;
	if (!UE::PlayCheck::SetRenderMode(PlayerNumbers, Mode, Switched, Error))
	{
		UE_LOGF(LogPlayCheck, Error, "playcheck.render: %ls", *Error);
		return;
	}
	UE_LOGF(LogPlayCheck, Display, "playcheck.render: players %ls are %ls",
		*FString::JoinBy(Switched, TEXT(", "), [](const FPlayCheckPlayer& Player) { return FString::FromInt(Player.Number); }),
		UE::PlayCheck::GetRenderModeName(Mode));
}

void FPlayCheckConsoleCommands::OnWindowCommand(const TArray<FString>& Args, UWorld* World)
{
	TArray<FString> RemainingArgs = Args;
	TArray<int32> PlayerNumbers;
	if (!ExtractCameraPlayerKeys(TEXT("playcheck.window"), RemainingArgs, PlayerNumbers, nullptr))
	{
		return;
	}
	if (RemainingArgs.Num() != 1 || PlayerNumbers.Num() > 1)
	{
		UE_LOGF(LogPlayCheck, Error, "playcheck.window: needs exactly one of rect=X,Y,W,H, minimize or restore, and optionally one player=N; got '%ls'",
			*FString::Join(Args, TEXT(" ")));
		return;
	}
	FPlayCheckWindowPlacement Placement;
	FString Key;
	FString Value;
	if (RemainingArgs[0].Split(TEXT("="), &Key, &Value) && Key.ToLower() == TEXT("rect"))
	{
		// Empty components are kept, so `1,,2,3` is refused rather than read as three numbers.
		TArray<FString> Components;
		Value.ParseIntoArray(Components, TEXT(","), false);
		FPlayCheckWindowRect Rect;
		if (Components.Num() != 4 || !ParseWholeNumber(Components[0], Rect.X) || !ParseWholeNumber(Components[1], Rect.Y)
			|| !ParseWholeNumber(Components[2], Rect.Width) || !ParseWholeNumber(Components[3], Rect.Height))
		{
			UE_LOGF(LogPlayCheck, Error, "playcheck.window: rect must be four whole numbers X,Y,W,H such as rect=100,100,1280,720, got '%ls'", *Value);
			return;
		}
		Placement.Rect = Rect;
	}
	else if (RemainingArgs[0].ToLower() == TEXT("minimize"))
	{
		Placement.bMinimize = true;
	}
	else if (RemainingArgs[0].ToLower() == TEXT("restore"))
	{
		Placement.bRestore = true;
	}
	else
	{
		UE_LOGF(LogPlayCheck, Error, "playcheck.window: unknown argument '%ls' -- expected rect=X,Y,W,H, minimize or restore", *RemainingArgs[0]);
		return;
	}
	// player= wins; otherwise the client whose console it was typed in; otherwise (the Output Log, -ExecCmds) the
	// first client.
	FPlayCheckPlayer TypedInPlayer;
	if (PlayerNumbers.IsEmpty() && World != nullptr && (World->WorldType == EWorldType::PIE || World->WorldType == EWorldType::Game)
		&& UE::PlayCheck::FindPlayerForWorld(*World, TypedInPlayer))
	{
		PlayerNumbers.Add(TypedInPlayer.Number);
	}
	TArray<FPlayCheckPlayer> Players;
	FString Error;
	if (!UE::PlayCheck::ResolvePlayers(PlayerNumbers, Players, Error) || Players.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Error, "playcheck.window: %ls", Error.IsEmpty() ? TEXT("nothing is playing") : *Error);
		return;
	}
	Placement.Player = Players[0].Number;
	if (!UE::PlayCheck::ArrangeWindows(MakeArrayView(&Placement, 1), Error))
	{
		UE_LOGF(LogPlayCheck, Error, "playcheck.window: %ls", *Error);
		return;
	}
	UE_LOGF(LogPlayCheck, Display, "playcheck.window: player %d's window %ls", Placement.Player, *RemainingArgs[0]);
}

void FPlayCheckConsoleCommands::OnPresetCommand(const TArray<FString>& Args)
{
#if WITH_EDITOR
	UPlayCheckSessionPreset* const Preset = GetMutableDefault<UPlayCheckSessionPreset>();
	const auto DescribeSetup = [](const FPlayCheckSessionClient& Setup)
	{
		return FString::Printf(TEXT("player %d %s%s"), Setup.Player, UE::PlayCheck::GetRenderModeName(Setup.RenderMode),
			Setup.Window.IsSet() ? *FString::Printf(TEXT(", window %dx%d at %d,%d"), Setup.Window->Width, Setup.Window->Height, Setup.Window->X, Setup.Window->Y) : TEXT(""));
	};
	const FString Verb = Args.Num() == 1 ? Args[0].ToLower() : FString();
	if (Verb == TEXT("save"))
	{
		if (GEditor == nullptr)
		{
			UE_LOGF(LogPlayCheck, Error, "playcheck.preset save: the preset is saved from a Play In Editor session and needs the editor");
			return;
		}
		const TArray<FPlayCheckPlayer> LivePlayers = UE::PlayCheck::ListLivePlayers();
		TArray<FPlayCheckSessionClient> Clients;
		for (const FPlayCheckPlayer& Player : LivePlayers)
		{
			if (!Player.HasViewport())
			{
				continue;
			}
			FPlayCheckSessionClient& Setup = Clients.AddDefaulted_GetRef();
			Setup.Player = Player.Number;
			Setup.RenderMode = Player.RenderMode;
			// Only the client's own floating PIE window has a place worth keeping: a level viewport's window belongs to the
			// editor, and a minimized window has none.
			const TSharedPtr<SWindow> Window = FPlayCheckModule::GetSessionControl().FindFloatingWindow(Player);
			if (!Window.IsValid())
			{
				UE_LOGF(LogPlayCheck, Display, "playcheck.preset save: player %d plays in a level editor viewport, whose window belongs to the editor; its mode is saved without a window rect",
					Player.Number);
			}
			else if (!Window->IsWindowMinimized())
			{
				// The rect's size is the viewport's, which is what a placed window is sized to.
				const FVector2f Position = Window->GetPositionInScreen();
				const FIntPoint ViewportSize = Player.ViewportClient->Viewport->GetSizeXY();
				FPlayCheckWindowRect Rect;
				Rect.X = FMath::RoundToInt(Position.X);
				Rect.Y = FMath::RoundToInt(Position.Y);
				Rect.Width = ViewportSize.X;
				Rect.Height = ViewportSize.Y;
				Setup.Window = Rect;
			}
		}
		if (Clients.IsEmpty())
		{
			UE_LOGF(LogPlayCheck, Error, "playcheck.preset save: no client with a window is playing -- start Play, set it up, then save");
			return;
		}
		Preset->Clients = MoveTemp(Clients);
		Preset->bApplyOnPlay = true;
		Preset->SaveConfig();
		UE_LOGF(LogPlayCheck, Display, "playcheck.preset save: saved and turned on, applied from each client's window creation on every Play: %ls",
			*FString::JoinBy(Preset->Clients, TEXT("; "), DescribeSetup));
	}
	else if (Verb == TEXT("clear"))
	{
		Preset->Clients.Reset();
		Preset->bApplyOnPlay = false;
		Preset->SaveConfig();
		UE_LOGF(LogPlayCheck, Display, "playcheck.preset clear: the preset is off and empty; Play is untouched");
	}
	else if (Verb == TEXT("show"))
	{
		UE_LOGF(LogPlayCheck, Display, "playcheck.preset show: %ls, %d client setup(s)%ls%ls", Preset->bApplyOnPlay ? TEXT("on") : TEXT("off"),
			Preset->Clients.Num(), Preset->Clients.IsEmpty() ? TEXT("") : TEXT(": "), *FString::JoinBy(Preset->Clients, TEXT("; "), DescribeSetup));
	}
	else
	{
		UE_LOGF(LogPlayCheck, Error, "playcheck.preset: needs exactly one of save, clear or show; got '%ls'", *FString::Join(Args, TEXT(" ")));
	}
#else
	UE_LOGF(LogPlayCheck, Error, "playcheck.preset: the preset is an editor setting and needs the editor");
#endif
}

void FPlayCheckConsoleCommands::OnPlayersCommand(const TArray<FString>& Args, UWorld* World)
{
	if (!Args.IsEmpty())
	{
		UE_LOGF(LogPlayCheck, Error, "playcheck.players: takes no arguments, got '%ls'", *FString::Join(Args, TEXT(" ")));
		return;
	}
	// One log line per player, so each carries the category and can be found on its own.
	TArray<FString> Lines;
	UE::PlayCheck::DescribeLivePlayers().ParseIntoArrayLines(Lines);
	for (const FString& Line : Lines)
	{
		UE_LOGF(LogPlayCheck, Display, "playcheck.players: %ls", *Line);
	}
}

bool FPlayCheckConsoleCommands::RemoveOverlayProbe(const int32 PlayerNumber)
{
	FOverlayProbeMarkers Markers;
	if (!OverlayProbes.RemoveAndCopyValue(PlayerNumber, Markers))
	{
		return false;
	}
	// A viewport torn down since `on` took both markers with it, and the registry drops dead entries itself.
	UGameViewportClient* const ViewportClient = Markers.ViewportClient.Get();
	const TSharedPtr<SWidget> RegisteredMarker = Markers.RegisteredMarker.Pin();
	const TSharedPtr<SWidget> UnregisteredMarker = Markers.UnregisteredMarker.Pin();
	if (RegisteredMarker.IsValid())
	{
		FPlayCheckModule::GetOverlayRegistry().UnregisterOverlay(RegisteredMarker.ToSharedRef());
	}
	if (ViewportClient != nullptr)
	{
		if (RegisteredMarker.IsValid())
		{
			ViewportClient->RemoveViewportWidgetContent(RegisteredMarker.ToSharedRef());
		}
		if (UnregisteredMarker.IsValid())
		{
			ViewportClient->RemoveViewportWidgetContent(UnregisteredMarker.ToSharedRef());
		}
	}
	UE_LOGF(LogPlayCheck, Display, "capture.OverlayProbe: player %d's markers removed (viewport %ls)",
		PlayerNumber, ViewportClient != nullptr ? TEXT("live") : TEXT("already gone"));
	return true;
}

void FPlayCheckConsoleCommands::OnOverlayProbeCommand(const TArray<FString>& Args, UWorld* World)
{
	int32 PlayerNumber = INDEX_NONE;
	bool bSwitchNamed = false;
	bool bTurnOn = false;
	for (const FString& Arg : Args)
	{
		FString Key;
		FString Value;
		if (Arg.Split(TEXT("="), &Key, &Value))
		{
			if (Key.ToLower() != TEXT("player") || !ParseWholeNumber(Value, PlayerNumber) || PlayerNumber < 0)
			{
				UE_LOGF(LogPlayCheck, Error, "capture.OverlayProbe: expected player=<number of zero or more>, got '%ls'", *Arg);
				return;
			}
		}
		else if (Arg.ToLower() == TEXT("on") || Arg.ToLower() == TEXT("off"))
		{
			bTurnOn = Arg.ToLower() == TEXT("on");
			bSwitchNamed = true;
		}
		else
		{
			UE_LOGF(LogPlayCheck, Error, "capture.OverlayProbe: unknown argument '%ls' -- expected player=N and on or off", *Arg);
			return;
		}
	}
	if (PlayerNumber == INDEX_NONE || !bSwitchNamed)
	{
		UE_LOGF(LogPlayCheck, Error, "capture.OverlayProbe: needs player=N and on or off, e.g. `capture.OverlayProbe player=2 on`");
		return;
	}

	// Removing first, before the player is resolved: a player that has left (or lost its viewport) since `on`
	// still has its entry dropped, rather than kept stale until the next `on` for that number.
	const bool bRemoved = RemoveOverlayProbe(PlayerNumber);
	if (!bTurnOn)
	{
		if (!bRemoved)
		{
			UE_LOGF(LogPlayCheck, Warning, "capture.OverlayProbe: player %d shows no markers -- nothing to remove", PlayerNumber);
		}
		return;
	}

	FPlayCheckPlayer Player;
	FString Error;
	if (!UE::PlayCheck::ResolvePlayer(PlayerNumber, Player, Error))
	{
		UE_LOGF(LogPlayCheck, Error, "capture.OverlayProbe: %ls", *Error);
		return;
	}
	if (!Player.HasViewport())
	{
		UE_LOGF(LogPlayCheck, Error, "capture.OverlayProbe: %ls has no viewport to show a marker in",
			*UE::PlayCheck::DescribePlayer(Player));
		return;
	}

	UGameViewportClient* const ViewportClient = Player.ViewportClient.Get();
	check(ViewportClient);
	const TSharedPtr<SGameLayerManager> GameLayerManager = StaticCastSharedPtr<SGameLayerManager>(ViewportClient->GetGameLayerManager());
	check(GameLayerManager.IsValid());
	const TSharedRef<SWidget> RegisteredMarker = MakeOverlayProbeMarker(FLinearColor(1.0f, 0.0f, 1.0f), HAlign_Left, GameLayerManager.ToSharedRef());
	const TSharedRef<SWidget> UnregisteredMarker = MakeOverlayProbeMarker(FLinearColor(0.0f, 1.0f, 1.0f), HAlign_Right, GameLayerManager.ToSharedRef());
	ViewportClient->AddViewportWidgetContent(RegisteredMarker, OverlayProbeZOrder);
	ViewportClient->AddViewportWidgetContent(UnregisteredMarker, OverlayProbeZOrder);
	FPlayCheckModule::GetOverlayRegistry().RegisterOverlay(*ViewportClient, RegisteredMarker);
	OverlayProbes.Add(PlayerNumber, FOverlayProbeMarkers{ ViewportClient, RegisteredMarker, UnregisteredMarker });
	UE_LOGF(LogPlayCheck, Display,
		"capture.OverlayProbe: %ls shows a registered magenta marker top-left and an unregistered cyan marker top-right, %gx%g viewport pixels each (game UI scale %.3f undone)",
		*UE::PlayCheck::DescribePlayer(Player), OverlayProbeMarkerWidth, OverlayProbeMarkerHeight, GameLayerManager->GetGameViewportUIScale());
}
