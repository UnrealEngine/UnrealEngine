// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if !UE_BUILD_SHIPPING

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"

#define UE_API MOVER_API

class AActor;
class FOutputDevice;
class UMoverSimulation;
class UObject;
class URollbackBlackboard;
class UWorld;

namespace UE::Mover::RollbackBlackboardDebug
{
	/** Snapshot metadata describing a discovered live URollbackBlackboard and its owning actor/object. */
	struct FBlackboardInstanceInfo
	{
		const URollbackBlackboard* Blackboard = nullptr;
		const AActor* OwnerActor = nullptr;
		const UObject* OwnerObject = nullptr;
		const UMoverSimulation* OwnerSimulation = nullptr;

		/** Primary target identifier: owning actor name, non-actor host object name, or blackboard name. */
		FString TargetName;

		/** Editor actor label when available and distinct from TargetName. */
		FString TargetLabel;

		FString BlackboardName;
		FString SimulationClassName;
		FString FullPath;
		int32 EntryCount = 0;
	};

	enum class ETargetSelector : uint8
	{
		/** Gameplay Debugger DebugActor if active and owning a blackboard, else the first local player pawn. */
		Default,
		LocalPlayer,
		GameplayDebugger,
		All,
		NameOrPath
	};

	struct FDumpRequest
	{
		ETargetSelector TargetSelector = ETargetSelector::Default;
		FString TargetFilter;
		FName EntryName = NAME_None;
		bool bIncludeAllSlots = false;
		bool bManifestOnly = false;
	};

	enum class ETargetMatchResult : uint8
	{
		Matched,
		NotFound,
		Ambiguous
	};

	/**
	 * Discovers live, non-template URollbackBlackboard instances via TObjectIterator.
	 * When World is non-null, results are scoped strictly to that world (isolating PIE client/server worlds).
	 * When World is null, all live non-template instances are returned.
	 */
	UE_API void GatherBlackboards(const UWorld* World, TArray<FBlackboardInstanceInfo>& OutInstances, FStringView OptionalFilter = FStringView());

	/** Parses arguments for Mover.RollbackBlackboard.Dump into a structured request. */
	UE_API bool ParseDumpArgs(const TArray<FString>& Args, FDumpRequest& OutRequest, FString& OutError);

	/**
	 * Matches candidates against a target query, preferring exact case-insensitive matches on TargetName,
	 * TargetLabel, BlackboardName, or FullPath before falling back to case-insensitive substring matches.
	 * Multiple blackboards belonging to the same owning actor/host count as a single resolved target.
	 */
	UE_API ETargetMatchResult MatchBlackboardsByName(TConstArrayView<FBlackboardInstanceInfo> Candidates, FStringView Query, TArray<FBlackboardInstanceInfo>& OutMatches);

	UE_API FString FormatInstanceSummary(const FBlackboardInstanceInfo& Info);
	UE_API FString FormatInstanceList(TConstArrayView<FBlackboardInstanceInfo> Instances, FStringView OptionalFilter = FStringView());
	UE_API FString FormatBlackboardDump(const FBlackboardInstanceInfo& Info, FName EntryName, bool bIncludeAllSlots, bool bManifestOnly);

	UE_API void ExecuteListCommand(const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice);
	UE_API void ExecuteDumpCommand(const TArray<FString>& Args, UWorld* World, FOutputDevice& OutputDevice);
}

#undef UE_API

#endif // !UE_BUILD_SHIPPING
