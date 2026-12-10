// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AITestsCommon.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "NavDrivablePathArcNavMeshPath.h"
#include "NavDrivablePathTestingActor.h"
#include "NavDrivablePathTestLoadedRecastWorld.h"
#include "NavDrivablePathTestRecastPath.h"
#include "NavDrivablePathTestSettings.h"
#include "NavDrivablePathTypes.h"
#include "NavMesh/RecastNavMesh.h"
#include "UObject/SoftObjectPath.h"

namespace UE::NavDrivablePath::Test
{
	/**
	 * Every testing-actor pair on a map of UNavDrivablePathTestSettings::ScenarioMaps searches and plans as it does in the
	 * editor; its PlanStats.Stage must equal its ExpectedPlanStage and a planned path must pass AreArcPathInvariantsMet. One entry per map.
	 */
	IMPLEMENT_COMPLEX_AUTOMATION_TEST(FNavDrivablePathScenarioTest
		, "System.AI.NavDrivablePath.Scenario"
		, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	void FNavDrivablePathScenarioTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
	{
		const TArray<FSoftObjectPath>& Maps = GetDefault<UNavDrivablePathTestSettings>()->ScenarioMaps;
		for (int32 Index = 0; Index < Maps.Num(); ++Index)
		{
			OutBeautifiedNames.Add(GetMapEntryName(Maps, Index));
			OutTestCommands.Add(Maps[Index].ToString());
		}
	}

	bool FNavDrivablePathScenarioTest::RunTest(const FString& Parameters)
	{
		FLoadedRecastWorld Loaded;
		if (!Loaded.Load(*this, FSoftObjectPath(Parameters)))
		{
			return false;
		}

		TArray<ANavDrivablePathTestingActor*> SearchStarts;
		Loaded.CollectPairedSearchStarts(*this, SearchStarts);
		for (ANavDrivablePathTestingActor* const Start : SearchStarts)
		{
			// UpdatePathfinding runs on the first editor tick after a load; the test runs before that tick.
			Start->UpdatePathfinding();
			const FString Label = Start->GetActorNameOrLabel();
			const FNavDrivablePathPlanStats& Stats = Start->PlanStats;
			AITEST_INFO_EX(*this, FString::Printf(TEXT("%s: stage %s, %d solves (%d in failed attempts), %d retries, %d corner rejections, %.2f ms, ")
				TEXT("path length %.0f"), *Label, *LexToString(Stats.Stage), Stats.NumPlanSolves(), Stats.NumFailedAttemptSolves
				, Stats.NumRetries, Stats.NumCornerRejections, Stats.PlanTimeMicroseconds / MicrosecondsPerMillisecond, Stats.PathLength));
			// The testing actor's query allows partial paths, so a goal the search cannot reach still sets bPathExist.
			if (!Start->bPathExist || Start->bPathIsPartial)
			{
				AddError(FString::Printf(TEXT("%s: the engine found no full path between the pair"), *Label));
				continue;
			}

			// A start on top of its goal gets a one-point path from the search, on or off the navmesh, which the actor does not plan.
			if (!Start->LastPath.IsValid() || !Start->LastPath->IsValid())
			{
				AddError(FString::Printf(TEXT("%s: the engine path has fewer than two points"), *Label));
				continue;
			}

			// A plan rejected on the navmesh after its attempt keeps the attempt's stage and has no arc path.
			if (Start->ExpectedPlanStage == ENavDrivablePathPlanStage::None)
			{
				if (Start->bHasArcPath)
				{
					AddError(FString::Printf(TEXT("%s: has an arc path at stage %s but none was expected"), *Label, *LexToString(Stats.Stage)));
				}

				continue;
			}

			const FArcNavMeshPath* const Path = Start->LastPath->CastPath<FArcNavMeshPath>();
			if (Path == nullptr || !Start->bHasArcPath)
			{
				AddError(FString::Printf(TEXT("%s: expected an arc path at stage %s but has none, stage %s"), *Label
					, *LexToString(Start->ExpectedPlanStage), *LexToString(Stats.Stage)));
				continue;
			}

			if (Stats.Stage != Start->ExpectedPlanStage)
			{
				AddError(FString::Printf(TEXT("%s: planned at stage %s, expected %s"), *Label, *LexToString(Stats.Stage)
					, *LexToString(Start->ExpectedPlanStage)));
				continue;
			}

			// The actor searches on the navmesh of its agent properties, which need not be the map's default one.
			const ARecastNavMesh* const PathNavMesh = Cast<ARecastNavMesh>(Path->GetNavigationDataUsed());
			if (PathNavMesh == nullptr)
			{
				AddError(FString::Printf(TEXT("%s: the path was not found on a Recast navmesh"), *Label));
				continue;
			}

			AreArcPathInvariantsMet(*this, Label, PathNavMesh, *Path);
		}

		return !HasAnyErrors();
	}
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
