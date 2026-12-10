// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Internationalization/Regex.h"
#include "PlayCheckSceneTypes.h"
#include "Templates/ValueOrError.h"
#include "UObject/ObjectKey.h"

class AActor;
class APawn;
class APlayerController;
class UClass;
class UObject;
class UPrimitiveComponent;
class UWorld;

// What snapshots and recordings share: actor kinds, filters, bearings, subjects and world descriptions.
namespace UE::PlayCheckScene::Private
{
	/** The map's package path without the PIE instance prefix, so every process names the same map the same way. */
	FString PackageNameWithoutPIEPrefix(const UObject& Object);

	/** Blueprint classes read better without the generated class suffix: BP_Crate rather than BP_Crate_C. */
	FString ClassDisplayName(const UClass& Class);

	/** The object name when it differs from the label, which is what PlayCheck's camera and drive tools match; else empty. */
	FString ObjectIdIfDifferent(const AActor& Actor, const FString& Label);

	const UClass* FirstNativeClass(const UClass* Class);

	/** A world's description; Spec is the world spec ResolveWorld takes for it. */
	FPlayCheckSceneWorldInfo MakeWorldInfo(const UWorld& World);

	/**
	 * The name filter every PlayCheckScene query takes, matching ToolsetRegistry's NamePatternFilter: a pattern
	 * between slashes (/^Crate_/) is a regular expression; anything else is a case-insensitive substring.
	 */
	class FNamePattern
	{
	public:
		explicit FNamePattern(const FString& Pattern);

		bool IsEmpty() const { return Substring.IsEmpty() && !Regex.IsSet(); }
		bool Matches(const FString& Name) const;

	private:
		FString Substring;
		TOptional<FRegexPattern> Regex;
	};

	/** A query's or recording's filters, resolved once and then tested per actor. */
	class FActorFilter
	{
	public:
		FActorFilter(const TArray<TSubclassOf<AActor>>& InClasses, const TArray<FName>& InTags, const FString& NamePattern, bool bInIncludeEnvironment);

		/** Whether a spatial actor of Kind passes. Sets bOutSkippedAsEnvironment when only the environment rule rejected it. */
		bool Matches(const AActor& Actor, EPlayCheckSceneKind Kind, bool& bOutSkippedAsEnvironment) const;

	private:
		TArray<const UClass*> Classes;
		TArray<FName> Tags;
		FNamePattern Name;
		bool bIncludeEnvironment = false;
	};

	/**
	 * Reads requested game properties from actors as text, by name or path (Health, HealthComponent.Health, Ammo[0]).
	 * Every path is parsed once, then walked through object and struct properties and array elements, with each
	 * property looked up once per class (recording reads every tracked actor every frame). Values are written with the
	 * property's ExportTextItem (objects as their path, so they match the Actor references snapshots return), except
	 * text properties, which read as their display string.
	 */
	class FPropertyReader
	{
	public:
		explicit FPropertyReader(const TArray<FString>& InPaths);

		int32 Num() const { return Paths.Num(); }
		const TArray<FString>& GetPaths() const { return Paths; }

		/** The property's value on Actor, unset when the actor has no such property. */
		TOptional<FString> Read(const AActor& Actor, int32 Index);

		/** The paths no actor read so far has had, in request order. */
		TArray<FString> NotFound() const;

	private:
		// One step of a path: a property name, and an array element index when the step is Name[N].
		struct FSegment
		{
			FName Name;
			int32 ArrayIndex = INDEX_NONE;
		};

		const FProperty* FindProperty(const UStruct& Struct, FName Name);

		TArray<FString> Paths;
		// Each path's steps; empty for a path that does not parse, which never resolves.
		TArray<TArray<FSegment>> Segments;
		// Keyed by object key, not address, for every step of every path: a Blueprint recompiled during play frees its
		// old class, and a new class at the same address must not reuse the old one's property offsets.
		TMap<TPair<FObjectKey, FName>, const FProperty*> Properties;
		TBitArray<> Found;
	};

	/**
	 * Something a player could see or bump into. Editor-only sprites, arrows and camera meshes do not count, and
	 * neither does debug drawing (the gameplay debugger's replicator draws through one at the world origin).
	 */
	bool IsGameplayPrimitive(const UPrimitiveComponent& Primitive);

	/**
	 * The bounds of the actor's gameplay primitives (and its child actors'). AActor::GetActorBounds also counts
	 * editor-only components, which puts a camera actor's frustum mesh into its size and distance.
	 */
	FBox GameplayBounds(const AActor& Actor);

	bool IsPlayerPawn(const APawn& Pawn);

	EPlayCheckSceneKind ClassifyKind(const AActor& Actor);

	/** Lights, volumes, system and environment actors: left out unless asked for. */
	bool IsEnvironmentKind(EPlayCheckSceneKind Kind);

	/** An enum value's name, for count keys and recording files. */
	FString KindName(EPlayCheckSceneKind Kind);
	FString DirectionName(EPlayCheckSceneDirection Direction);

	/** Signed degrees from the subject's facing to Delta, positive clockwise seen from above (to the right). */
	double BearingDegrees(const FVector& Delta, double FacingYaw);

	EPlayCheckSceneDirection ToDirection(double Bearing);

	const TCHAR* DistanceBand(double Distance);

	/** Whole centimetres and degrees, so JSON never carries 17-digit doubles. Adding 0.0 turns a rounded -0 into 0. */
	inline int32 Whole(const double Value) { return FMath::RoundToInt32(Value); }
	inline double WholeDouble(const double Value) { return FMath::RoundToDouble(Value) + 0.0; }
	inline FVector Whole(const FVector& Value) { return FVector(WholeDouble(Value.X), WholeDouble(Value.Y), WholeDouble(Value.Z)); }
	inline FRotator Whole(const FRotator& Value) { return FRotator(WholeDouble(Value.Pitch), WholeDouble(Value.Yaw), WholeDouble(Value.Roll)); }

	FString NetGuidString(const UWorld& World, const AActor& Actor);

	struct FSubject
	{
		// False for "none": no distances, bearings or radius.
		bool bResolved = false;
		EPlayCheckSceneSubjectKind Kind = EPlayCheckSceneSubjectKind::None;
		const AActor* Actor = nullptr;
		const APlayerController* PlayerController = nullptr;
		FVector Location = FVector::ZeroVector;
		double FacingYaw = 0.0;
		// True when FacingYaw is a view rotation: the camera's, or a controller's with bBearingFromView.
		bool bFacingFromView = false;
		FString Note;
	};

	/**
	 * The player a "player" subject means: with OneBasedIndex 0, FindViewingPlayerController (never a remote client's
	 * controller), or on a dedicated server, which has none, the first player controller; with N, the Nth player
	 * controller in this world's iteration order.
	 */
	const APlayerController* FindPlayerController(UWorld& World, int32 OneBasedIndex);

	TValueOrError<const AActor*, FString> FindActorByName(UWorld& World, const FString& Name);

	TValueOrError<FSubject, FString> ResolveSubject(UWorld& World, const FString& Spec, bool bBearingFromView);
}
