// Copyright Epic Games, Inc. All Rights Reserved.

#include "NavMeshTestWorld.h"
#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshPathfinding_SamePoint,
	"System.Navigation.NavMesh.Pathfinding.SamePoint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshPathfinding_SamePoint::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	FPathFindingQuery Query(nullptr, *Environment.NavMesh, Environment.NavMeshOrigin, Environment.NavMeshOrigin);
	FPathFindingResult Result = Environment.NavSys->FindPathSync(Query);

	TestTrue(TEXT("Path from point to itself should succeed"), Result.IsSuccessful());

	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshPathfinding_Unreachable,
	"System.Navigation.NavMesh.Pathfinding.Unreachable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshPathfinding_Unreachable::RunTest(const FString& Parameters)
{
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	const FVector FarPoint(1e7f, 1e7f, 1e7f);
	FPathFindingQuery Query(nullptr, *Environment.NavMesh, Environment.NavMeshOrigin, FarPoint);
	Query.SetRequireNavigableEndLocation(false);
	FPathFindingResult Result = Environment.NavSys->FindPathSync(Query);

	TestTrue(TEXT("Path query should return a result"), Result.Path.IsValid());
	if (Result.Path.IsValid())
	{
		TestTrue(TEXT("Path to unreachable point should be partial"), Result.Path->IsPartial());
	}

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
