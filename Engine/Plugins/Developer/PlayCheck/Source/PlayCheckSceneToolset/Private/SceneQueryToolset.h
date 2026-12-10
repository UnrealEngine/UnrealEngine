// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckSceneTraceTypes.h"
#include "PlayCheckSceneTypes.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "SceneQueryToolset.generated.h"

/**
 * To measure what happened in Play In Editor (where things moved, how fast, game values such as Health, and what the
 * game logged on the same frames), start a scene recording instead of writing a per-frame Python sampler or reading the
 * log file. StartSceneRecording samples every tracked actor after every world tick, with any properties you name, and
 * records the game's log lines (UE_LOG, Print String; Log verbosity and above by default) and each Blueprint script
 * exception, once, with its class.function site and call stack, stamped with the engine frame they happened in and that
 * frame's world time; read them back with GetRecordedFrames and GetRecordedLogs, or the JSON Lines file it writes, for a
 * script. GetSceneSnapshot lists actors near or around the player right now. For collision questions, use the trace
 * queries instead of hand-written Python traces: TraceScene (what a line or sphere hits), CheckLineOfSight (who a point
 * can see, and how much of each, for cover), ProbeGround (what is under an actor, its height above it and slope) and
 * OverlapScene (who is inside a radius or box, optionally with line of sight from its centre). Reads the PIE or -game world (by default
 * the play world with a local player: a client under multiplayer PIE; NavMeshToolset defaults to the authority world
 * instead), each process of a multiplayer PIE session, or the editor world; CompareWorlds reads the host and every
 * client at once, matching each actor across them, for what differs between machines (a material colour, a missing
 * actor, an effect played twice). Loads on Win64 dedicated servers too. Every
 * actor in a result carries an Actor reference for tools that take one (EditorToolset.ActorToolset, NavMeshToolset), a
 * Name (its label) and, when that differs, an Id (its object name), which is what PlayCheck's camera and drive tools
 * match: pass Id to PlayCheckCameraToolset.StageCamera's NameFilter or PlayCheckDriveToolset.FrameActor.
 * RewindDebuggerToolset reads editor trace sessions; this toolset records in-process, so it also works on cooked clients
 * and servers. Lights, volumes, sky, fog and other non-gameplay actors are left out unless IncludeEnvironment is set.
 * Name filters are a case-insensitive substring, or a regular expression between slashes.
 */
