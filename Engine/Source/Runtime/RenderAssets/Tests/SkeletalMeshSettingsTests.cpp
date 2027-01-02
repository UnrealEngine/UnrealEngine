// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The project settings skinned meshes read below Engine: the minimum LOD and the duplicated vertices.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "Engine/SkeletalMeshMinLODSettings.h"
#include "Engine/StaticMeshMinLODSettings.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "Rendering/SkinDuplicatedVerticesSettings.h"
#include "TestHarness.h"

namespace UE::RenderAssets::Tests
{

TEST_CASE("RenderAssets::SkeletalMeshSettings::Skeletal and static meshes choose their minimum LOD mode separately", "[RenderAssets][SkeletalMeshSettings]")
{
	using UE::SkeletalMesh::FSkeletalMeshMinLODSettings;
	using UE::StaticMesh::FStaticMeshMinLODSettings;

	bool bSkeletal = true;
	const bool bStatic = false;
	FSkeletalMeshMinLODSettings::SetPerQualityLevelSetting(&bSkeletal);
	FStaticMeshMinLODSettings::SetPerQualityLevelSetting(&bStatic);
	ON_SCOPE_EXIT
	{
		FSkeletalMeshMinLODSettings::ClearPerQualityLevelSetting(&bSkeletal);
		FStaticMeshMinLODSettings::ClearPerQualityLevelSetting(&bStatic);
	};

	// Catches: both mesh types reading one setting
	CHECK(FSkeletalMeshMinLODSettings::UsePerQualityLevel());
	CHECK_FALSE(FStaticMeshMinLODSettings::UsePerQualityLevel());

	// Catches: a copy of the value, which misses a hotfix
	bSkeletal = false;
	CHECK_FALSE(FSkeletalMeshMinLODSettings::UsePerQualityLevel());
	bSkeletal = true;

	// Catches: a clear that ignores which property it is given, and one that does nothing
	FSkeletalMeshMinLODSettings::ClearPerQualityLevelSetting(&bStatic);
	CHECK(FSkeletalMeshMinLODSettings::UsePerQualityLevel());
	FSkeletalMeshMinLODSettings::ClearPerQualityLevelSetting(&bSkeletal);
	CHECK_FALSE(FSkeletalMeshMinLODSettings::UsePerQualityLevel());
}

TEST_CASE("RenderAssets::SkeletalMeshSettings::MinLodQualityLevel", "[RenderAssets][SkeletalMeshSettings]")
{
	using UE::SkeletalMesh::FSkeletalMeshMinLODSettings;

	IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(FSkeletalMeshMinLODSettings::MinLodQualityLevelCVarName);
	REQUIRE(Variable != nullptr);
	// Catches: the variable losing its scalability flag, so the ViewDistanceQuality section stops setting it
	CHECK(Variable->TestFlags(ECVF_Scalability));
	// Catches: another default, which picks a quality level in a process that has none
	CHECK(Variable->GetDefaultValue() == TEXT("-1"));

	// Catches: GetMinLodQualityLevel reading a different value than the console variable
	const int32 Before = FSkeletalMeshMinLODSettings::GetMinLodQualityLevel();
	Variable->Set(2, ECVF_SetByConsole);
	CHECK(FSkeletalMeshMinLODSettings::GetMinLodQualityLevel() == 2);
	Variable->Unset(ECVF_SetByConsole);
	CHECK(FSkeletalMeshMinLODSettings::GetMinLodQualityLevel() == Before);
}

TEST_CASE("RenderAssets::SkeletalMeshSettings::StoreDuplicatedVertices", "[RenderAssets][SkeletalMeshSettings]")
{
	IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SkinCache.StoreDuplicatedVerticesForRecomputeTangents"));
	REQUIRE(Variable != nullptr);
	// Catches: another default, which changes every skeletal mesh key
	CHECK(Variable->GetDefaultValue() == TEXT("0"));
	CHECK(Variable->TestFlags(ECVF_ReadOnly));

	for (const int32 Value : { 1, 0 })
	{
		Variable->Set(Value, ECVF_SetByConsole);
		CHECK(FSkinDuplicatedVerticesSettings::StoreForAllSections() == (Value == 1));
	}
	Variable->Unset(ECVF_SetByConsole);
}

} // namespace UE::RenderAssets::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
