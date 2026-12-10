// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "GameFramework/Actor.h"
#include "Templates/SubclassOf.h"

#include "PlayCheckSceneTypes.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogPlayCheckScene, Log, All);

// Optional fields are VisibleAnywhere rather than BlueprintReadOnly: Blueprint has no optional type, and Python reaches
// a property that is either. Positions and sizes are whole centimetres, angles whole degrees, times whole milliseconds or microseconds.
// Bearings are measured from the subject's facing, positive to the right. Distance is pivot to pivot;
// BoundsDistance is to the nearest point of the actor's bounds.

/** How much a scene snapshot says about each actor. */
UENUM(BlueprintType)
enum class EPlayCheckSceneDetail : uint8
{
	/** Counts by kind, class, direction and distance band, plus the nearest actors with distance and bearing. */
	Summary,
	/** Summary plus Standard per actor: rotation, size, velocity, tags, owner, attachment, pawn and network facts. */
	Standard,
	/** Standard plus Full per actor: mobility, physics, components and attached children. */
	Full,
};

/** A coarse, readable category for an actor. Light, Volume, System and Environment are left out by default. */
UENUM(BlueprintType)
enum class EPlayCheckSceneKind : uint8
{
	Player,
	Pawn,
	Camera,
	PlayerStart,
	Light,
	Volume,
	System,
	Environment,
	StaticMesh,
	Actor,
};

/** Which of eight 45-degree sectors around the subject's facing an actor is in. */
UENUM(BlueprintType)
enum class EPlayCheckSceneDirection : uint8
{
	Ahead,
	AheadRight,
	Right,
	BehindRight,
	Behind,
	BehindLeft,
	Left,
	AheadLeft,
};

/** What distances and bearings were measured from. */
UENUM(BlueprintType)
enum class EPlayCheckSceneSubjectKind : uint8
{
	/** Subject "none": no distances or bearings. */
	None,
	/** A player's pawn. */
	Player,
	/** A player's view point (subject "camera", or a player with no pawn). */
	Camera,
	/** A fixed point. */
	Point,
	/** A named actor. */
	Actor,
};

/** A log line's verbosity, most severe first, as UE_LOG names it. */
UENUM(BlueprintType)
enum class EPlayCheckSceneLogVerbosity : uint8
{
	Error,
	Warning,
	Display,
	Log,
	Verbose,
};

/** What a recorded log entry is. */
UENUM(BlueprintType)
enum class EPlayCheckSceneLogKind : uint8
{
	/** A line some code logged. */
	Line,
	/** A Blueprint script exception, once, in place of the LogScript and PIE lines the engine logs for it. */
	BlueprintException,
	/** Lines dropped here, because more arrived between two samples than the recorder holds. */
	LinesDropped,
};

