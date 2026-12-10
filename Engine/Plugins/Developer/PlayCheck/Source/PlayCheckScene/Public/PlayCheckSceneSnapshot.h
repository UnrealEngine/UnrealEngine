// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckSceneTypes.h"
#include "Templates/ValueOrError.h"

class APlayerController;
class UWorld;

/**
 * Scene snapshots: the state of a world at one frame, filtered and described at a chosen level of detail, with
 * distances and bearings relative to a subject. Works on any world the engine has a context for (editor, PIE,
 * -game, dedicated server), so callers never need the capture module.
 */
namespace UE::PlayCheckScene
{
	/** Hard ceiling on MaxActors, whatever the caller asks for. */
	inline constexpr int32 MaxActorsCeiling = 1000;

	/**
	 * The live play world: the first PIE or -game world that has a local player, else the first such world at all
	 * (a dedicated-server PIE instance), or null when nothing is playing. Needs no editor subsystem, so it is the
	 * same call in PIE and in a -game process, and it never returns the editor world a -ExecCmds command is handed
	 * before play starts.
	 */
	PLAYCHECKSCENE_API UWorld* GetPlayWorld();

	/**
	 * The controller whose view the local player sees: the first IsLocalController one, else the first with no
	 * Player at all (an automation world's bare controller), never a remote client's. Null on a dedicated server or
	 * before any local player spawns.
	 */
	PLAYCHECKSCENE_API APlayerController* FindViewingPlayerController(const UWorld& World);

	/**
	 * Finds a world by spec: "" or "auto" (GetPlayWorld, else the editor world), "editor", "server" (the PIE or game
	 * world acting as server), "client" (the first client by PIE instance), "pie:N" (PIE instance N), or a world's name.
	 */
	PLAYCHECKSCENE_API TValueOrError<UWorld*, FString> ResolveWorld(const FString& WorldSpec);

	/** Every world the engine has a context for. */
	PLAYCHECKSCENE_API TArray<FPlayCheckSceneWorldInfo> DescribeWorlds();

	/** Builds a snapshot of World. Fails with a message when the query is invalid or its subject does not resolve. */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneSnapshot, FString> TakeSnapshot(UWorld& World, const FPlayCheckSceneQuery& Query);

	/** A file name for a snapshot of World taken now: map, net mode, PIE instance and frame number. */
	PLAYCHECKSCENE_API FString SnapshotFileBaseName(const UWorld& World);

	/**
	 * Writes text to BaseName.json under <Project>/Saved/PlayCheck/Scene/ and returns the full path, or an error. When
	 * that file exists, as for two commands in one frame, the new one is BaseName_2.json (_3, ...) rather than replacing it.
	 */
	PLAYCHECKSCENE_API TValueOrError<FString, FString> WriteSceneFile(const FString& BaseName, const FString& Text);

	/** Condensed JSON of a reflected struct value, as the console commands and JSON Lines files write it. */
	PLAYCHECKSCENE_API FString StructToJson(const UScriptStruct& Struct, const void* Value);

	template <typename StructType>
	FString ToJson(const StructType& Value)
	{
		return StructToJson(*StructType::StaticStruct(), &Value);
	}
}