UCLASS(MinimalAPI)
class USceneQueryToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Lists the actors around a subject, nearest first, with distance, bearing and direction. Start with Summary;
	 * ask for Standard (rotation, size, velocity, tags, owner, attachment, pawn and network facts) or Full
	 * (components, physics, children) only for the actors you need, narrowed with the filters. Changes nothing.
	 * @param Classes Only actors of these classes or their subclasses, as class paths (e.g. /Script/Engine.StaticMeshActor or a Blueprint class path); unset or empty for any.
	 * @param Tags Only actors carrying at least one of these tags; unset or empty for any.
	 * @param Properties Game properties to read from each listed actor, as text, by name or path: Health, a Blueprint variable such as TotalDamage, HealthComponent.Health, Ammo[0]. Materials[N] on a mesh component is the material its slot N renders with, and a name after it is that material's parameter as rendered: Mesh.Materials[0].Paint Tint. Actors without one leave it out. The subject is never listed: its own values are in Subject.Properties. Stats.PropertiesNotFound lists any neither has, and is empty when all were found.
	 * @param Detail Summary, Standard or Full.
	 * @param Subject What to measure from: player (the local viewing player's pawn), player:N (the Nth player controller in the world), camera (the player's view), point:X,Y,Z or point:X,Y,Z,Yaw, none, or an actor's label or name.
	 * @param Radius Only actors whose bounds come within this many centimetres of the subject; 0 for no limit.
	 * @param NamePattern Only actors whose label or name matches: a case-insensitive substring, or /regex/. Empty for any.
	 * @param MaxActors Most actors to list; 0 for the default (Summary 10, Standard 50, Full 20), at most 1000.
	 * @param bIncludeEnvironment Also include lights, volumes, sky, fog, navigation and other non-gameplay actors.
	 * @param bBearingFromView Measure bearings from the player's view (control rotation) instead of the pawn's body facing.
	 * @param World Which world: empty for the play world with a local player, or editor, server, client, pie:N, or a name from ListSceneWorlds.
	 * @param bIncludeEffects Also list the effects (Niagara and Cascade systems) playing now, with a count per asset, including ones spawned at a location that belong to no actor.
	 * @param EffectPattern Only effects whose asset name matches: a case-insensitive substring, or /regex/. Empty for any.
	 * @return The snapshot.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Classes = "", CPP_Default_Tags = "", CPP_Default_Properties = ""), Category = "PlayCheck")
	static FPlayCheckSceneSnapshot GetSceneSnapshot(TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags,
		TOptional<TArray<FString>> Properties, EPlayCheckSceneDetail Detail = EPlayCheckSceneDetail::Summary, const FString& Subject = TEXT("player"), double Radius = 0.0,
		const FString& NamePattern = TEXT(""), int32 MaxActors = 0, bool bIncludeEnvironment = false, bool bBearingFromView = false,
		const FString& World = TEXT(""), bool bIncludeEffects = false, const FString& EffectPattern = TEXT(""));

	/**
	 * Compares the same actors across several worlds at once: by default every play world, which under multiplayer PIE is
	 * the server and each client, so one call shows what differs between machines. Each actor's copies are matched by
	 * network id when replicated and by level path when placed in the level, never by name (names differ per world);
	 * an actor only one world spawned is listed with that world alone. For each actor it gives every world's name,
	 * location, role and the Properties you name (material parameters included: Mesh.Materials[0].Paint Tint), and flags
	 * an actor missing from a world or a property that differs. Per world it counts actors by class and, by default, the
	 * effects playing per asset (an effect played twice on one client shows in EffectCountsDiffer; a dedicated server
	 * plays none). For effects over a moment rather than right now, record each world and use GetRecordedEffects.
	 * Changes nothing.
	 * @param Classes Only actors of these classes or their subclasses, as class paths; unset or empty for any.
	 * @param Tags Only actors carrying at least one of these tags; unset or empty for any.
	 * @param Properties Properties to compare, by name or path as for GetSceneSnapshot; unset for none.
	 * @param Worlds The worlds to compare, as World arguments take them (server, client, pie:N, a name); unset or empty for every play world.
	 * @param Collections Material parameter collections to compare per world, by asset path (/Game/UI/MPC_TeamColours); unset for none.
	 * @param NamePattern Only actors whose label or name matches: a case-insensitive substring, or /regex/. Empty for any.
	 * @param bOnlyDifferences List only actors that differ; counts still cover every actor.
	 * @param bIncludeEffects Count the effects playing in each world, per asset.
	 * @param EffectPattern Only effects whose asset name matches: a case-insensitive substring, or /regex/. Empty for any.
	 * @param bIncludeEnvironment Also compare lights, volumes and other non-gameplay actors.
	 * @param MaxActors Most actors to list, differing first; 1..1000.
	 * @return The comparison.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Classes = "", CPP_Default_Tags = "", CPP_Default_Properties = "",
		CPP_Default_Worlds = "", CPP_Default_Collections = ""), Category = "PlayCheck")
	static FPlayCheckSceneComparison CompareWorlds(TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags, TOptional<TArray<FString>> Properties,
		TOptional<TArray<FString>> Worlds, TOptional<TArray<FString>> Collections, const FString& NamePattern = TEXT(""), bool bOnlyDifferences = false,
		bool bIncludeEffects = true, const FString& EffectPattern = TEXT(""), bool bIncludeEnvironment = false, int32 MaxActors = 100);

	/**
	 * Reads every parameter of a material parameter collection as one world renders it, with the asset's default and
	 * whether something changed it. Each world (the host and each client) keeps its own values. Changes nothing.
	 * @param Collection The collection's asset path, such as /Game/UI/MPC_TeamColours.
	 * @param World Which world, as for GetSceneSnapshot.
	 * @return The collection's values in that world.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static FPlayCheckSceneCollectionValues GetMaterialCollection(const FString& Collection, const FString& World = TEXT(""));

	/**
	 * Lists every world the engine has right now (editor, PIE server and clients, -game) with the spec the World
	 * arguments take, its net mode and whether it has a local player. Changes nothing.
	 * @return The worlds.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static TArray<FPlayCheckSceneWorldInfo> ListSceneWorlds();

	/**
	 * Traces a line, or sweeps a sphere, through the world and lists what it hits, nearest first: each hit's actor,
	 * component, point, normal, distance, slope, physical material and whether it blocks the channel. Use it for what the
	 * player is aiming at (From player, no To), whether a path or a throw is clear, or what is between two things (To an
	 * actor: bReachedTarget says whether anything else is in the way). Use instead of hand-written Python line traces.
	 * Changes nothing.
	 * @param From Where the trace starts: player (the viewing player's pawn, from its eyes, along its aim), player:N, camera (the player's view point and view), point:X,Y,Z or point:X,Y,Z,Yaw, or an actor's label or name (a pawn's eyes, else its bounds centre). From's own actor is never hit.
	 * @param To Where it ends: point:X,Y,Z, or an actor's label or name (its bounds centre). Empty to trace Distance along Direction.
	 * @param Direction The direction to trace when To is empty, in world space; unset for where From faces.
	 * @param Distance How far to trace when To is empty, in centimetres.
	 * @param Radius 0 for a line; above 0, sweep a sphere of this radius.
	 * @param Channel The collision channel: Visibility (what blocks sight), Camera, WorldStatic, WorldDynamic, Pawn, PhysicsBody, or a project channel.
	 * @param bAllHits List everything along the whole path, through walls, each marked with whether it blocks Channel. Off: stop at the first thing that blocks.
	 * @param bTraceComplex Trace against meshes' render triangles instead of their simple collision.
	 * @param MaxHits Most hits to list; 1..100.
	 * @param World Which world, as for GetSceneSnapshot.
	 * @return The hits, and where the trace started and ended.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Direction = ""), Category = "PlayCheck")
	static FPlayCheckSceneTrace TraceScene(const FString& From, const FString& To, TOptional<FVector> Direction, double Distance = 10000.0, double Radius = 0.0,
		ECollisionChannel Channel = ECC_Visibility, bool bAllHits = false, bool bTraceComplex = false, int32 MaxHits = 20, const FString& World = TEXT(""));

	/**
	 * Tests whether a point can see each matching actor, from rays to its bounds centre, top, bottom and both sides:
	 * bVisible, VisibleFraction (1 in the open, 0 fully behind cover, in between partly covered) and what blocks the view
	 * and how far away. Use it for cover, who can see whom, and whether a blast or a sound reaches someone (From the blast
	 * point). Nearest first. Changes nothing.
	 * @param From Where sight is measured from, as TraceScene's From: player (its eyes), camera, point:X,Y,Z, or an actor's label or name.
	 * @param Classes Only targets of these classes or their subclasses, as class paths; unset or empty for any.
	 * @param Tags Only targets carrying at least one of these tags; unset or empty for any.
	 * @param NamePattern Only targets whose label or name matches: a case-insensitive substring, or /regex/. Empty for any.
	 * @param Radius Only targets whose bounds come within this many centimetres of From; 0 for no limit.
	 * @param MaxTargets Most targets to test, nearest first; 1..200.
	 * @param Channel The channel that blocks sight: Visibility by default.
	 * @param bIncludeEnvironment Also test lights, volumes and other non-gameplay actors.
	 * @param bTraceComplex Trace against meshes' render triangles instead of their simple collision.
	 * @param World Which world, as for GetSceneSnapshot.
	 * @param bIgnoreOtherTargets The other matching actors do not block sight, only the rest of the scene: for cover, where a dummy in front of another is not cover. Off by default (the physical answer).
	 * @return Each target's visibility, nearest first.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Classes = "", CPP_Default_Tags = ""), Category = "PlayCheck")
	static FPlayCheckSceneSight CheckLineOfSight(const FString& From, TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags,
		const FString& NamePattern = TEXT(""), double Radius = 0.0, int32 MaxTargets = 50, ECollisionChannel Channel = ECC_Visibility, bool bIncludeEnvironment = false,
		bool bTraceComplex = false, const FString& World = TEXT(""), bool bIgnoreOtherTargets = false);

	/**
	 * Says what is under the player, an actor or a point, or under every matching actor: whether there is ground within
	 * MaxDepth, the height of the actor's bottom above it (0 standing on it, positive in the air, negative sunk in),
	 * bGrounded, the ground's actor, slope and physical material, and whether the slope is walkable for a character.
	 * For characters it also reports what their movement component thinks (MovementMode, bMovementOnGround), so a
	 * mismatch shows. Use it for landing, resting, floating or falling-through checks. Changes nothing.
	 * @param Subject What to probe when no filter is set: player, player:N, point:X,Y,Z, or an actor's label or name.
	 * @param Classes Probe every actor of these classes or their subclasses instead of Subject.
	 * @param Tags Probe every actor carrying one of these tags instead of Subject.
	 * @param NamePattern Probe every actor whose label or name matches (a case-insensitive substring, or /regex/) instead of Subject.
	 * @param MaxDepth How far below to look for ground, in centimetres.
	 * @param GroundedTolerance An actor at most this many centimetres above the ground counts as grounded.
	 * @param Channel The channel the ground blocks: Visibility by default; Pawn for what a character stands on.
	 * @param MaxActors Most actors to probe when a filter is set, nearest the viewing player first; 1..200.
	 * @param World Which world, as for GetSceneSnapshot.
	 * @return What is under each.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Classes = "", CPP_Default_Tags = ""), Category = "PlayCheck")
	static FPlayCheckSceneGround ProbeGround(const FString& Subject, TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags,
		const FString& NamePattern = TEXT(""), double MaxDepth = 10000.0, double GroundedTolerance = 5.0, ECollisionChannel Channel = ECC_Visibility, int32 MaxActors = 50,
		const FString& World = TEXT(""));

	/**
	 * Lists the actors whose collision is inside a sphere, box or capsule, nearest bounds first, with the components
	 * inside it. With bCheckLineOfSight, also whether the centre can see each one, as CheckLineOfSight does: who a
	 * blast of that radius reaches, and who is behind cover. Use it for area-of-effect, trigger-volume and pickup-range
	 * checks. Changes nothing.
	 * @param Center The shape's centre: player (the pawn's location), camera, point:X,Y,Z[,Yaw], or an actor's label or name (its location). Its own actor is left out unless bIncludeCenterActor.
	 * @param Shape Sphere, Box (Extent on each world axis, not rotated) or Capsule (upright).
	 * @param Radius The sphere's or capsule's radius, in centimetres.
	 * @param Extent The box's half size on each axis; unset for 100 cm.
	 * @param HalfHeight The capsule's half height, centre to each end, at least Radius; 0 for Radius.
	 * @param Classes Only actors of these classes or their subclasses, as class paths; unset or empty for any.
	 * @param Tags Only actors carrying at least one of these tags; unset or empty for any.
	 * @param NamePattern Only actors whose label or name matches: a case-insensitive substring, or /regex/. Empty for any.
	 * @param bCheckLineOfSight Also test line of sight from the centre to each listed actor.
	 * @param SightChannel The channel that blocks line of sight.
	 * @param bIncludeCenterActor Also list the centre's own actor.
	 * @param bIncludeEnvironment Also list lights, volumes and other non-gameplay actors.
	 * @param MaxActors Most actors to list; 1..200.
	 * @param World Which world, as for GetSceneSnapshot.
	 * @param bIgnoreOtherTargets With bCheckLineOfSight, the other listed actors do not block sight, only the rest of the scene: who a blast reaches when only walls and props are cover.
	 * @return The actors inside the shape.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_Extent = "", CPP_Default_HalfHeight = "0.000000",
		CPP_Default_Classes = "", CPP_Default_Tags = ""), Category = "PlayCheck")
	static FPlayCheckSceneOverlap OverlapScene(const FString& Center, EPlayCheckSceneOverlapShape Shape, double Radius, TOptional<FVector> Extent, double HalfHeight,
		TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags, const FString& NamePattern = TEXT(""), bool bCheckLineOfSight = false,
		ECollisionChannel SightChannel = ECC_Visibility, bool bIncludeCenterActor = false, bool bIncludeEnvironment = false, int32 MaxActors = 50,
		const FString& World = TEXT(""), bool bIgnoreOtherTargets = false);

	/**
	 * Starts recording the scene every frame, like video but data: each tracked actor's location, rotation and velocity,
	 * and any game properties you name (such as Health), after every world tick, cheaply enough to leave on while you
	 * play, drive or capture. Read a window of frames back with GetRecordedFrames during or after recording; to check a
	 * whole run with a script, read the JSON Lines file (Files.JsonLinesPath in the status StopSceneRecording returns),
	 * which holds every frame. Frame numbers match PlayCheck capture manifests' engine_frame.
	 * @param Classes Only track actors of these classes or their subclasses, as class paths, as for GetSceneSnapshot; unset or empty for any.
	 * @param Tags Only track actors carrying at least one of these tags; unset or empty for any.
	 * @param Properties Game properties to record for each tracked actor, by name or path as for GetSceneSnapshot (Health, HealthComponent.Health); written when they change, and in every frame read back. The status's PropertiesNotFound lists any no tracked actor has.
	 * @param NamePattern Only track actors whose label or name matches: a case-insensitive substring, or /regex/. Empty for any.
	 * @param Subject What frames measure distance and bearing from, as for GetSceneSnapshot.
	 * @param EveryNFrames Sample every Nth world tick; 1 for every frame.
	 * @param bWriteJsonLines Write a JSON Lines file next to the binary one, on a background thread: a header line, then a line per actor added or removed and one per frame with every tracked actor. On by default; turn it off only for very large scenes.
	 * @param bIncludeEnvironment Also track lights, volumes and other non-gameplay actors.
	 * @param Name File name under Saved/PlayCheck/Scene/Recordings/, or empty for map, net mode and frame.
	 * @param World Which world, as for GetSceneSnapshot.
	 * @param bCaptureLogs Also record the game's log lines, each with the engine frame it was logged in, for GetRecordedLogs. On by default; turn it off on a very chatty game.
	 * @param LogVerbosity The most verbose log lines to record: Warning keeps errors and warnings, Log (the default) everything but Verbose.
	 * @param LogCategories Only record log lines whose category matches: a case-insensitive substring, or /regex/ (/^LogNet/). Empty for all.
	 * @param bRecordEffects Also record each effect (Niagara or Cascade system) that starts or stops playing, for GetRecordedEffects. On by default.
	 * @return The recording's status.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write", CPP_Default_Classes = "", CPP_Default_Tags = "", CPP_Default_Properties = ""), Category = "PlayCheck")
	static FPlayCheckSceneRecordingStatus StartSceneRecording(TOptional<TArray<TSubclassOf<AActor>>> Classes, TOptional<TArray<FName>> Tags,
		TOptional<TArray<FString>> Properties, const FString& NamePattern = TEXT(""), const FString& Subject = TEXT("player"), int32 EveryNFrames = 1, bool bWriteJsonLines = true,
		bool bIncludeEnvironment = false, const FString& Name = TEXT(""), const FString& World = TEXT(""), bool bCaptureLogs = true,
		EPlayCheckSceneLogVerbosity LogVerbosity = EPlayCheckSceneLogVerbosity::Log, const FString& LogCategories = TEXT(""), bool bRecordEffects = true);

	/**
	 * Stops the recording, finishes writing its files, and keeps it readable through GetRecordedFrames until the next one
	 * starts. The status's Files.JsonLinesPath is the whole run as JSON Lines, one frame per line, for a script to check.
	 * @param World Which world, as for GetSceneSnapshot.
	 * @return The final status, including the file paths and the per-frame sampling cost.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Write"), Category = "PlayCheck")
	static FPlayCheckSceneRecordingStatus StopSceneRecording(const FString& World = TEXT(""));

	/**
	 * Reports the recording's progress and changes nothing: frames, actors, bytes, per-frame sampling cost and files.
	 * @param World Which world, as for GetSceneSnapshot.
	 * @return The status.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read"), Category = "PlayCheck")
	static FPlayCheckSceneRecordingStatus GetSceneRecordingStatus(const FString& World = TEXT(""));

	/**
	 * Reads recorded frames: per frame, every tracked actor's location, rotation, velocity, recorded properties, and
	 * distance, bearing and direction from the subject. Use FromFrame/ToFrame and Every to scan for when something
	 * happened, and NamePattern to follow a few actors. For every frame of a long run, read the recording's JSON Lines
	 * file with a script instead. Decodes only from the keyframe before the first frame returned. Changes nothing.
	 * @param FromFrame First engine frame; unset for the start of the recording.
	 * @param ToFrame Last engine frame; unset for the latest.
	 * @param Every Keep every Nth matching frame.
	 * @param NamePattern Only actors whose name matches: a case-insensitive substring, or /regex/. Empty for all.
	 * @param MaxFrames Most frames to return, the latest kept when more match; 1..1000.
	 * @param World Which world, as for GetSceneSnapshot.
	 * @return The frames.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_FromFrame = "", CPP_Default_ToFrame = ""), Category = "PlayCheck")
	static FPlayCheckSceneFrames GetRecordedFrames(TOptional<int64> FromFrame, TOptional<int64> ToFrame, int32 Every = 1,
		const FString& NamePattern = TEXT(""), int32 MaxFrames = 30, const FString& World = TEXT(""));

	/**
	 * Reads the log lines a recording captured (those at its LogVerbosity, Log by default, and in its LogCategories, unless
	 * started with CaptureLogs off), each with the engine frame it was logged in and that frame's world and server time
	 * (with EveryNFrames above 1, the next recorded frame's), so a line joins the recorded frame and the PlayCheck capture
	 * frame (engine_frame) of the same number. Use it to find what was logged around a moment, or when a warning first
	 * appeared. A Blueprint script exception is one entry with Kind BlueprintException, category BlueprintException, its
	 * Site (BP_Door_C.Open), ExceptionType and CallStack, in place of the LogScript and PIE lines the engine logs for it;
	 * CategoryPattern=BlueprintException lists only those. Kind LinesDropped marks where lines were lost because too many
	 * arrived between two samples, and bTruncated a message cut at 4096 characters. Changes nothing.
	 * @param FromFrame First engine frame; unset for the start of the recording.
	 * @param ToFrame Last engine frame; unset for the latest.
	 * @param CategoryPattern Only lines whose category matches: a case-insensitive substring, or /regex/ (/^LogNet/). Empty for all.
	 * @param TextPattern Only lines whose message matches, likewise. Empty for all.
	 * @param Verbosity The most verbose lines to include: Warning keeps errors and warnings, Log keeps everything recorded by default.
	 * @param MaxLines Most lines to return, the latest kept when more match; 1..5000.
	 * @param World Which world, as for GetSceneSnapshot.
	 * @return The lines, oldest first.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_FromFrame = "", CPP_Default_ToFrame = ""), Category = "PlayCheck")
	static FPlayCheckSceneLogs GetRecordedLogs(TOptional<int64> FromFrame, TOptional<int64> ToFrame, const FString& CategoryPattern = TEXT(""),
		const FString& TextPattern = TEXT(""), EPlayCheckSceneLogVerbosity Verbosity = EPlayCheckSceneLogVerbosity::Log, int32 MaxLines = 200,
		const FString& World = TEXT(""));

	/**
	 * Lists the effects (Niagara and Cascade systems) a recording saw start, oldest first, each with its asset, owner (unset
	 * for one spawned at a location), place, start frame and end frame, and a count per asset. To check how many of an
	 * effect a moment played on each machine (a doubled explosion on the shooting client, say), record every world,
	 * then read each one's effects over the moment's frame range: even an effect that lasts one frame is counted.
	 * Changes nothing.
	 * @param FromFrame First engine frame an effect may start on; unset for the start of the recording.
	 * @param ToFrame Last engine frame an effect may start on; unset for the latest.
	 * @param AssetPattern Only effects whose asset name matches: a case-insensitive substring, or /regex/. Empty for all.
	 * @param MaxEffects Most effects to list, the earliest kept when more match (CountsByAsset still counts all); 1..5000.
	 * @param World Which world, as for GetSceneSnapshot.
	 * @return The effects and counts.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_FromFrame = "", CPP_Default_ToFrame = ""), Category = "PlayCheck")
	static FPlayCheckSceneRecordedEffects GetRecordedEffects(TOptional<int64> FromFrame, TOptional<int64> ToFrame, const FString& AssetPattern = TEXT(""),
		int32 MaxEffects = 200, const FString& World = TEXT(""));

	/**
	 * Merges the log lines of several recording files into one list ordered by server world time: a dedicated server's
	 * and its clients' recordings, or each world of a multiplayer PIE session. Each line names the file it came from. A
	 * line from outside any world, which every world's recording in one process has, is kept once (Stats.DuplicatesMerged
	 * counts the copies left out).
	 * Pass the .pcsrec paths the recordings' status returned (Files.BinaryPath). Changes nothing.
	 * @param RecordingPaths The .pcsrec files to merge.
	 * @param FromServerTimeMs First server world time to include, in milliseconds; unset for the start.
	 * @param ToServerTimeMs Last server world time to include; unset for the end.
	 * @param CategoryPattern Only lines whose category matches: a case-insensitive substring, or /regex/. Empty for all.
	 * @param TextPattern Only lines whose message matches, likewise. Empty for all.
	 * @param Verbosity The most verbose lines to include.
	 * @param MaxLines Most lines to return, the latest kept when more match; 1..5000.
	 * @return The merged lines, oldest first, and the recordings they came from.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, PythonCallable, AIAccessMode = "Read", CPP_Default_FromServerTimeMs = "", CPP_Default_ToServerTimeMs = ""), Category = "PlayCheck")
	static FPlayCheckSceneTimeline GetSceneTimeline(const TArray<FString>& RecordingPaths, TOptional<int64> FromServerTimeMs, TOptional<int64> ToServerTimeMs,
		const FString& CategoryPattern = TEXT(""), const FString& TextPattern = TEXT(""), EPlayCheckSceneLogVerbosity Verbosity = EPlayCheckSceneLogVerbosity::Log,
		int32 MaxLines = 200);
};
