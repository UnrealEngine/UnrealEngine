// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "PlayCheckSceneTypes.h"

#include "PlayCheckSceneTraceTypes.generated.h"

// Trace queries: what a line hits, what a point can see, what is under an actor and what is inside a shape. Each takes
// the same subject specs as snapshots (player, player:N, camera, point:X,Y,Z[,Yaw], or an actor's label or name) and
// works on any world with a physics scene: editor, PIE server and clients, -game and dedicated servers. As in
// snapshots, positions and distances are whole centimetres and angles whole degrees; directions and normals are unit
// vectors to two decimals.

/** The shape OverlapScene tests. */
UENUM(BlueprintType)
enum class EPlayCheckSceneOverlapShape : uint8
{
	/** Radius around the centre. */
	Sphere,
	/** Extent (half size) on each world axis around the centre, not rotated. */
	Box,
	/** Upright: Radius, and HalfHeight from the centre to each end. */
	Capsule,
};

/** Where a trace starts or ends, as resolved from its spec. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneTracePoint
{
	GENERATED_BODY()

	/** The spec as given. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Spec;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneSubjectKind Kind = EPlayCheckSceneSubjectKind::None;

	/** The actor the point belongs to, when there is one. It is left out of the traces that start from it. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TObjectPtr<AActor> Actor;

	/** The actor's label (its name in cooked builds). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	/** The actor's object name, when it differs from Name: what PlayCheck's camera and drive tools match. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	/** Which point of the subject was used: a pawn's eye point, a player's view point, an actor's bounds centre. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Note;
};

/** One thing a trace hit. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneHit
{
	GENERATED_BODY()

	/** The actor hit: pass it to tools that take an actor reference. Null for geometry with no actor (BSP, landscape proxies count as actors). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TObjectPtr<AActor> Actor;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Id;

	/** The class, without a Blueprint's _C suffix. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Class;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneKind Kind = EPlayCheckSceneKind::Actor;

	/** The component hit, by name. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Component;

	/** Where the line (or the sweep's sphere) touched the surface. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	/** The surface's normal at the hit. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Normal = FVector::ZeroVector;

	/** From the trace's start (for a ground probe, from where its line or the swept body started). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Distance = 0;

	/** The surface's angle from level ground: 0 for a floor, 90 for a wall, 180 for a ceiling. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SlopeDegrees = 0;

	/**
	 * True when the component blocks the trace's channel: a wall the line cannot pass. False for something it only passes
	 * through. With AllHits, exact up to the first blocking hit, shape by shape; past it, the component's own response.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bBlocking = false;

	/** True when the trace started inside this component. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bStartedInside = false;

	/** The surface's physical material, when it has one other than the default. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString PhysicalMaterial;
};

/** What TraceScene traces. Every field has a usable default. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneTraceQuery
{
	GENERATED_BODY()

	/**
	 * Where the trace starts: player (the viewing player's pawn, from its eyes), player:N, camera (the player's view
	 * point), point:X,Y,Z[,Yaw], or an actor's label or name (from a pawn's eyes, else its bounds centre).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString From = TEXT("player");

	/** Where it ends: point:X,Y,Z, or an actor's label or name (its bounds centre). Empty to trace Distance along Direction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString To;

	/**
	 * The direction to trace when To is empty, in world space; need not be unit length. Zero for where From faces: a
	 * player's aim (control rotation), the camera's view, a point's yaw, or an actor's forward vector.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FVector Direction = FVector::ZeroVector;

	/** How far to trace along Direction, in centimetres, when To is empty. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double Distance = 10000.0;

	/** 0 for a line; above 0, sweep a sphere of this radius (what a thrown ball or a body would touch). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double Radius = 0.0;

	/** The collision channel: Visibility (what blocks sight), Camera, WorldStatic, WorldDynamic, Pawn, PhysicsBody, or a project channel. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TEnumAsByte<ECollisionChannel> Channel = ECC_Visibility;

	/**
	 * List everything along the whole path, through walls, each marked with whether it blocks Channel. Off: stop at the
	 * first thing that blocks Channel, listing what the line passed through on the way.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bAllHits = false;

	/** Trace against meshes' render triangles instead of their simple collision shapes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bTraceComplex = false;

	/** Most hits to list, nearest first; 1..100. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 MaxHits = 20;
};

/** What a TraceScene line or sweep hit. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneTrace
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SchemaVersion = 1;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneWorldInfo World;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTime Time;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTraceQuery Query;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTracePoint From;

	/** Where the trace ended: To's point or actor, or Distance along Direction. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTracePoint To;

	/** The unit direction traced. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Direction = FVector::ZeroVector;

	/** From start to end. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Length = 0;

	/** True when something blocking Channel is in the way between From and the end. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bBlocked = false;

	/**
	 * Set when To names an actor: true when nothing blocks the way to it, or the first thing that blocks is that actor
	 * (or one attached to it). False when something else is in the way: the first blocking hit says what.
	 */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<bool> bReachedTarget;

	/** Nearest first. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneHit> Hits;

	/** True when MaxHits cut the list. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bTruncated = false;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 TraceUs = 0;
};

/** Whether a point can see an actor, from rays to several points of its bounds. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneSightCheck
{
	GENERATED_BODY()

	/** True when at least one ray reaches the actor. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bVisible = false;

	/** True when the ray to the bounds centre reaches it. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bCenterVisible = false;

	/** The share of rays that reach it, 0 to 1: 1 is in the open, 0 fully behind cover, in between partly covered. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	double VisibleFraction = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 RaysVisible = 0;

	/** The bounds centre, the top and bottom, and the left and right edges as seen from the origin. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 RaysTested = 0;

	/** What blocks the view: the centre ray's blocker, else the first blocked ray's. Null when nothing does. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TObjectPtr<AActor> BlockedBy;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FString> BlockedByName;

	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FString> BlockedById;

	/** How far from the origin the blocker was hit. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> BlockedAtDistance;
};

/** Whose line of sight CheckLineOfSight tests, and to what. Every field has a usable default. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneSightQuery
{
	GENERATED_BODY()

	/** Where sight is measured from, as TraceScene's From: player (its eyes), camera, point:X,Y,Z, or an actor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString From = TEXT("player");

	/** Only targets of one of these classes or their subclasses. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<TSubclassOf<AActor>> Classes;

	/** Only targets carrying at least one of these tags. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FName> Tags;

	/** Only targets whose label or name matches: a case-insensitive substring, or /regex/. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString NamePattern;

	/** Also test lights, volumes and other non-gameplay actors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bIncludeEnvironment = false;

	/** Only targets whose bounds come within this many centimetres of From; 0 for no limit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double Radius = 0.0;

	/** Most targets to test, nearest first; 1..200. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 MaxTargets = 50;

	/** The channel that blocks sight: Visibility by default. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TEnumAsByte<ECollisionChannel> Channel = ECC_Visibility;

	/**
	 * Other actors that pass the filters do not block sight, only the rest of the scene does: walls and props are cover,
	 * the other targets are not. Off by default, which is the physical answer (a dummy standing in front of another hides it).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bIgnoreOtherTargets = false;

	/** Trace against meshes' render triangles instead of their simple collision shapes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bTraceComplex = false;
};

/** One actor CheckLineOfSight tested. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneSightTarget
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TObjectPtr<AActor> Actor;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Class;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneKind Kind = EPlayCheckSceneKind::Actor;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	/** From the origin to the actor's bounds centre. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Distance = 0;

	/** Degrees from the origin's facing, positive to the right. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Bearing = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneDirection Direction = EPlayCheckSceneDirection::Ahead;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneSightCheck Sight;
};

USTRUCT(BlueprintType)
struct FPlayCheckSceneTraceStats
{
	GENERATED_BODY()

	/** Actors that passed the filters. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Matched = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Returned = 0;

	/** True when the Max limit cut the list. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bTruncated = false;

	/** Physics queries made. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Queries = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 TraceUs = 0;
};

/** What a point can see. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneSight
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SchemaVersion = 1;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneWorldInfo World;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTime Time;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneSightQuery Query;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTracePoint From;

	/** Nearest first. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneSightTarget> Targets;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTraceStats Stats;
};

/** What ProbeGround looks under. Every field has a usable default. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneGroundQuery
{
	GENERATED_BODY()

	/** What to probe when no filter is set: player, player:N, point:X,Y,Z, or an actor's label or name. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Subject = TEXT("player");

	/** Probe every actor of these classes or their subclasses instead of Subject. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<TSubclassOf<AActor>> Classes;

	/** Probe every actor carrying one of these tags instead of Subject. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FName> Tags;

	/** Probe every actor whose label or name matches (a case-insensitive substring, or /regex/) instead of Subject. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString NamePattern;

	/** How far below an actor to look for ground, in centimetres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double MaxDepth = 10000.0;

	/** An actor whose bottom is at most this many centimetres above the ground counts as grounded. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double GroundedTolerance = 5.0;

	/** The channel the ground blocks: Visibility by default; Pawn for what a character stands on. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TEnumAsByte<ECollisionChannel> Channel = ECC_Visibility;

	/** Most actors to probe when a filter is set, nearest the viewing player first; 1..200. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 MaxActors = 50;
};

/** What is under one actor or point. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneGroundEntry
{
	GENERATED_BODY()

	/** The actor probed; null for a point. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TObjectPtr<AActor> Actor;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	/**
	 * The Z the height is measured from: a character's capsule bottom; for an actor whose root has collision, the lowest
	 * point of that collision above where it would land; else the bottom of the actor's bounds; else the point.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 BottomZ = 0;

	/** False when nothing blocking the channel is within MaxDepth below: over a pit, or off the map. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bHasGround = false;

	/**
	 * BottomZ minus the ground's Z: 0 standing on it, positive in the air, negative sunk into it. For an actor whose root
	 * has collision (a physics prop, or a character's capsule), its own shape is swept down as it is turned now, so a
	 * rolled sphere, a crate on its edge and a character on a ledge are exact; walls it only touches are not ground.
	 * The sweep uses the body's own collision responses, so ground it ignores, and would fall through, is not found.
	 * Only simple, convex collision is swept: a body with complex collision used as simple uses the line below.
	 * Sunk in, the depth is straight down: exact on a flat surface, sloped or not; on a curved one, at the contact.
	 * Other actors use a line down from their bounds centre, which can miss support under only an edge. Under a
	 * camera, the pawn it views is not ground.
	 */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> HeightAboveGround;

	/** True when HeightAboveGround is within GroundedTolerance either way. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bGrounded = false;

	/** The ground's angle from level: 0 is flat. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<int32> SlopeDegrees;

	/**
	 * Whether the ground is walkable: for a character, its movement component's own IsWalkable (asked about the surface
	 * even when the character is sunk into it, with its own gravity); else the unrounded slope against WalkableFloorAngle.
	 */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<bool> bWalkable;

	/** A character's own walkable floor angle, else the engine default, as the ground's walkable slope override changes it. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 WalkableFloorAngle = 0;

	/** What the ground is: its actor, component, the hit point and normal, and physical material. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FPlayCheckSceneHit> Ground;

	/** For a character, its movement mode without MOVE_, to compare with what the probe found. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FString> MovementMode;

	/** For a character, whether its movement component thinks it is on the ground. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<bool> bMovementOnGround;
};

/** What is under the probed actors. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneGround
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SchemaVersion = 1;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneWorldInfo World;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTime Time;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneGroundQuery Query;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneGroundEntry> Entries;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTraceStats Stats;
};

/** What OverlapScene tests. Every field has a usable default. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneOverlapQuery
{
	GENERATED_BODY()

	/** The shape's centre: player (the pawn's location), camera, point:X,Y,Z[,Yaw], or an actor's label or name (its location). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString Center = TEXT("player");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	EPlayCheckSceneOverlapShape Shape = EPlayCheckSceneOverlapShape::Sphere;

	/** The sphere's or capsule's radius, in centimetres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double Radius = 500.0;

	/** The box's half size on each world axis. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FVector Extent = FVector(100.0, 100.0, 100.0);

	/**
	 * The capsule's half height, centre to each end, including its round caps; at least Radius. 0, the default, is
	 * Radius itself, so Shape=Capsule with only a Radius is valid.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double HalfHeight = 0.0;

	/** Only actors of one of these classes or their subclasses. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<TSubclassOf<AActor>> Classes;

	/** Only actors carrying at least one of these tags. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TArray<FName> Tags;

	/** Only actors whose label or name matches: a case-insensitive substring, or /regex/. Empty for any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FString NamePattern;

	/** Also list lights, volumes and other non-gameplay actors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bIncludeEnvironment = false;

	/** Also list the actor the centre belongs to (a grenade at its own blast centre is left out by default). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bIncludeCenterActor = false;

	/** Also test line of sight from the centre to each listed actor, as CheckLineOfSight does: who a blast or a sound reaches unblocked. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bCheckLineOfSight = false;

	/** The channel that blocks line of sight. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	TEnumAsByte<ECollisionChannel> SightChannel = ECC_Visibility;

	/**
	 * Other actors that are listed do not block sight, only the rest of the scene does: walls and props are cover,
	 * the other listed actors are not. Off by default, which is the physical answer (a dummy standing in front of another hides it).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bIgnoreOtherTargets = false;

	/** Most actors to list, nearest first; 1..200. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 MaxActors = 50;
};

/** One actor inside the shape. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneOverlapEntry
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TObjectPtr<AActor> Actor;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString Class;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneKind Kind = EPlayCheckSceneKind::Actor;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FVector Location = FVector::ZeroVector;

	/** From the centre to the actor's pivot. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Distance = 0;

	/** From the centre to the nearest point of the actor's bounds: what a radius check against its surface sees. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 BoundsDistance = 0;

	/** The actor's Z minus the centre's; positive is above. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 HeightDelta = 0;

	/** Degrees from the centre's facing, positive to the right (0 when the centre has no facing). */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 Bearing = 0;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	EPlayCheckSceneDirection Direction = EPlayCheckSceneDirection::Ahead;

	/** The actor's components inside the shape, by name. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FString> Components;

	/** Set with bCheckLineOfSight: whether the centre sees this actor. */
	UPROPERTY(VisibleAnywhere, Category = "PlayCheck")
	TOptional<FPlayCheckSceneSightCheck> Sight;
};

/** The actors inside a shape. */
USTRUCT(BlueprintType)
struct FPlayCheckSceneOverlap
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	int32 SchemaVersion = 1;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneWorldInfo World;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTime Time;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneOverlapQuery Query;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTracePoint Center;

	/** Nearest bounds first. */
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	TArray<FPlayCheckSceneOverlapEntry> Actors;

	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FPlayCheckSceneTraceStats Stats;
};
