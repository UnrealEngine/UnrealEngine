// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common/ChaosDeformableTestHarness.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationConfig.h"
#include "GeometryCollection/ManagedArrayCollection.h"

namespace ChaosDeformableTests::Private
{
	const FName ConfigTestKey("ConfigTestValue");

	TSharedPtr<FManagedArrayCollection> MakePropertyCollection(float Value)
	{
		TSharedPtr<FManagedArrayCollection> Collection = MakeShared<FManagedArrayCollection>();
		Chaos::Softs::FCollectionPropertyMutableFacade Properties(Collection);
		Properties.DefineSchema();
		Properties.AddValue(ConfigTestKey, Value);
		return Collection;
	}

	float GetConfigValue(const Chaos::FDeformableSimulationConfig& Config, int32 LODIndex)
	{
		return Config.GetProperties(LODIndex).GetValue<float>(ConfigTestKey, -1.f);
	}
}

// Test: FDeformableSimulationConfig LOD bookkeeping and dirty-driven copies
// Setup: Hand-built property collections holding one float key per LOD
// Verify: At least one LOD always exists; per-LOD init, LOD count changes and dirty filtering behave as documented
TEST_CASE("DeformableSimulationConfig", "[ChaosDeformable][Config][unit]")
{
	using namespace ChaosDeformableTests::Private;
	using Chaos::FDeformableSimulationConfig;

	SECTION("EmptyInputHasOneLOD")
	{
		const FDeformableSimulationConfig Config(TArray<TSharedPtr<const FManagedArrayCollection>>{});
		CHECK(Config.GetNumLODs() == 1);
		CHECK(Config.IsValidLOD(0));
		CHECK(Config.GetProperties(0).IsValid());
		CHECK(Config.GetPropertyCollection(0).IsValid());
	}

	SECTION("CopiesEveryLOD")
	{
		const FDeformableSimulationConfig Config({ MakePropertyCollection(1.f), MakePropertyCollection(2.f), MakePropertyCollection(3.f) });
		REQUIRE(Config.GetNumLODs() == 3);
		CHECK(GetConfigValue(Config, 0) == 1.f);
		CHECK(GetConfigValue(Config, 1) == 2.f);
		CHECK(GetConfigValue(Config, 2) == 3.f);
	}

	SECTION("NullSourceGetsEmptySchema")
	{
		const FDeformableSimulationConfig Config({ MakePropertyCollection(1.f), nullptr });
		REQUIRE(Config.GetNumLODs() == 2);
		CHECK(Config.GetProperties(1).IsValid());
		CHECK(Config.GetProperties(1).Num() == 0);
	}

	SECTION("CopyIsIndependentOfSource")
	{
		TSharedPtr<FManagedArrayCollection> Source = MakePropertyCollection(1.f);
		const FDeformableSimulationConfig Config({ Source });
		Chaos::Softs::FCollectionPropertyMutableFacade(Source).SetValue(ConfigTestKey, 5.f);
		CHECK(GetConfigValue(Config, 0) == 1.f);
	}

	SECTION("InitializeSingleLOD")
	{
		FDeformableSimulationConfig Config({ MakePropertyCollection(1.f), MakePropertyCollection(2.f) });
		Config.Initialize({ MakePropertyCollection(10.f), MakePropertyCollection(20.f) }, /*bForceDirty =*/ true, /*LODIndex =*/ 1);
		CHECK(GetConfigValue(Config, 0) == 1.f);
		CHECK(GetConfigValue(Config, 1) == 20.f);
	}

	SECTION("OutOfRangeLODIsNoOp")
	{
		FDeformableSimulationConfig Config({ MakePropertyCollection(1.f), MakePropertyCollection(2.f) });
		Config.Initialize({ MakePropertyCollection(10.f), MakePropertyCollection(20.f) }, /*bForceDirty =*/ true, /*LODIndex =*/ 2);
		CHECK(Config.GetNumLODs() == 2);
		CHECK(GetConfigValue(Config, 0) == 1.f);
		CHECK(GetConfigValue(Config, 1) == 2.f);
	}

	SECTION("LODCountChangeReinitializesAllLODs")
	{
		FDeformableSimulationConfig Config({ MakePropertyCollection(1.f) });
		// Asking for LOD 1 only must still refresh LOD 0, since the count changed
		Config.Initialize({ MakePropertyCollection(10.f), MakePropertyCollection(20.f) }, /*bForceDirty =*/ true, /*LODIndex =*/ 1);
		REQUIRE(Config.GetNumLODs() == 2);
		CHECK(GetConfigValue(Config, 0) == 10.f);
		CHECK(GetConfigValue(Config, 1) == 20.f);
	}

	SECTION("ShrinkLODCount")
	{
		FDeformableSimulationConfig Config({ MakePropertyCollection(1.f), MakePropertyCollection(2.f), MakePropertyCollection(3.f) });
		Config.Initialize({ MakePropertyCollection(10.f) });
		CHECK(Config.GetNumLODs() == 1);
		CHECK_FALSE(Config.IsValidLOD(1));
		CHECK(GetConfigValue(Config, 0) == 10.f);
	}

	SECTION("CleanSourceSkippedWithoutForceDirty")
	{
		TSharedPtr<FManagedArrayCollection> Source = MakePropertyCollection(1.f);
		FDeformableSimulationConfig Config({ Source });

		Chaos::Softs::FCollectionPropertyMutableFacade SourceProperties(Source);
		SourceProperties.SetValue(ConfigTestKey, 2.f);
		SourceProperties.ClearDirtyFlags();
		Config.Initialize({ Source }, /*bForceDirty =*/ false);
		INFO("A clean source must not be copied when bForceDirty is false");
		CHECK(GetConfigValue(Config, 0) == 1.f);

		SourceProperties.SetValue(ConfigTestKey, 3.f);
		REQUIRE(Chaos::Softs::FCollectionPropertyConstFacade(Source).IsDirty());
		Config.Initialize({ Source }, /*bForceDirty =*/ false);
		CHECK(GetConfigValue(Config, 0) == 3.f);
	}

	SECTION("ForceDirtyCopiesCleanSource")
	{
		TSharedPtr<FManagedArrayCollection> Source = MakePropertyCollection(1.f);
		FDeformableSimulationConfig Config({ Source });

		Chaos::Softs::FCollectionPropertyMutableFacade SourceProperties(Source);
		SourceProperties.SetValue(ConfigTestKey, 2.f);
		SourceProperties.ClearDirtyFlags();
		Config.Initialize({ Source }, /*bForceDirty =*/ true);
		CHECK(GetConfigValue(Config, 0) == 2.f);
	}

	SECTION("IndexNoneMapsToLOD0")
	{
		const FDeformableSimulationConfig Config({ MakePropertyCollection(1.f), MakePropertyCollection(2.f) });
		CHECK(GetConfigValue(Config, INDEX_NONE) == 1.f);
		CHECK(Config.GetPropertyCollection(INDEX_NONE) == Config.GetPropertyCollection(0));
		CHECK(&Config.GetLODInvariantProperties() == &Config.GetProperties(0));
	}

	SECTION("MutableAccessWritesConfigOnly")
	{
		TSharedPtr<FManagedArrayCollection> Source = MakePropertyCollection(1.f);
		FDeformableSimulationConfig Config({ Source });
		Config.GetProperties(0).SetValue(ConfigTestKey, 7.f);
		CHECK(GetConfigValue(Config, 0) == 7.f);
		CHECK(Chaos::Softs::FCollectionPropertyConstFacade(Source).GetValue<float>(ConfigTestKey) == 1.f);
	}

	SECTION("ForAllPropertiesVisitsEveryLOD")
	{
		FDeformableSimulationConfig Config({ MakePropertyCollection(1.f), MakePropertyCollection(2.f), MakePropertyCollection(3.f) });
		int32 NumVisited = 0;
		Config.ForAllProperties([&NumVisited](Chaos::Softs::FCollectionPropertyFacade& Properties)
			{
				++NumVisited;
				Properties.SetValue(ConfigTestKey, 0.f);
			});
		CHECK(NumVisited == 3);
		CHECK(GetConfigValue(Config, 2) == 0.f);
	}
}
