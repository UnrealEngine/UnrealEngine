// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckSceneTraceTypes.h"
#include "Templates/ValueOrError.h"

class UWorld;

/**
 * Trace queries against a world's physics scene: what a line hits, what a point can see, what is under an actor and
 * what is inside a shape. They change nothing, so they can run on any frame, including while a scene recording or a
 * PlayCheck capture is going. Each fails with a message when its query is invalid or a subject does not resolve.
 */
namespace UE::PlayCheckScene
{
	/** Hard ceiling on the number of hits, targets or actors any trace query lists. */
	inline constexpr int32 MaxTraceResultsCeiling = 200;

	/** Traces a line or sphere and lists what it hits, nearest first. */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneTrace, FString> TraceScene(UWorld& World, const FPlayCheckSceneTraceQuery& Query);

	/** Tests line of sight from a point to every actor that passes the query's filters, from rays to several points of each. */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneSight, FString> CheckLineOfSight(UWorld& World, const FPlayCheckSceneSightQuery& Query);

	/** Probes the ground under a subject, or under every actor that passes the query's filters. */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneGround, FString> ProbeGround(UWorld& World, const FPlayCheckSceneGroundQuery& Query);

	/** Lists the actors inside a sphere, box or capsule, with line of sight from its centre when asked. */
	PLAYCHECKSCENE_API TValueOrError<FPlayCheckSceneOverlap, FString> OverlapScene(UWorld& World, const FPlayCheckSceneOverlapQuery& Query);
}
