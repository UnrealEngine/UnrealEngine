// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A copy of NavigationTestSuite's FNavMeshTestEnvironment (NavMeshTestWorld.h), kept here so that module stays untouched.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"

// its own namespace: a monolithic editor links NavigationTestSuite too, which defines the same struct under UE::Navigation::NavMeshTestUtils
namespace UE::NavigationEditor::TestUtils
{

// Creates a blank editor world with floor geometry, obstacles, and a built navmesh.
// Config changes are reverted when the struct goes out of scope.
struct FNavMeshTestEnvironment
{
	UWorld* World = nullptr;
	UNavigationSystemV1* NavSys = nullptr;
	ARecastNavMesh* NavMesh = nullptr;
	FVector NavMeshOrigin = FVector::ZeroVector;
	FVector FloorHalfExtent = FVector(2000.f, 2000.f, 10.f);
	/** Set when Setup returned false because the project's navigation system class is not UNavigationSystemV1; the test passes vacuously. */
	bool bSkipped = false;

	struct FSavedConfigEntry
	{
		FString Section;
		FString Key;
		FString OldValue;
		bool bExisted;
	};
	TArray<FSavedConfigEntry> SavedConfigValues;

	~FNavMeshTestEnvironment();

	void SaveAndSetConfig(const FString& Section, const FString& Key, const FString& NewValue);
	bool SpawnTestGeometry(FAutomationTestBase& Test);
	bool Setup(FAutomationTestBase& Test);
	bool IsPointOnNavMesh(const FVector& Point) const;
};

} // namespace UE::NavigationEditor::TestUtils

namespace UE::Navigation::NavMeshTestUtils
{
using UE::NavigationEditor::TestUtils::FNavMeshTestEnvironment;
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR
