// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Bounded.h"
#include "CapsuleLightEntityComponent.h"
#include "Entity.h"
#include "Lights/LightUnitConversion.h"
#include "MeshEntityComponent.h"
#include "RectLightEntityComponent.h"
#include "SceneGraphMass/SceneGraphTestFixtures.h"
#include "SphereLightEntityComponent.h"
#include "SpotLightEntityComponent.h"
#include "TransformEntityComponent.h"

#define UE_TEST_NAME_ROOT "System.Engine.SceneGraph.Bounds"

/**
 * Coverage of the scene graph bounds, as the contract the fixes are written against:
 * - Per bounded component, the global box (GetSelfGlobalBounds) agrees with the local box (GetSelfLocalBounds) once the test applies the entity's
 *   global transform to it, i.e. the local box is in the entity's own space, under translation, rotation, and uniform and non-uniform scale.
 * - Over a hierarchy, GetGlobalBounds is the union of the entities' global boxes, and GetLocalBounds is the union of their local boxes brought into
 *   the root entity's space.
 * - A light bounds what it lights: with an unset attenuation radius it still lights, and a spot light renders its cone clamped like the engine does.
 * The bounded entities sit under a transformed parent so that their global transforms differ from their local ones.
 */
namespace SceneGraphBoundsTests
{

using namespace SceneGraphTestFixtures;

/** Absolute tolerance in centimeters, for the float drift of composing and applying rotations. */
constexpr float Tolerance = 0.01f;

/** Authored on every light unless a test covers the unset radius, so the boxes do not depend on the fallback. */
constexpr double AttenuationRadius = 500.0;

enum class EExpectedMatch
{
	/** The transformed local box is the global box. */
	Equal,
	/**
	 * The transformed local box contains the global box.
	 * Under a rotation that is not a multiple of 90 degrees, the axis-aligned box of a rotated box is larger than the box of the rotated shape.
	 */
	Contains,
};

struct FTransformCase
{
	const TCHAR* Name;
	FTransform ParentLocalTransform;
	FTransform ChildLocalTransform;
	EExpectedMatch ExpectedMatch;
};

const FTransformCase TransformCases[] =
{
	{
		TEXT("Translated"),
		FTransform(FQuat::Identity, FVector(1000.0, -500.0, 250.0)),
		FTransform(FQuat::Identity, FVector(300.0, 200.0, -100.0)),
		EExpectedMatch::Equal
	},
	{
		// Axis permutations map an axis-aligned box onto an axis-aligned box exactly, so the boxes still match
		TEXT("QuarterTurns"),
		FTransform(FQuat(FRotator(0.0, 90.0, 0.0)), FVector(1000.0, -500.0, 250.0)),
		FTransform(FQuat(FRotator(90.0, 0.0, 0.0)), FVector(300.0, 200.0, -100.0)),
		EExpectedMatch::Equal
	},
	{
		TEXT("Rotated"),
		FTransform(FQuat(FRotator(0.0, 20.0, 0.0)), FVector(1000.0, -500.0, 250.0)),
		FTransform(FQuat(FRotator(30.0, 45.0, 60.0)), FVector(300.0, 200.0, -100.0)),
		EExpectedMatch::Contains
	},
	{
		TEXT("UniformScale"),
		FTransform(FQuat(FRotator(0.0, 90.0, 0.0)), FVector(1000.0, -500.0, 250.0), FVector(2.0)),
		FTransform(FQuat::Identity, FVector(300.0, 200.0, -100.0), FVector(0.25)),
		EExpectedMatch::Equal
	},
	{
		// Non-uniform scale on the child only: under a rotated, non-uniformly scaled parent a transform would need a shear
		TEXT("NonUniformScale"),
		FTransform(FQuat(FRotator(0.0, 90.0, 0.0)), FVector(1000.0, -500.0, 250.0)),
		FTransform(FQuat(FRotator(90.0, 0.0, 0.0)), FVector(300.0, 200.0, -100.0), FVector(0.5, 2.0, 3.0)),
		EExpectedMatch::Equal
	},
};

/** Creates a detached entity carrying a transform and the bounded component under test; returns false (and reports an error) on failure. */
using FCreateBoundedEntity = TFunctionRef<bool(FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture, verse::entity*& OutEntity)>;

/** A light whose attenuation radius is authored, or left unset when the radius is unset. */
template <typename TLightComponent>
TLightComponent* CreateLightEntity(FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture, verse::entity*& OutEntity, const TOptional<double> InAttenuationRadius = AttenuationRadius)
{
	TLightComponent* Light = Fixture.CreateDetachedChildWith<TLightComponent>(Test, OutEntity);
	if (Light)
	{
		Light->SetAttenuationRadius(Eaccessor{}, InAttenuationRadius);
	}
	return Light;
}

/** Puts a transformed parent under the root and the bounded entity under the parent, both in the scene with the case's local transforms. */
bool SetUpBoundedChild(FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture, const FTransformCase& Case, FCreateBoundedEntity CreateBoundedEntity
	, verse::entity*& OutParent, verse::entity*& OutChild)
{
	OutParent = Fixture.CreateDetachedChild(Test);
	if (!OutParent || !CreateBoundedEntity(Test, Fixture, OutChild))
	{
		return false;
	}

	// In the scene, so that the bounded component is initialized and resolves the entity's transform component
	if (!Test.TestTrue(FString::Printf(TEXT("%s: adding the parent to the scene succeeds"), Case.Name), Fixture.RootEntity->AddEntitiesNative({ OutParent }))
		|| !Test.TestTrue(FString::Printf(TEXT("%s: adding the bounded entity to the parent succeeds"), Case.Name), OutParent->AddEntitiesNative({ OutChild })))
	{
		return false;
	}

	UE::SceneGraphAPI::SetLocalFTransform(OutParent, Case.ParentLocalTransform);
	UE::SceneGraphAPI::SetLocalFTransform(OutChild, Case.ChildLocalTransform);
	return true;
}

bool TestBoxesEqual(FAutomationTestBase& Test, const FString& What, const FBox& Actual, const FBox& Expected)
{
	if (!Test.TestEqual(FString::Printf(TEXT("%s: validity"), *What), !!Actual.IsValid, !!Expected.IsValid) || !Actual.IsValid)
	{
		return false;
	}

	const bool bMinEqual = Test.TestEqual(FString::Printf(TEXT("%s: min"), *What), Actual.Min, Expected.Min, Tolerance);
	const bool bMaxEqual = Test.TestEqual(FString::Printf(TEXT("%s: max"), *What), Actual.Max, Expected.Max, Tolerance);
	return bMinEqual && bMaxEqual;
}

bool RunTransformCase(FAutomationTestBase& Test, const FTransformCase& Case, FCreateBoundedEntity CreateBoundedEntity)
{
	FSceneGraphGameWorldFixture Fixture;
	verse::entity* Parent = nullptr;
	verse::entity* Child = nullptr;
	if (!Fixture.Initialize(Test) || !SetUpBoundedChild(Test, Fixture, Case, CreateBoundedEntity, Parent, Child))
	{
		return false;
	}

	const FTransform ChildGlobalTransform = UE::SceneGraphAPI::GetGlobalFTransform(Child);
	const FBox GlobalBounds = UE::SceneGraphAPI::GetSelfGlobalBounds(Child);
	const FBox LocalBounds = UE::SceneGraphAPI::GetSelfLocalBounds(Child);

	bool bSuccess = Test.TestTrue(FString::Printf(TEXT("%s: the global box is valid"), Case.Name), !!GlobalBounds.IsValid);
	bSuccess &= Test.TestTrue(FString::Printf(TEXT("%s: the local box is valid"), Case.Name), !!LocalBounds.IsValid);
	if (GlobalBounds.IsValid && LocalBounds.IsValid)
	{
		const FBox TransformedLocalBounds = LocalBounds.TransformBy(ChildGlobalTransform);
		if (Case.ExpectedMatch == EExpectedMatch::Equal)
		{
			bSuccess &= TestBoxesEqual(Test, FString::Printf(TEXT("%s: the global box is the transformed local box"), Case.Name), GlobalBounds, TransformedLocalBounds);
		}
		else
		{
			bSuccess &= Test.TestTrue(FString::Printf(TEXT("%s: the transformed local box %s contains the global box %s"), Case.Name, *TransformedLocalBounds.ToString(), *GlobalBounds.ToString())
				, TransformedLocalBounds.ExpandBy(Tolerance).IsInsideOrOn(GlobalBounds));
		}
	}

	// Removed while the world still has its context, so a proxy actor is not left to the world wrapper's teardown
	bSuccess &= Test.TestTrue(FString::Printf(TEXT("%s: removing the parent from the scene succeeds"), Case.Name), Parent->RemoveFromParentNative());
	return bSuccess;
}

bool RunTransformCases(FAutomationTestBase& Test, FCreateBoundedEntity CreateBoundedEntity)
{
	bool bSuccess = true;
	for (const FTransformCase& Case : TransformCases)
	{
		bSuccess &= RunTransformCase(Test, Case, CreateBoundedEntity);
	}
	return bSuccess;
}

/** Runs the transform cases on a spot light with the given authored outer cone angle. */
bool RunSpotLightTransformCases(FAutomationTestBase& Test, const double OuterConeAngleDegrees)
{
	return RunTransformCases(Test, [OuterConeAngleDegrees](FAutomationTestBase& InTest, FSceneGraphGameWorldFixture& Fixture, verse::entity*& OutEntity)
	{
		verse::spot_light_component* Light = CreateLightEntity<verse::spot_light_component>(InTest, Fixture, OutEntity);
		if (!Light)
		{
			return false;
		}

		Light->SetOuterConeAngleDegrees(Eaccessor{}, OuterConeAngleDegrees);
		return true;
	});
}

} // namespace SceneGraphBoundsTests

// ----------------------------------------------------------------------------------------------------------------------------------------------
// Per component: the global box is the local box under the entity's global transform

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsSphereLightTest, UE_TEST_NAME_ROOT ".SelfGlobalMatchesTransformedSelfLocal.SphereLight", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsSphereLightTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphBoundsTests;

	return RunTransformCases(*this, [](FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture, verse::entity*& OutEntity)
	{
		return CreateLightEntity<verse::sphere_light_component>(Test, Fixture, OutEntity) != nullptr;
	});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsCapsuleLightTest, UE_TEST_NAME_ROOT ".SelfGlobalMatchesTransformedSelfLocal.CapsuleLight", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsCapsuleLightTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphBoundsTests;

	return RunTransformCases(*this, [](FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture, verse::entity*& OutEntity)
	{
		return CreateLightEntity<verse::capsule_light_component>(Test, Fixture, OutEntity) != nullptr;
	});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsRectLightTest, UE_TEST_NAME_ROOT ".SelfGlobalMatchesTransformedSelfLocal.RectLight", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsRectLightTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphBoundsTests;

	return RunTransformCases(*this, [](FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture, verse::entity*& OutEntity)
	{
		return CreateLightEntity<verse::rect_light_component>(Test, Fixture, OutEntity) != nullptr;
	});
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsSpotLightTest, UE_TEST_NAME_ROOT ".SelfGlobalMatchesTransformedSelfLocal.SpotLight", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsSpotLightTest::RunTest(const FString& Parameters)
{
	// A narrow cone, whose bounding sphere sits ahead of the entity along its forward axis, so a missed rotation shows
	return SceneGraphBoundsTests::RunSpotLightTransformCases(*this, 30.0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsWideSpotLightTest, UE_TEST_NAME_ROOT ".SelfGlobalMatchesTransformedSelfLocal.WideSpotLight", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsWideSpotLightTest::RunTest(const FString& Parameters)
{
	// Past 90 degrees, where the cone's bounding sphere is centered on the entity
	return SceneGraphBoundsTests::RunSpotLightTransformCases(*this, 170.0);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsMeshTest, UE_TEST_NAME_ROOT ".SelfGlobalMatchesTransformedSelfLocal.Mesh", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsMeshTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphBoundsTests;

	return RunTransformCases(*this, [](FAutomationTestBase& Test, FSceneGraphGameWorldFixture& Fixture, verse::entity*& OutEntity)
	{
		return Fixture.CreateDetachedMeshChild(Test, OutEntity) != nullptr;
	});
}

// ----------------------------------------------------------------------------------------------------------------------------------------------
// Lights bound what they light

namespace SceneGraphBoundsTests
{

/** A light left without an attenuation radius still lights, with UnsetAttenuationRadius, so its boxes are valid and sized by it. */
template <typename TLightComponent>
bool RunUnsetAttenuationRadiusTest(FAutomationTestBase& Test)
{
	const FTransformCase& Case = TransformCases[0];

	FSceneGraphGameWorldFixture Fixture;
	verse::entity* Parent = nullptr;
	verse::entity* Child = nullptr;
	const bool bSetUp = Fixture.Initialize(Test) && SetUpBoundedChild(Test, Fixture, Case, [](FAutomationTestBase& InTest, FSceneGraphGameWorldFixture& InFixture, verse::entity*& OutEntity)
	{
		return CreateLightEntity<TLightComponent>(InTest, InFixture, OutEntity, TOptional<double>()) != nullptr;
	}, Parent, Child);
	if (!bSetUp)
	{
		return false;
	}

	const FVector ChildLocation = UE::SceneGraphAPI::GetGlobalFTransform(Child).GetLocation();
	const FBox ExpectedGlobalBounds(FSphere(ChildLocation, verse::light_component::UnsetAttenuationRadius));
	const FBox ExpectedLocalBounds(FSphere(FVector::ZeroVector, verse::light_component::UnsetAttenuationRadius));

	bool bSuccess = TestBoxesEqual(Test, TEXT("The global box is the UnsetAttenuationRadius sphere"), UE::SceneGraphAPI::GetSelfGlobalBounds(Child), ExpectedGlobalBounds);
	bSuccess &= TestBoxesEqual(Test, TEXT("The local box is the UnsetAttenuationRadius sphere"), UE::SceneGraphAPI::GetSelfLocalBounds(Child), ExpectedLocalBounds);

	bSuccess &= Test.TestTrue(TEXT("Removing the parent from the scene succeeds"), Parent->RemoveFromParentNative());
	return bSuccess;
}

} // namespace SceneGraphBoundsTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsUnsetRadiusSphereLightTest, UE_TEST_NAME_ROOT ".UnsetAttenuationRadius.SphereLight", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsUnsetRadiusSphereLightTest::RunTest(const FString& Parameters)
{
	return SceneGraphBoundsTests::RunUnsetAttenuationRadiusTest<verse::sphere_light_component>(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsUnsetRadiusCapsuleLightTest, UE_TEST_NAME_ROOT ".UnsetAttenuationRadius.CapsuleLight", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsUnsetRadiusCapsuleLightTest::RunTest(const FString& Parameters)
{
	return SceneGraphBoundsTests::RunUnsetAttenuationRadiusTest<verse::capsule_light_component>(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsUnsetRadiusRectLightTest, UE_TEST_NAME_ROOT ".UnsetAttenuationRadius.RectLight", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsUnsetRadiusRectLightTest::RunTest(const FString& Parameters)
{
	return SceneGraphBoundsTests::RunUnsetAttenuationRadiusTest<verse::rect_light_component>(*this);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsUnsetRadiusSpotLightTest, UE_TEST_NAME_ROOT ".UnsetAttenuationRadius.SpotLight", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsUnsetRadiusSpotLightTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphBoundsTests;

	// The cone is not the point here: only check the boxes are valid and reach the fallback radius ahead of the entity
	const FTransformCase& Case = TransformCases[0];

	FSceneGraphGameWorldFixture Fixture;
	verse::entity* Parent = nullptr;
	verse::entity* Child = nullptr;
	const bool bSetUp = Fixture.Initialize(*this) && SetUpBoundedChild(*this, Fixture, Case, [](FAutomationTestBase& Test, FSceneGraphGameWorldFixture& InFixture, verse::entity*& OutEntity)
	{
		return CreateLightEntity<verse::spot_light_component>(Test, InFixture, OutEntity, TOptional<double>()) != nullptr;
	}, Parent, Child);
	if (!bSetUp)
	{
		return false;
	}

	const FBox LocalBounds = UE::SceneGraphAPI::GetSelfLocalBounds(Child);
	TestTrue(TEXT("The global box is valid"), !!UE::SceneGraphAPI::GetSelfGlobalBounds(Child).IsValid);
	if (TestTrue(TEXT("The local box is valid"), !!LocalBounds.IsValid))
	{
		const FVector ConeTip(verse::light_component::UnsetAttenuationRadius, 0.0, 0.0);
		TestTrue(FString::Printf(TEXT("The local box %s reaches the cone tip at UnsetAttenuationRadius"), *LocalBounds.ToString()), LocalBounds.ExpandBy(Tolerance).IsInsideOrOn(ConeTip));
	}

	return TestTrue(TEXT("Removing the parent from the scene succeeds"), Parent->RemoveFromParentNative());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsSpotLightRenderedConeTest, UE_TEST_NAME_ROOT ".SpotLightContainsRenderedCone", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsSpotLightRenderedConeTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphBoundsTests;

	// Authored angles across the clamp ranges: inside the Verse-documented [1, 80], between it and the engine's 88.9 degree clamp, and past 90
	const double OuterConeAngles[] = { 30.0, 80.0, 85.0, 88.9, 120.0, 170.0 };
	const FTransformCase& Case = TransformCases[2];

	bool bSuccess = true;
	for (const double OuterConeAngleDegrees : OuterConeAngles)
	{
		FSceneGraphGameWorldFixture Fixture;
		verse::entity* Parent = nullptr;
		verse::entity* Child = nullptr;
		const bool bSetUp = Fixture.Initialize(*this) && SetUpBoundedChild(*this, Fixture, Case, [OuterConeAngleDegrees](FAutomationTestBase& Test, FSceneGraphGameWorldFixture& InFixture, verse::entity*& OutEntity)
		{
			verse::spot_light_component* Light = CreateLightEntity<verse::spot_light_component>(Test, InFixture, OutEntity);
			if (!Light)
			{
				return false;
			}

			Light->SetInnerConeAngleDegrees(Eaccessor{}, 0.0);
			Light->SetOuterConeAngleDegrees(Eaccessor{}, OuterConeAngleDegrees);
			return true;
		}, Parent, Child);
		if (!bSetUp)
		{
			return false;
		}

		// The cone the renderer draws: USpotLightComponent clamps the authored angles through ClampSpotConeAngles
		const float RenderedOuterConeAngle = UE::Lights::ClampSpotConeAngles(0.0f, static_cast<float>(OuterConeAngleDegrees)).Y;
		const FTransform ChildGlobalTransform = UE::SceneGraphAPI::GetGlobalFTransform(Child);
		const FBox RenderedConeBounds(FMath::ComputeBoundingSphereForCone(ChildGlobalTransform.GetLocation(), ChildGlobalTransform.GetRotation().GetForwardVector()
			, AttenuationRadius, static_cast<double>(FMath::Cos(RenderedOuterConeAngle)), static_cast<double>(FMath::Sin(RenderedOuterConeAngle))));

		const FBox GlobalBounds = UE::SceneGraphAPI::GetSelfGlobalBounds(Child);
		bSuccess &= TestTrue(FString::Printf(TEXT("Outer cone angle %.1f: the global box %s contains the rendered cone's box %s"), OuterConeAngleDegrees, *GlobalBounds.ToString(), *RenderedConeBounds.ToString())
			, GlobalBounds.IsValid && GlobalBounds.ExpandBy(Tolerance).IsInsideOrOn(RenderedConeBounds));

		bSuccess &= TestTrue(TEXT("Removing the parent from the scene succeeds"), Parent->RemoveFromParentNative());
	}
	return bSuccess;
}

// ----------------------------------------------------------------------------------------------------------------------------------------------
// Hierarchy: the aggregates over an entity and its owned entities

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsHierarchyTest, UE_TEST_NAME_ROOT ".Hierarchy", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsHierarchyTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphBoundsTests;

	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// Root (mesh) -> { Child (spot light) -> Grandchild (mesh) -> GreatGrandchild (capsule light), Sibling (sphere light) }, each level bounded and transformed.
	// Quarter turns and unit scales only, so that every expected box below is exact rather than conservative.
	verse::entity* Root = nullptr;
	verse::entity* Child = nullptr;
	verse::entity* Grandchild = nullptr;
	verse::entity* Sibling = nullptr;
	verse::entity* GreatGrandchild = nullptr;
	UTEST_NOT_NULL(TEXT("The root mesh entity is created"), Fixture.CreateDetachedMeshChild(*this, Root));
	verse::spot_light_component* ChildLight = CreateLightEntity<verse::spot_light_component>(*this, Fixture, Child);
	UTEST_NOT_NULL(TEXT("The child spot light entity is created"), ChildLight);
	UTEST_NOT_NULL(TEXT("The grandchild mesh entity is created"), Fixture.CreateDetachedMeshChild(*this, Grandchild));
	UTEST_NOT_NULL(TEXT("The sibling sphere light entity is created"), CreateLightEntity<verse::sphere_light_component>(*this, Fixture, Sibling));
	UTEST_NOT_NULL(TEXT("The great-grandchild capsule light entity is created"), CreateLightEntity<verse::capsule_light_component>(*this, Fixture, GreatGrandchild));
	ChildLight->SetOuterConeAngleDegrees(Eaccessor{}, 30.0);

	UTEST_TRUE(TEXT("Adding the root to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Root }));
	UTEST_TRUE(TEXT("Adding the child and the sibling to the root succeeds"), Root->AddEntitiesNative({ Child, Sibling }));
	UTEST_TRUE(TEXT("Adding the grandchild to the child succeeds"), Child->AddEntitiesNative({ Grandchild }));
	UTEST_TRUE(TEXT("Adding the great-grandchild to the grandchild succeeds"), Grandchild->AddEntitiesNative({ GreatGrandchild }));

	UE::SceneGraphAPI::SetLocalFTransform(Root, FTransform(FQuat(FRotator(0.0, 90.0, 0.0)), FVector(1000.0, -500.0, 250.0)));
	UE::SceneGraphAPI::SetLocalFTransform(Child, FTransform(FQuat(FRotator(90.0, 0.0, 0.0)), FVector(300.0, 200.0, -100.0)));
	UE::SceneGraphAPI::SetLocalFTransform(Grandchild, FTransform(FQuat(FRotator(0.0, 0.0, 90.0)), FVector(-400.0, 0.0, 600.0)));
	UE::SceneGraphAPI::SetLocalFTransform(Sibling, FTransform(FQuat(FRotator(0.0, -90.0, 0.0)), FVector(0.0, 800.0, 0.0)));
	UE::SceneGraphAPI::SetLocalFTransform(GreatGrandchild, FTransform(FQuat(FRotator(90.0, 0.0, 0.0)), FVector(0.0, -700.0, 200.0)));

	const verse::entity* const Entities[] = { Root, Child, Grandchild, GreatGrandchild, Sibling };
	const FTransform RootGlobalTransform = UE::SceneGraphAPI::GetGlobalFTransform(Root);

	// Built from the per-entity boxes, which the per-component tests cover
	FBox ExpectedGlobalBounds;
	FBox ExpectedLocalBounds;
	for (const verse::entity* Entity : Entities)
	{
		const FBox SelfGlobalBounds = UE::SceneGraphAPI::GetSelfGlobalBounds(Entity);
		const FBox SelfLocalBounds = UE::SceneGraphAPI::GetSelfLocalBounds(Entity);
		UTEST_TRUE(TEXT("Every entity has a valid global box"), !!SelfGlobalBounds.IsValid);
		UTEST_TRUE(TEXT("Every entity has a valid local box"), !!SelfLocalBounds.IsValid);

		ExpectedGlobalBounds += SelfGlobalBounds;
		ExpectedLocalBounds += SelfLocalBounds.TransformBy(UE::SceneGraphAPI::GetGlobalFTransform(Entity).GetRelativeTransform(RootGlobalTransform));
	}

	const FBox GlobalBounds = UE::SceneGraphAPI::GetGlobalBounds(Root);
	const FBox LocalBounds = UE::SceneGraphAPI::GetLocalBounds(Root);
	TestBoxesEqual(*this, TEXT("GetGlobalBounds is the union of the entities' global boxes"), GlobalBounds, ExpectedGlobalBounds);
	TestBoxesEqual(*this, TEXT("GetLocalBounds is the union of the entities' local boxes, in the root entity's space"), LocalBounds, ExpectedLocalBounds);
	TestBoxesEqual(*this, TEXT("GetLocalBounds under the root's global transform is GetGlobalBounds"), LocalBounds.TransformBy(RootGlobalTransform), GlobalBounds);

	// The self boxes of an entity with owned entities leave them out
	TestBoxesEqual(*this, TEXT("GetSelfGlobalBounds of the root leaves the owned entities out"), UE::SceneGraphAPI::GetSelfGlobalBounds(Root)
		, UE::SceneGraphAPI::GetSelfLocalBounds(Root).TransformBy(RootGlobalTransform));

	// A subtree's aggregate is rooted at its own entity
	const FTransform ChildGlobalTransform = UE::SceneGraphAPI::GetGlobalFTransform(Child);
	const FBox ExpectedChildLocalBounds = UE::SceneGraphAPI::GetSelfLocalBounds(Child)
		+ UE::SceneGraphAPI::GetSelfLocalBounds(Grandchild).TransformBy(UE::SceneGraphAPI::GetGlobalFTransform(Grandchild).GetRelativeTransform(ChildGlobalTransform))
		+ UE::SceneGraphAPI::GetSelfLocalBounds(GreatGrandchild).TransformBy(UE::SceneGraphAPI::GetGlobalFTransform(GreatGrandchild).GetRelativeTransform(ChildGlobalTransform));
	TestBoxesEqual(*this, TEXT("GetLocalBounds of the child is in the child's space"), UE::SceneGraphAPI::GetLocalBounds(Child), ExpectedChildLocalBounds);
	TestBoxesEqual(*this, TEXT("GetGlobalBounds of the child covers the child's subtree only"), UE::SceneGraphAPI::GetGlobalBounds(Child)
		, UE::SceneGraphAPI::GetSelfGlobalBounds(Child) + UE::SceneGraphAPI::GetSelfGlobalBounds(Grandchild) + UE::SceneGraphAPI::GetSelfGlobalBounds(GreatGrandchild));

	UTEST_TRUE(TEXT("Removing the root from the scene succeeds"), Root->RemoveFromParentNative());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphBoundsEmptyTest, UE_TEST_NAME_ROOT ".UnboundedEntities", SceneGraphTestFixtures::WorldTestFlags)
bool FSceneGraphBoundsEmptyTest::RunTest(const FString& Parameters)
{
	using namespace SceneGraphBoundsTests;

	FSceneGraphGameWorldFixture Fixture;
	if (!Fixture.Initialize(*this))
	{
		return false;
	}

	// Root (nothing bounded) -> Child (mesh), both far from the origin: the root contributes no box, not a point at its origin or the world's
	verse::entity* Root = Fixture.CreateDetachedChild(*this);
	verse::entity* Child = nullptr;
	UTEST_NOT_NULL(TEXT("The root entity is created"), Root);
	UTEST_NOT_NULL(TEXT("The child mesh entity is created"), Fixture.CreateDetachedMeshChild(*this, Child));
	UTEST_TRUE(TEXT("Adding the root to the scene succeeds"), Fixture.RootEntity->AddEntitiesNative({ Root }));
	UTEST_TRUE(TEXT("Adding the child to the root succeeds"), Root->AddEntitiesNative({ Child }));
	UE::SceneGraphAPI::SetLocalFTransform(Root, FTransform(FVector(5000.0, 5000.0, 5000.0)));
	UE::SceneGraphAPI::SetLocalFTransform(Child, FTransform(FVector(1000.0, 0.0, 0.0)));

	TestFalse(TEXT("An entity with no bounded component has no global box"), !!UE::SceneGraphAPI::GetSelfGlobalBounds(Root).IsValid);
	TestFalse(TEXT("An entity with no bounded component has no local box"), !!UE::SceneGraphAPI::GetSelfLocalBounds(Root).IsValid);
	TestBoxesEqual(*this, TEXT("GetGlobalBounds of the root is the child's global box"), UE::SceneGraphAPI::GetGlobalBounds(Root), UE::SceneGraphAPI::GetSelfGlobalBounds(Child));
	TestBoxesEqual(*this, TEXT("GetLocalBounds of the root is the child's local box in the root's space"), UE::SceneGraphAPI::GetLocalBounds(Root)
		, UE::SceneGraphAPI::GetSelfLocalBounds(Child).TransformBy(UE::SceneGraphAPI::GetLocalFTransform(Child)));

	UTEST_TRUE(TEXT("Removing the root from the scene succeeds"), Root->RemoveFromParentNative());
	return true;
}

#undef UE_TEST_NAME_ROOT

#endif // WITH_DEV_AUTOMATION_TESTS
