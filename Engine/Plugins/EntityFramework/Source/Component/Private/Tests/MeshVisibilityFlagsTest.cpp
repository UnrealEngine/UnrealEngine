// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "InstancedStaticMeshSceneProxyDesc.h"
#include "Mass/EntityFragments.h"
#include "Math/NumericLimits.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassEngineMeshUtils.h"
#include "MeshComponentTestFixtures.h"
#include "StaticMeshSceneProxyDesc.h"

#include <limits>

#define MESH_VISIBILITY_TEST_ROOT "System.Engine.EntityFramework.Component.Mesh.Visibility"

/**
 * Pins how the Mass render backend turns FMassVisualizationMeshFragment::HiddenInGame into proxy visibility.
 *
 * The component path lands the flag on FPrimitiveSceneProxyDesc::bIsHidden, which FPrimitiveSceneProxy applies to DrawInGame alone,
 * so editor views keep drawing a hidden-in-game mesh.
 * The fragment mapping has to reach that bit and only that bit, on both the per-mesh and the instanced static mesh desc.
 * The update processors re-run the mapping on a desc that already carries the previous value,
 * so dropping the flag has to clear the bit again.
 */
namespace MeshVisibilityFlagsTests
{

static FMassVisualizationMeshFragment CreateMeshFragment(const bool bHiddenInGame)
{
	FMassVisualizationMeshFragment MeshFragment;
	MeshFragment.HiddenInGame = bHiddenInGame;
	return MeshFragment;
}

template <typename DescType>
static void TestHiddenInGameMapping(FAutomationTestBase& Test,
	const FString& DescName,
	void (*Initialize)(const FMassStaticMeshFragment&, const FMassVisualizationMeshFragment&, const FTransformFragment&, DescType&))
{
	const FMassStaticMeshFragment StaticMeshFragment(UE::MeshComponentTestFixtures::CreateStaticMeshWithSlotNames({"SlotA"}));
	const FTransformFragment TransformFragment;

	DescType Desc;
	Desc.bIsVisible = true;
	Desc.bIsVisibleEditor = true;

	Initialize(StaticMeshFragment, CreateMeshFragment(true), TransformFragment, Desc);
	Test.TestTrue(DescName + TEXT(": HiddenInGame sets bIsHidden"), Desc.bIsHidden);
	Test.TestTrue(DescName + TEXT(": HiddenInGame leaves bIsVisible alone"), Desc.bIsVisible);
	Test.TestTrue(DescName + TEXT(": HiddenInGame leaves bIsVisibleEditor alone"), Desc.bIsVisibleEditor);

	Initialize(StaticMeshFragment, CreateMeshFragment(false), TransformFragment, Desc);
	Test.TestFalse(DescName + TEXT(": clearing HiddenInGame clears bIsHidden on a reused desc"), Desc.bIsHidden);
}

template <typename DescType>
static void TestVisibleInRayTracingMapping(FAutomationTestBase& Test,
	const FString& DescName,
	void (*Initialize)(const FMassStaticMeshFragment&, const FMassVisualizationMeshFragment&, const FTransformFragment&, DescType&))
{
	const FMassStaticMeshFragment StaticMeshFragment(UE::MeshComponentTestFixtures::CreateStaticMeshWithSlotNames({"SlotA"}));
	const FTransformFragment TransformFragment;

	FMassVisualizationMeshFragment MeshFragment;
	DescType Desc;

	MeshFragment.VisibleInRayTracing = false;
	Initialize(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestFalse(DescName + TEXT(": clearing VisibleInRayTracing clears bVisibleInRayTracing"), Desc.bVisibleInRayTracing);

	MeshFragment.VisibleInRayTracing = true;
	Initialize(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestTrue(DescName + TEXT(": setting VisibleInRayTracing sets bVisibleInRayTracing on a reused desc"), Desc.bVisibleInRayTracing);
}

template <typename DescType>
static void TestEvaluateWorldPositionOffsetMapping(FAutomationTestBase& Test,
	const FString& DescName,
	void (*Initialize)(const FMassStaticMeshFragment&, const FMassVisualizationMeshFragment&, const FTransformFragment&, DescType&))
{
	const FMassStaticMeshFragment StaticMeshFragment(UE::MeshComponentTestFixtures::CreateStaticMeshWithSlotNames({"SlotA"}));
	const FTransformFragment TransformFragment;

	FMassVisualizationMeshFragment MeshFragment;
	DescType Desc;

	MeshFragment.EvaluateWorldPositionOffset = false;
	Initialize(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestFalse(DescName + TEXT(": clearing EvaluateWorldPositionOffset clears bEvaluateWorldPositionOffset"), Desc.bEvaluateWorldPositionOffset);

	MeshFragment.EvaluateWorldPositionOffset = true;
	Initialize(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestTrue(DescName + TEXT(": setting EvaluateWorldPositionOffset sets bEvaluateWorldPositionOffset on a reused desc"), Desc.bEvaluateWorldPositionOffset);
}

template <typename DescType>
static void TestWorldPositionOffsetDisableDistanceMapping(FAutomationTestBase& Test,
	const FString& DescName,
	void (*Initialize)(const FMassStaticMeshFragment&, const FMassVisualizationMeshFragment&, const FTransformFragment&, DescType&))
{
	const FMassStaticMeshFragment StaticMeshFragment(UE::MeshComponentTestFixtures::CreateStaticMeshWithSlotNames({"SlotA"}));
	const FTransformFragment TransformFragment;

	FMassVisualizationMeshFragment MeshFragment;
	DescType Desc;

	MeshFragment.WorldPositionOffsetDisableDistance = 1500;
	Initialize(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestEqual(DescName + TEXT(": setting WorldPositionOffsetDisableDistance reaches proxy desc"), Desc.WorldPositionOffsetDisableDistance, 1500);

	MeshFragment.WorldPositionOffsetDisableDistance = 0;
	Initialize(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestEqual(DescName + TEXT(": clearing WorldPositionOffsetDisableDistance clears proxy desc on a reused desc"), Desc.WorldPositionOffsetDisableDistance, 0);
}

// The collision view modes hide a proxy whose desc has collision off.
template <typename DescType>
static void TestCollisionEnabledMapping(FAutomationTestBase& Test,
	const FString& DescName,
	void (*Initialize)(const FMassStaticMeshFragment&, const FMassVisualizationMeshFragment&, const FTransformFragment&, DescType&))
{
	const FMassStaticMeshFragment StaticMeshFragment(UE::MeshComponentTestFixtures::CreateStaticMeshWithSlotNames({"SlotA"}));
	const FTransformFragment TransformFragment;

	FMassVisualizationMeshFragment MeshFragment;
	DescType Desc;

	MeshFragment.CollisionEnabled = true;
	Initialize(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestTrue(DescName + TEXT(": setting CollisionEnabled sets bCollisionEnabled"), Desc.IsCollisionEnabled());

	MeshFragment.CollisionEnabled = false;
	Initialize(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestFalse(DescName + TEXT(": clearing CollisionEnabled clears bCollisionEnabled on a reused desc"), Desc.IsCollisionEnabled());
}

static void TestStaticMeshMaxDrawDistanceMapping(FAutomationTestBase& Test)
{
	const FMassStaticMeshFragment StaticMeshFragment(UE::MeshComponentTestFixtures::CreateStaticMeshWithSlotNames({"SlotA"}));
	const FTransformFragment TransformFragment;

	FMassVisualizationMeshFragment MeshFragment;
	FStaticMeshSceneProxyDesc Desc;

	MeshFragment.MaxDrawDistance = 5000.0f;
	UE::MassEngine::Mesh::InitializeStaticMeshSceneProxyDescFromFragment(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestEqual(TEXT("Static mesh desc: MaxDrawDistance sets CachedMaxDrawDistance"), Desc.CachedMaxDrawDistance, 5000.0f);

	MeshFragment.NeverDistanceCull = true;
	UE::MassEngine::Mesh::InitializeStaticMeshSceneProxyDescFromFragment(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestEqual(TEXT("Static mesh desc: NeverDistanceCull overrides MaxDrawDistance"), Desc.CachedMaxDrawDistance, 0.0f);

	MeshFragment.NeverDistanceCull = false;
	UE::MassEngine::Mesh::InitializeStaticMeshSceneProxyDescFromFragment(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestEqual(TEXT("Static mesh desc: clearing NeverDistanceCull restores CachedMaxDrawDistance on a reused desc"), Desc.CachedMaxDrawDistance, 5000.0f);

	MeshFragment.MaxDrawDistance = 0.0f;
	UE::MassEngine::Mesh::InitializeStaticMeshSceneProxyDescFromFragment(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestEqual(TEXT("Static mesh desc: clearing MaxDrawDistance clears CachedMaxDrawDistance on a reused desc"), Desc.CachedMaxDrawDistance, 0.0f);
}

static void TestInstancedStaticMeshMaxDrawDistanceMapping(FAutomationTestBase& Test)
{
	const FMassStaticMeshFragment StaticMeshFragment(UE::MeshComponentTestFixtures::CreateStaticMeshWithSlotNames({"SlotA"}));
	const FTransformFragment TransformFragment;

	FMassVisualizationMeshFragment MeshFragment;
	FInstancedStaticMeshSceneProxyDesc Desc;

	MeshFragment.MaxDrawDistance = 5000.0f;
	UE::MassEngine::Mesh::InitializeInstanceStaticMeshSceneProxyDescFromFragment(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestEqual(TEXT("Instanced static mesh desc: MaxDrawDistance sets InstanceEndCullDistance"), Desc.InstanceEndCullDistance, 5000);
	Test.TestEqual(TEXT("Instanced static mesh desc: MaxDrawDistance leaves InstanceStartCullDistance at zero"), Desc.InstanceStartCullDistance, 0);
	Test.TestEqual(TEXT("Instanced static mesh desc: MaxDrawDistance leaves CachedMaxDrawDistance at zero"), Desc.CachedMaxDrawDistance, 0.0f);

	MeshFragment.NeverDistanceCull = true;
	UE::MassEngine::Mesh::InitializeInstanceStaticMeshSceneProxyDescFromFragment(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestEqual(TEXT("Instanced static mesh desc: NeverDistanceCull clears InstanceEndCullDistance on a reused desc"), Desc.InstanceEndCullDistance, 0);
}

static void TestInstancedStaticMeshOutOfRangeMaxDrawDistance(FAutomationTestBase& Test)
{
	const FMassStaticMeshFragment StaticMeshFragment(UE::MeshComponentTestFixtures::CreateStaticMeshWithSlotNames({"SlotA"}));
	const FTransformFragment TransformFragment;

	FMassVisualizationMeshFragment MeshFragment;
	FInstancedStaticMeshSceneProxyDesc Desc;

	MeshFragment.MaxDrawDistance = MAX_flt;
	UE::MassEngine::Mesh::InitializeInstanceStaticMeshSceneProxyDescFromFragment(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestEqual(TEXT("Instanced static mesh desc: a huge MaxDrawDistance saturates InstanceEndCullDistance"), Desc.InstanceEndCullDistance, MAX_int32);

	MeshFragment.MaxDrawDistance = -100.0f;
	UE::MassEngine::Mesh::InitializeInstanceStaticMeshSceneProxyDescFromFragment(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestEqual(TEXT("Instanced static mesh desc: a negative MaxDrawDistance clears InstanceEndCullDistance"), Desc.InstanceEndCullDistance, 0);

	MeshFragment.MaxDrawDistance = std::numeric_limits<float>::quiet_NaN();
	UE::MassEngine::Mesh::InitializeInstanceStaticMeshSceneProxyDescFromFragment(StaticMeshFragment, MeshFragment, TransformFragment, Desc);
	Test.TestEqual(TEXT("Instanced static mesh desc: a NaN MaxDrawDistance saturates InstanceEndCullDistance"), Desc.InstanceEndCullDistance, MAX_int32);
}

} // namespace MeshVisibilityFlagsTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshVisibilityHiddenInGameDescTest, MESH_VISIBILITY_TEST_ROOT ".HiddenInGameReachesProxyDesc", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMeshVisibilityHiddenInGameDescTest::RunTest(const FString& Parameters)
{
	using namespace MeshVisibilityFlagsTests;

	TestHiddenInGameMapping(*this, TEXT("Static mesh desc"), &UE::MassEngine::Mesh::InitializeStaticMeshSceneProxyDescFromFragment);
	TestHiddenInGameMapping(*this, TEXT("Instanced static mesh desc"), &UE::MassEngine::Mesh::InitializeInstanceStaticMeshSceneProxyDescFromFragment);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshVisibilityRayTracingDescTest, MESH_VISIBILITY_TEST_ROOT ".VisibleInRayTracingReachesProxyDesc", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMeshVisibilityRayTracingDescTest::RunTest(const FString& Parameters)
{
	using namespace MeshVisibilityFlagsTests;

	TestVisibleInRayTracingMapping(*this, TEXT("Static mesh desc"), &UE::MassEngine::Mesh::InitializeStaticMeshSceneProxyDescFromFragment);
	TestVisibleInRayTracingMapping(*this, TEXT("Instanced static mesh desc"), &UE::MassEngine::Mesh::InitializeInstanceStaticMeshSceneProxyDescFromFragment);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshVisibilityEvaluateWPODescTest, MESH_VISIBILITY_TEST_ROOT ".EvaluateWorldPositionOffsetReachesProxyDesc", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMeshVisibilityEvaluateWPODescTest::RunTest(const FString& Parameters)
{
	using namespace MeshVisibilityFlagsTests;

	TestEvaluateWorldPositionOffsetMapping(*this, TEXT("Static mesh desc"), &UE::MassEngine::Mesh::InitializeStaticMeshSceneProxyDescFromFragment);
	TestEvaluateWorldPositionOffsetMapping(*this, TEXT("Instanced static mesh desc"), &UE::MassEngine::Mesh::InitializeInstanceStaticMeshSceneProxyDescFromFragment);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshVisibilityWPODisableDistanceDescTest, MESH_VISIBILITY_TEST_ROOT ".WorldPositionOffsetDisableDistanceReachesProxyDesc", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMeshVisibilityWPODisableDistanceDescTest::RunTest(const FString& Parameters)
{
	using namespace MeshVisibilityFlagsTests;

	TestWorldPositionOffsetDisableDistanceMapping(*this, TEXT("Static mesh desc"), &UE::MassEngine::Mesh::InitializeStaticMeshSceneProxyDescFromFragment);
	TestWorldPositionOffsetDisableDistanceMapping(*this, TEXT("Instanced static mesh desc"), &UE::MassEngine::Mesh::InitializeInstanceStaticMeshSceneProxyDescFromFragment);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshVisibilityCollisionEnabledDescTest, MESH_VISIBILITY_TEST_ROOT ".CollisionEnabledReachesProxyDesc", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMeshVisibilityCollisionEnabledDescTest::RunTest(const FString& Parameters)
{
	using namespace MeshVisibilityFlagsTests;

	TestCollisionEnabledMapping(*this, TEXT("Static mesh desc"), &UE::MassEngine::Mesh::InitializeStaticMeshSceneProxyDescFromFragment);
	TestCollisionEnabledMapping(*this, TEXT("Instanced static mesh desc"), &UE::MassEngine::Mesh::InitializeInstanceStaticMeshSceneProxyDescFromFragment);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshVisibilityMaxDrawDistanceDescTest, MESH_VISIBILITY_TEST_ROOT ".MaxDrawDistanceReachesProxyDesc", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMeshVisibilityMaxDrawDistanceDescTest::RunTest(const FString& Parameters)
{
	using namespace MeshVisibilityFlagsTests;

	TestStaticMeshMaxDrawDistanceMapping(*this);
	TestInstancedStaticMeshMaxDrawDistanceMapping(*this);
	TestInstancedStaticMeshOutOfRangeMaxDrawDistance(*this);

	return true;
}

#undef MESH_VISIBILITY_TEST_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