/** What a scene snapshot covers and how it is described. Every field has a usable default. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneQuery
{
	GENERATED_BODY()

	/** How much to say about each actor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	EPlayCheckSceneDetail Detail = EPlayCheckSceneDetail::Summary;

	/**
	 * What distances and bearings are measured from: "player" (the local viewing player's pawn; on a dedicated
	 * server the first player's), "player:N" (the Nth player controller in this world), "camera" (the viewing
	 * player's view point), "point:X,Y,Z" or "point:X,Y,Z,Yaw", "none", or an actor's label or name.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Subject = TEXT("player");

	/** Only actors whose bounds come within this many centimetres of the subject; 0 for no limit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double Radius = 0.0;

	/** Only actors of one of these classes or their subclasses. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<TSubclassOf<AActor>> Classes;

	/** Only actors carrying at least one of these actor tags. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FName> Tags;

	/** Only actors whose label or name matches: a case-insensitive substring, or a regular expression between slashes (/^Crate_/). Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString NamePattern;

	/** Also include lights, volumes, sky, fog, navigation data and other non-gameplay actors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bIncludeEnvironment = false;

	/** Measure bearings from the subject's view (control rotation) instead of its body facing. Only differs for a player pawn. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bBearingFromView = false;

	/** Most actors to list, nearest first; 0 for the detail's default (Summary 10, Standard 50, Full 20). At most 1000. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 MaxActors = 0;

	/**
	 * Game properties to report for each listed actor, as text, by name or path: Health, a Blueprint variable such as
	 * TotalDamage, HealthComponent.Health, Ammo[0]. Materials[N] on a mesh component is the material its slot N renders
	 * with, and a name after it is that material's parameter as rendered: Mesh.Materials[0].Paint Tint. An actor without a
	 * property just leaves it out.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Properties;

	/**
	 * Also list the effects (Niagara and Cascade systems) playing in the world, including the ones spawned at a location
	 * that belong to no actor, with a count per effect asset.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bIncludeEffects = false;

	/** Only effects whose asset name matches: a case-insensitive substring, or a regular expression between slashes. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString EffectPattern;
};

/** What a scene recording tracks and how it is written. Every field has a usable default. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneRecordOptions
{
	GENERATED_BODY()

	/** File name under Saved/PlayCheck/Scene/Recordings/, without extension; empty for map, net mode and frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Name;

	/** What frames measure distances and bearings from, as for snapshots. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Subject = TEXT("player");

	/** Only track actors of one of these classes or their subclasses. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<TSubclassOf<AActor>> Classes;

	/** Only track actors carrying at least one of these tags. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FName> Tags;

	/** Only track actors whose label or name matches: a case-insensitive substring, or a regular expression between slashes. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString NamePattern;

	/** Also track lights, volumes, sky, fog and other non-gameplay actors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bIncludeEnvironment = false;

	/**
	 * Game properties to record for each tracked actor alongside its transform, by name or path as for snapshots
	 * (Health, HealthComponent.Health). Sampled every recorded frame and written when they change.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Properties;

	/**
	 * Also record log lines (at LogVerbosity, from LogCategories) on the timeline, stamped with the engine frame each was
	 * logged in and that frame's world and server time, or the next recorded frame's when EveryNFrames skips it; no
	 * change to any UE_LOG call is needed. Under multiplayer PIE each world's recording
	 * gets the lines logged while that world ticked, plus lines from other threads and the editor.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bCaptureLogs = true;

	/** The most verbose log lines to record: Log by default, so Verbose lines cost nothing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	EPlayCheckSceneLogVerbosity LogVerbosity = EPlayCheckSceneLogVerbosity::Log;

	/** Only record log lines whose category matches: a case-insensitive substring, or a regular expression between slashes (/^LogNet/). Empty for all. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString LogCategories;

	/**
	 * Also record each effect (Niagara or Cascade system) that starts or stops playing, with its asset, place and owner,
	 * for GetRecordedEffects: how many of each a shot or explosion played in this world, even ones that last one frame.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bRecordEffects = true;

	/** Sample every Nth world tick; 1 for every frame. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 EveryNFrames = 1;

	/** Write every tracked actor every Nth sample, and in between only the ones that moved. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 KeyframeEveryNSamples = 60;

	/** Movement below which an actor counts as unchanged between keyframes, in centimetres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	float PositionTolerance = 0.5f;

	/** Rotation below which an actor counts as unchanged between keyframes, in degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	float RotationTolerance = 0.1f;

	/** Velocity change below which an actor counts as unchanged between keyframes, in centimetres per second. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	float VelocityTolerance = 1.0f;

	/** Write the binary recording (.pcsrec) to disk on a background thread as it records. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bWriteBinaryFile = true;

	/**
	 * Also write the recording as JSON Lines (.jsonl) on a background thread: a header line, then one line per actor
	 * added or removed and one per frame, every frame with every tracked actor's state. For reading a whole run with a
	 * script instead of a window at a time through GetRecordedFrames.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bWriteJsonLines = true;

	/**
	 * Stop recording once the whole recording reaches this many megabytes. Every sealed chunk stays in memory, even
	 * after it is written to disk, so GetRecordedFrames can read any frame back; this caps the recording, not a buffer.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 MaxMemoryMB = 512;
};

/** A world the engine has a context for. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneWorldInfo
{
	GENERATED_BODY()

	/** The spec the World argument takes for this world: editor, server, client, pie:N, or the world's name. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Spec;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	/** The map's package path, without the PIE instance prefix. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Map;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TEnumAsByte<EWorldType::Type> Type = EWorldType::None;

	/** As the engine names it: Standalone, Dedicated Server, Listen Server or Client. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString NetMode;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> PIEInstance;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bHasLocalPlayer = false;
};

/** When a snapshot was taken. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneTime
{
	GENERATED_BODY()

	/** The engine frame number: the same counter as a PlayCheck capture manifest's engine_frame. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 Frame = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 WorldTimeMs = 0;

	/** The server's clock as this process knows it: the one value every process shares, for lining files up. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int64> ServerWorldTimeMs;
};

USTRUCT(BlueprintType)
struct FPlayCheckScenePawnInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Controller;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bPlayerControlled = false;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString PlayerName;

	/** The character movement mode without its MOVE_ prefix, for characters. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FString> MovementMode;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<bool> bGrounded;
};

/** What distances and bearings in a snapshot were measured from. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneSubjectInfo
{
	GENERATED_BODY()

	/** The Subject argument as given. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Spec;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneSubjectKind Kind = EPlayCheckSceneSubjectKind::None;

	/**
	 * The subject actor, when there is one: pass it to tools that take an actor reference, such as
	 * EditorToolset.ActorToolset. Tools that take an actor's name match Id (or Name when Id is empty).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TObjectPtr<AActor> Actor;

	/** The actor's label (its name in cooked builds). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	/**
	 * The object name, when it differs from the label in Name. PlayCheck's camera and drive tools match object names: pass
	 * it as PlayCheckCameraToolset.StageCamera's NameFilter or PlayCheckDriveToolset.FrameActor's ActorName.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Class;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	/** The yaw bearings are measured from. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 FacingYaw = 0;

	/** True when FacingYaw is a view rotation (the camera's, or control rotation with BearingFromView); false for a body facing or a point's given yaw. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bFacingFromView = false;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> ViewYaw;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FVector> Velocity;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> Speed;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FPlayCheckScenePawnInfo> Pawn;

	/** The query's Properties the subject actor has, path to value as text: the subject is not in the actor list. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<TMap<FString, FString>> Properties;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Note;
};

USTRUCT(BlueprintType)
struct FPlayCheckSceneNetInfo
{
	GENERATED_BODY()

	/**
	 * The actor's network id: the same actor has the same one on the server and every client. Its NetGUID, or under Iris
	 * replication iris:<handle id>. Empty when it has none (not replicated, or not replicated yet).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString NetGuid;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bReplicates = false;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TEnumAsByte<ENetRole> Role = ROLE_None;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TEnumAsByte<ENetRole> RemoteRole = ROLE_None;
};

USTRUCT(BlueprintType)
struct FPlayCheckSceneAttachment
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TObjectPtr<AActor> Actor;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FName Socket;
};

USTRUCT(BlueprintType)
struct FPlayCheckSceneComponentInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Class;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bVisible = false;

	/** The collision profile, or "none" when collision is off. Empty for components that cannot collide. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Collision;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FVector> RelativeLocation;
};

/** What Standard detail adds per actor. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneActorStandard
{
	GENERATED_BODY()

	/** The first native class, when Class is a Blueprint. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString NativeClass;

	/** The streamed level's package, when the actor is not in the persistent level. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Level;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FRotator Rotation = FRotator::ZeroRotator;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FVector> Scale;

	/** The full size of the actor's gameplay bounds. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Size = FVector::ZeroVector;

	/** The bounds' centre, when it is more than a centimetre from Location. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FVector> BoundsCenter;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> BoundsDistance;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FVector> Velocity;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> Speed;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FName> Tags;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FString> Owner;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FPlayCheckSceneAttachment> AttachedTo;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bHidden = false;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bCollisionEnabled = true;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FPlayCheckScenePawnInfo> Pawn;

	/** Network facts, outside standalone worlds. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FPlayCheckSceneNetInfo> Net;
};

/** What Full detail adds per actor. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneActorFull
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TEnumAsByte<EComponentMobility::Type> Mobility = EComponentMobility::Static;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<bool> bSimulatingPhysics;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneComponentInfo> Components;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bComponentsTruncated = false;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FString> Children;
};

/** One actor in a snapshot. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneActor
{
	GENERATED_BODY()

	/**
	 * The actor itself: pass it to tools that take an actor reference, such as EditorToolset.ActorToolset. Tools that
	 * take an actor's name match Id (or Name when Id is empty).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TObjectPtr<AActor> Actor;

	/** The actor's label (its name in cooked builds). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	/**
	 * The object name, when it differs from the label in Name. PlayCheck's camera and drive tools match object names: pass
	 * it as PlayCheckCameraToolset.StageCamera's NameFilter or PlayCheckDriveToolset.FrameActor's ActorName.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Id;

	/** The class, without a Blueprint's _C suffix. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Class;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneKind Kind = EPlayCheckSceneKind::Actor;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	/** Pivot to pivot, from the subject. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> Distance;

	/** Degrees from the subject's facing, positive to the right, -180..180. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> Bearing;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<EPlayCheckSceneDirection> Direction;

	/** The actor's Z minus the subject's; positive is above. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> HeightDelta;

	/** Set at Standard and Full detail. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FPlayCheckSceneActorStandard> Standard;

	/** Set at Full detail. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FPlayCheckSceneActorFull> Full;

	/** The query's Properties this actor has, path to value as text. Unset when it has none of them. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<TMap<FString, FString>> Properties;
};

/** Counts over every matched actor, not only the listed ones. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneCounts
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TMap<FString, int32> ByKind;

	/** The 20 commonest classes, the rest under "other". */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TMap<FString, int32> ByClass;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TMap<FString, int32> ByDirection;

	/** Bands of distance to bounds: 0-5m, 5-20m, 20-50m, 50m+. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TMap<FString, int32> ByDistance;
};

/** Where a snapshot's build time went, in microseconds. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneTiming
{
	GENERATED_BODY()

	/** Walking, classifying, measuring and filtering actors. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 CollectUs = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SortUs = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 CountUs = 0;

	/** Filling in the listed actors. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 DescribeUs = 0;
};

USTRUCT(BlueprintType)
struct FPlayCheckSceneStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 ActorsInWorld = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SkippedNonSpatial = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SkippedEnvironment = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Matched = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Returned = 0;

	/** True when MaxActors cut the list. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bTruncated = false;

	/** Requested Properties that no listed actor or subject has: a misspelt name, or a property on another class. Set, perhaps empty, whenever Properties were asked for. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<TArray<FString>> PropertiesNotFound;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTiming Timing;
};

/** An effect (a Niagara or Cascade system) playing in a world. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneEffect
{
	GENERATED_BODY()

	/** The effect asset's name, such as NS_Rocket_Impact: what counts are keyed by. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString AssetName;

	/** The effect asset's path. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Asset;

	/** The component's object name. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Component;

	/** The label of the actor it is attached to or belongs to; unset for an effect spawned at a location, which belongs to no actor. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FString> Owner;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	/** From the subject, when there is one. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> Distance;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> Bearing;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<EPlayCheckSceneDirection> Direction;
};

/** The effects playing in a world at one frame. A dedicated server plays none: the engine spawns effects only where something renders. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneEffects
{
	GENERATED_BODY()

	/** Every playing effect that matches EffectPattern, not only the listed ones. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Playing = 0;

	/** Playing effects per asset name. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TMap<FString, int32> CountsByAsset;

	/** Nearest first, or by asset name when there is no subject; at most MaxActors. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneEffect> List;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bTruncated = false;
};

/** The state of a world at one frame, relative to a subject. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneSnapshot
{
	GENERATED_BODY()

	/** Bumped on any change a reader would notice. 2: Id moved from Standard to every actor. 3: Effects, and NetGuid under Iris. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SchemaVersion = 3;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneDetail Detail = EPlayCheckSceneDetail::Summary;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneWorldInfo World;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTime Time;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneSubjectInfo Subject;

	/** The query as applied, with MaxActors resolved to the number actually used. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneQuery Query;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneCounts Counts;

	/** Nearest bounds first, or by name when there is no subject. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneActor> Actors;

	/** Set with IncludeEffects. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FPlayCheckSceneEffects> Effects;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneStats Stats;
};

USTRUCT(BlueprintType)
struct FPlayCheckSceneRecordingFiles
{
	GENERATED_BODY()

	/** Where the binary file ends up. Until the recording stops it is written next to it as <path>.partial. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString BinaryPath;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 BinaryBytes = 0;

	/**
	 * The JSON Lines file, for reading the whole run with a script: line 1 is the recording header, then an
	 * {"event":"actorAdded"|"actorRemoved"} line per actor event and one line per frame with every tracked actor.
	 * Written as <path>.partial until the recording stops.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString JsonLinesPath;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 JsonLinesBytes = 0;

	/** Total worker time spent converting to JSON Lines. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 BackgroundConvertUs = 0;

	/** True while the background task still has chunks to write. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bBackgroundBusy = false;

	/** Why a file could not be written (a full disk, say); empty when every write succeeded. A failed file stays at its .partial path. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString WriteError;
};

/** A recording's progress. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneRecordingStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bRecording = false;

	/** Empty when nothing has been recorded in this world. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString StoppedBecause;

	/** The first recorded frame; before the first sample, the engine frame recording started on. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 StartFrame = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 LastFrame = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 Frames = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 ActorsTracked = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 ActorsAdded = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 ActorsRemoved = 0;

	/** Actor samples written; between keyframes only actors that moved are written. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 SamplesWritten = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 Bytes = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 BytesPerFrame = 0;

	/** Game-thread time to sample one frame. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SampleUsAverage = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SampleUsMax = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SampleUsLast = 0;

	/** Requested Properties that no tracked actor has had so far: a misspelt name, or a property on another class. Set, perhaps empty, once a frame with Properties is recorded. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<TArray<FString>> PropertiesNotFound;

	/** Log lines recorded so far (with CaptureLogs). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 LogLines = 0;

	/** Log lines dropped because more arrived between two samples than the recorder holds (100000). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 LogLinesDropped = 0;

	/** Effects that started playing while recording (with RecordEffects). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 EffectsStarted = 0;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FPlayCheckSceneRecordingFiles> Files;
};

/** A recording's header: what was recorded, where and how. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneRecordingInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 FormatVersion = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneWorldInfo World;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 StartFrame = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 StartWorldTimeMs = 0;

	/** The recording process's id. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 ProcessId = 0;

	/** The recording process's instance GUID (FApp::GetInstanceId), so a timeline can tell recordings that saw the same log (one multiplayer PIE session) from other processes', on any machine. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString ProcessInstance;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneRecordOptions Options;
};

/** An actor a recording tracked. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneRecordedActor
{
	GENERATED_BODY()

	/** The recording's id for the actor, used in every frame. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Id = 0;

	/** The actor's label (its name in cooked builds), as frames name it. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	/**
	 * The object name, which is how Print String and UE_LOG lines name an actor ("[BP_Grenade_C_0] ...") and what
	 * PlayCheck's camera and drive tools match. A frame NamePattern matches it as well as Name. Empty in recordings
	 * made before it was recorded.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString ObjectName;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Class;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneKind Kind = EPlayCheckSceneKind::Actor;

	/** The engine frame tracking started on. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 AddedFrame = 0;

	/** The engine frame the actor was destroyed on, if it was. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int64> RemovedFrame;
};

/** One actor in one recorded frame. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneFrameActor
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Id = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FRotator Rotation = FRotator::ZeroRotator;

	/** Always set; zero when the actor is still. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FVector> Velocity;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> Speed;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> Distance;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> Bearing;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<EPlayCheckSceneDirection> Direction;

	/** The recording's Properties this actor has at this frame, path to value as text. Unset when it has none of them. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<TMap<FString, FString>> Properties;
};

USTRUCT(BlueprintType)
struct FPlayCheckSceneFrameSubject
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 FacingYaw = 0;
};

/** One recorded frame: every live tracked actor, carried forward from the last keyframe. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneFrame
{
	GENERATED_BODY()

	/** The engine frame number: the same counter as a PlayCheck capture manifest's engine_frame. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 Frame = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 WorldTimeMs = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 ServerWorldTimeMs = 0;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FPlayCheckSceneFrameSubject> Subject;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneFrameActor> Actors;
};

USTRUCT(BlueprintType)
struct FPlayCheckSceneFramesStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 FramesInRecording = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 FramesMatched = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 FramesReturned = 0;

	/** True when MaxFrames cut the frames; the latest are kept. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bTruncated = false;

	/** Frames decoded to answer: from the keyframe before the first returned frame. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 FramesDecoded = 0;
};

/** Frames read back from a recording. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneFrames
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneRecordingInfo Recording;

	/** The tracked actors that match the name filter. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneRecordedActor> Actors;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneFrame> Frames;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneFramesStats Stats;
};

/** A JSON Lines recording's line for an actor that started or stopped being tracked. Frame lines are FPlayCheckSceneFrame. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneRecordingEvent
{
	GENERATED_BODY()

	/** actorAdded or actorRemoved. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Event;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneRecordedActor Actor;
};

/** One log line on a recording's timeline. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneLogEntry
{
	GENERATED_BODY()

	/** The engine frame it was logged in: the counter recorded frames and PlayCheck capture manifests' engine_frame use. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 Frame = 0;

	/** Its frame's world time: of the frame itself when that frame was recorded, else of the first recorded frame after it. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 WorldTimeMs = 0;

	/** The server's world time at the same moment; the clock that orders lines from several processes. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 ServerWorldTimeMs = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneLogVerbosity Verbosity = EPlayCheckSceneLogVerbosity::Log;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Category;

	/** The line; for a Blueprint exception its description; for LinesDropped, how many and why. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Message;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneLogKind Kind = EPlayCheckSceneLogKind::Line;

	/** True when Message was cut to 4096 characters. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bTruncated = false;

	/** A Blueprint exception's class and function: BP_Door_C.ExecuteUbergraph_BP_Door. Category is BlueprintException. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FString> Site;

	/** A Blueprint exception's type: AccessViolation, InfiniteLoop, NonFatalError, FatalError, AbortExecution or UserRaisedError. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FString> ExceptionType;

	/** A Blueprint exception's script call stack. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FString> CallStack;

	/** For LinesDropped: how many lines were lost at this point. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int64> LinesDropped;

	/** The PIE instance whose world was ticking when it was logged (for an exception, the world it was thrown in); unset outside PIE and for lines from other threads. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> PIEInstance;

	/** False for a line logged on another thread (its frame is the game thread's frame at that moment). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bGameThread = true;

	/** In a timeline merged from several recordings: the index of the one it came from in Sources. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> Source;
};

USTRUCT(BlueprintType)
struct FPlayCheckSceneLogsStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 LinesInRecording = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 LinesMatched = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 LinesReturned = 0;

	/** True when more lines matched than MaxLines; the latest are kept. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bTruncated = false;

	/** In a timeline: lines left out because another recording from the same process had the same line (a line from outside any world reaches every world's recording). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 DuplicatesMerged = 0;
};

/** A recording's log lines, oldest first. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneLogs
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneRecordingInfo Recording;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneLogEntry> Lines;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneLogsStats Stats;
};

/** One recording in a merged timeline. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneTimelineSource
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Path;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneRecordingInfo Recording;
};

/** Log lines from several recordings (a server's and its clients', say) in one list, ordered by server world time. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneTimeline
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneTimelineSource> Sources;

	/** Oldest first; each line's Source is its recording's index in Sources. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneLogEntry> Lines;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneLogsStats Stats;
};

/** A log line in a recording's JSON Lines file: {"event":"log","log":{...}}. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneLogEvent
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Event = TEXT("log");

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneLogEntry Log;
};

/** An effect a recording saw play. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneRecordedEffect
{
	GENERATED_BODY()

	/** The recording's id for this play of the effect: a pooled component played again gets a new one. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Id = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString AssetName;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Asset;

	/** The label of the actor it belonged to when it started; unset for one spawned at a location. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FString> Owner;

	/** Where it was when it started. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	/** The first recorded frame it was playing on: the counter PlayCheck capture manifests' engine_frame uses. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 StartFrame = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 StartWorldTimeMs = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 StartServerWorldTimeMs = 0;

	/** The first recorded frame it had stopped on; unset while it still played when the recording ended. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int64> EndFrame;
};

USTRUCT(BlueprintType)
struct FPlayCheckSceneRecordedEffectsStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 EffectsInRecording = 0;

	/** Effects that started in the frame range and match AssetPattern. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Matched = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Returned = 0;

	/** True when more matched than MaxEffects; the earliest are kept, and CountsByAsset still counts every match. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bTruncated = false;
};

/** The effects a recording saw start, oldest first. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneRecordedEffects
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneRecordingInfo Recording;

	/** How many of each asset started in the range: the number of explosions a shot played in this world, say. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TMap<FString, int32> CountsByAsset;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneRecordedEffect> Effects;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneRecordedEffectsStats Stats;
};

/** An effect in a recording's JSON Lines file: {"event":"effectStarted"|"effectEnded","frame":N,"effect":{...}}. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneEffectEvent
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Event;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int64 Frame = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneRecordedEffect Effect;
};

/** One parameter of a material parameter collection in one world. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneCollectionParameter
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	/** Scalar or Vector. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Type;

	/** The value this world renders with: a number, or (R=,G=,B=,A=). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Value;

	/** The collection asset's default. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Default;

	/** True when something in this world set it away from the default. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bChanged = false;
};

/** A material parameter collection's values in one world. Each world (host and every client) keeps its own. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneCollectionValues
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Collection;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneWorldInfo World;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTime Time;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneCollectionParameter> Parameters;
};

/** What CompareWorlds compares. Every field has a usable default. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneCompareQuery
{
	GENERATED_BODY()

	/** The worlds to compare, as World arguments take them (server, client, pie:N, a name). Empty for every play world: the PIE server and each client, or the -game world. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Worlds;

	/** Only actors of one of these classes or their subclasses. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<TSubclassOf<AActor>> Classes;

	/** Only actors carrying at least one of these tags. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FName> Tags;

	/** Only actors whose label or name matches: a case-insensitive substring, or a regular expression between slashes. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString NamePattern;

	/** Also compare lights, volumes and other non-gameplay actors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bIncludeEnvironment = false;

	/** Properties to compare on each actor, as for snapshots, material parameters included: Mesh.Materials[0].Paint Tint. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Properties;

	/** Also count the effects playing in each world, per asset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bIncludeEffects = true;

	/** Only effects whose asset name matches: a case-insensitive substring, or a regular expression between slashes. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString EffectPattern;

	/** Material parameter collections to compare, by asset path (/Game/UI/MPC_TeamColours). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FString> Collections;

	/** List only actors that differ (missing from a world, or a property differs); counts still cover every actor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bOnlyDifferences = false;

	/** Most actors to list, differing first; at most 1000. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 MaxActors = 100;
};

/** One actor as one world has it. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneCompareEntry
{
	GENERATED_BODY()

	/** The world, as its Spec. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString World;

	/** The actor's label in this world: names differ between worlds. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	/** The object name, when it differs from the label. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TEnumAsByte<ENetRole> Role = ROLE_None;

	/** The query's Properties this actor has in this world, path to value as text. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<TMap<FString, FString>> Properties;
};

/** One actor across worlds. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneCompareActor
{
	GENERATED_BODY()

	/**
	 * What ties its copies together: net:<network id> for a replicated actor, level:<path> for one placed in the level,
	 * local:<world>/<name> for one only its own world has (spawned locally and not replicated, so no other world can).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Key;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Class;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneKind Kind = EPlayCheckSceneKind::Actor;

	/** One entry per world that has it, in the order of the comparison's Worlds. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneCompareEntry> Entries;

	/** The worlds that don't have it, as Specs. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FString> MissingFrom;

	/** Properties whose value differs between the worlds that have it, or that only some of them have. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FString> DifferingProperties;

	/** Missing from a world, or a property differs. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bDiffers = false;
};

/** What one world has, counted. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneCompareWorldCounts
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString World;

	/** Matched actors in this world. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Actors = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TMap<FString, int32> ByClass;

	/** Set with IncludeEffects: playing effects per asset name. A dedicated server always has none. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<TMap<FString, int32>> EffectsByAsset;
};

/** One collection parameter across worlds. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneCompareCollectionParameter
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Collection;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Parameter;

	/** Scalar or Vector: a collection can have one of each with the same name. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Type;

	/** World Spec to value. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TMap<FString, FString> Values;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bDiffers = false;
};

USTRUCT(BlueprintType)
struct FPlayCheckSceneCompareStats
{
	GENERATED_BODY()

	/** Distinct actors over every world. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Actors = 0;

	/** Actors every compared world has, with the same values. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Same = 0;

	/** Actors missing from at least one world. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 MissingSomewhere = 0;

	/** Actors with a property that differs between the worlds that have them. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 ValuesDiffer = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Returned = 0;

	/** True when MaxActors cut the list. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bTruncated = false;

	/** Requested Properties that no actor in any world has. Set, perhaps empty, whenever Properties were asked for. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<TArray<FString>> PropertiesNotFound;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 TotalUs = 0;
};

/** The same actors, effects and collection values across several worlds (the host and each client), with what differs. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneComparison
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneWorldInfo> Worlds;

	/** When it was read: one frame, since every PIE world ticks in the same process. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTime Time;

	/** The query as applied. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneCompareQuery Query;

	/** Differing first (missing somewhere, then values), then by class and name. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneCompareActor> Actors;

	/** Per world, in the order of Worlds. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneCompareWorldCounts> Counts;

	/** Classes whose actor count differs between worlds. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FString> ClassCountsDiffer;

	/** Set with IncludeEffects: effect assets whose playing count differs between the worlds that render (dedicated servers are left out). */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<TArray<FString>> EffectCountsDiffer;

	/** Set with Collections: every parameter of every collection, per world. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<TArray<FPlayCheckSceneCompareCollectionParameter>> Collections;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneCompareStats Stats;
};
