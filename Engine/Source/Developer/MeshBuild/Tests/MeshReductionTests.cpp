// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "IMeshReduction.h"
#include "Modules/ModuleManager.h"

#include "TestHarness.h"

TEST_CASE("MeshBuild::MeshReduction::Only a program with the reduction module has a reduction", "[MeshBuild][MeshReduction]")
{
	// This program doesn't build MeshReductionInterface, as a cooker without it wouldn't. With editor code it can still have
	// the module: test programs share their modules, and one that builds meshes, such as RenderCooker's, adds this one.
	const bool bHasModule = FModuleManager::Get().ModuleExists(TEXT("MeshReductionInterface"));
#if !WITH_EDITOR
	REQUIRE_FALSE(bHasModule);
#endif // !WITH_EDITOR

	IMeshReduction* Reduction = UE::MeshBuild::FindStaticMeshReduction();
	// The module finds its reductions in other modules, so having it doesn't promise one
	CHECK((bHasModule || Reduction == nullptr));

	// A failed load doesn't leave a module behind, so a second lookup answers the same
	CHECK(FModuleManager::Get().IsModuleLoaded(TEXT("MeshReductionInterface")) == bHasModule);
	CHECK(UE::MeshBuild::FindStaticMeshReduction() == Reduction);
}

#endif // WITH_LOW_LEVEL_TESTS
