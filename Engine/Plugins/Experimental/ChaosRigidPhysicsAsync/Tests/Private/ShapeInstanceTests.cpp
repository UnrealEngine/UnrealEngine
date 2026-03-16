// Copyright Epic Games, Inc. All Rights Reserved.

#include "Chaos/LowLevelTest/ChaosTestHarness.h"
#include "Chaos/LowLevelTest/ChaosTestScene.h"
#include "ChaosRigidPhysicsAsyncTest.h"
#include "RigidPhysics/RigidBody.h"
#include "RigidPhysics/RigidContext.h"
#include "RigidPhysics/RigidScene.h"
#include "RigidPhysics/RigidShapeInstance.h"
#include "RigidTestFixture.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace Chaos::LowLevelTest
{
	using namespace UE::Physics;

	template <typename GeometryType>
	void CheckGeometry(const GeometryType& Expected, const GeometryType& Actual)
	{
		CHECK(Expected == Actual);
	}

	void CheckGeometry(const FBoxGeometry& Expected, const FBoxGeometry& Actual)
	{
		CHECK_THAT(Chaos::FVec3f(Expected.GetExtents()), Catch::ApproxEq(Chaos::FVec3f(Actual.GetExtents()), UE_KINDA_SMALL_NUMBER));
	}

	void CheckGeometry(const FSphereGeometry& Expected, const FSphereGeometry& Actual)
	{
		CHECK_THAT(Expected.GetRadius(), Catch::Matchers::WithinAbs(Actual.GetRadius(), UE_KINDA_SMALL_NUMBER));
	}

	template <>
	void CheckGeometry<FCapsuleGeometry>(const FCapsuleGeometry& Expected, const FCapsuleGeometry& Actual)
	{
		CHECK_THAT(Expected.GetRadius(), Catch::Matchers::WithinAbs(Actual.GetRadius(), UE_KINDA_SMALL_NUMBER));
		CHECK_THAT(Expected.GetSegmentHalfLength(), Catch::Matchers::WithinAbs(Actual.GetSegmentHalfLength(), UE_KINDA_SMALL_NUMBER));
	}

	template <typename GeometryType>
	void CheckGeometryTransform(const FTransform3f& Expected, const FTransform3f& Actual)
	{
		// TODO: The Catch2 StringMaker isn't working correctly for FVector3f for some reason. Manually casting to Chaos::FVec3f for now...
		CHECK_THAT(Chaos::FVec3f(Expected.GetLocation()), Catch::ApproxEq(Chaos::FVec3f(Actual.GetLocation())));
		CHECK_THAT(Expected.GetRotation(), Catch::ApproxEq(Actual.GetRotation()));
		CHECK_THAT(Chaos::FVec3f(Expected.GetScale3D()), Catch::ApproxEq(Chaos::FVec3f(Actual.GetScale3D())));
	}

	template <>
	void CheckGeometryTransform<FCapsuleGeometry>(const FTransform3f& Expected, const FTransform3f& Actual)
	{
		CHECK_THAT(Chaos::FVec3f(Expected.GetLocation()), Catch::ApproxEq(Chaos::FVec3f(Actual.GetLocation())));
		CHECK_THAT(Chaos::FVec3f(Expected.GetScale3D()), Catch::ApproxEq(Chaos::FVec3f(Actual.GetScale3D())));

		// Capsule rotations are deconstructed from an axis. There is a many to one mapping for a capsule axis, so we cannot check the rotation directly.
		// Instead, we want to verify the "pose" of the capsule, we can do this by transforming a capsule axis and verifying it's the same.
		const FVec3f ExpectedAxis = Expected.GetRotation().RotateVector(FVec3f(0, 0, 1)).GetSafeNormal();
		FVec3f ActualAxis = Actual.GetRotation().RotateVector(FVec3f(0, 0, 1)).GetSafeNormal();

		constexpr float AngularErrorThreshold = FMath::DegreesToRadians(1);
		float AngularDistanceRad = FMath::Abs(FMath::Acos(ExpectedAxis.Dot(ActualAxis)));
		CHECK(AngularDistanceRad < AngularErrorThreshold);
	}

	void CreateAndCheckShapeInstanceAndTransform(FRigidTestFixture& Fixture, const FRigidShapeInstanceSetup& InSetup, const FAnyGeometry& ExpectedGeometry, const FTransform3f& ExpectedTransform)
	{
		if (FRigidContextGameRW Context = Fixture.LockRWChecked())
		{
			TRigidBodyPtr<FRigidContextGameRW> BodyPtr = Context->CreateBody(FRigidDebugName("Body1"), ERigidMovementType::Dynamic);
			Fixture.AutoCleanup(BodyPtr);

			TRigidShapeInstancePtr<FRigidContextGameRW> ShapeInstance = BodyPtr->CreateShape(InSetup);

			const FTransform3f ActualTransform = ShapeInstance->GetLocalTransform();
			const FAnyGeometry ActualGeometry = ShapeInstance->GetGeometry();

			ActualGeometry.Visit([&ExpectedTransform, &ActualTransform, &ExpectedGeometry]<typename GeometryType>(const GeometryType& ActualTypedGeometry)
			{
				const GeometryType* ExpectedTypedGeometry = ExpectedGeometry.TryGet<GeometryType>();
				CHECKED_IF(ExpectedTypedGeometry)
				{
					CheckGeometry(*ExpectedTypedGeometry, ActualTypedGeometry);
				}
				CheckGeometryTransform<GeometryType>(ExpectedTransform, ActualTransform);
			});
		}
	}

	void CreateAndCheckShapeInstanceAndTransform(FRigidTestFixture& Fixture, const FRigidShapeInstanceSetup& InSetup)
	{
		CreateAndCheckShapeInstanceAndTransform(Fixture, InSetup, InSetup.Geometry, InSetup.LocalTransform);
	}

	TEST_CASE("ShapeInstance: Setup + GetShape/Transform", "[Chaos][API][ShapeInstance][unit]")
	{
		FRigidTestFixture Fixture;
		SECTION("Box")
		{
			FRigidShapeInstanceSetup Setup(FBoxGeometry(FVector3f(1, 2, 3)));

			SECTION("Identity Transform")
			{
				Setup.LocalTransform.SetIdentity();
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup);
			}
			SECTION("Translation")
			{
				Setup.LocalTransform.SetTranslation(FVector3f(0, 1, 0));
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup);
			}
			SECTION("Rotation")
			{
				Setup.LocalTransform.SetRotation(FRotator3f(10, 20, 30).Quaternion());
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup);
			}
			SECTION("Scale")
			{
				struct FBoxScaleCase
				{
					FBoxScaleCase(const FVector3f& InScale, const FVector3f& InExpectedExtents) : Scale(InScale), ExpectedExtents(InExpectedExtents) {}
					FVector3f Scale;
					FVector3f ExpectedExtents;
				};
				const FBoxScaleCase CaseData = GENERATE(
					FBoxScaleCase(FVector3f(2, 3, 4), FVector3f(2, 6, 12)),
					FBoxScaleCase(FVector3f(-2, -3, -4), FVector3f(2, 6, 12)),
					FBoxScaleCase(FVector3f(0, 0, 0), FVector3f(.1f, .2f, .3f))
				);
				CAPTURE(Chaos::FVec3f(CaseData.Scale));
				Setup.LocalTransform.SetScale3D(CaseData.Scale);
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, FBoxGeometry(CaseData.ExpectedExtents), FTransform3f());
			}
			SECTION("Full Transform")
			{
				Setup.LocalTransform.SetLocation(FVector3f(-1, -2, -3));
				Setup.LocalTransform.SetRotation(FRotator3f(10, 20, 30).Quaternion());
				Setup.LocalTransform.SetScale3D(FVector3f(2, 3, 4));
				FTransform3f ExpectedTransform = Setup.LocalTransform;
				ExpectedTransform.SetScale3D(FVec3f::One());
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, FBoxGeometry(FVector3f(2, 6, 12)), ExpectedTransform);
			}
			SECTION("Zero Extents")
			{
				Setup = FRigidShapeInstanceSetup(FBoxGeometry(FVector3f::Zero()));
				// Note: The code sets half-extents to UE_KINDA_SMALL_NUMBER, so the full extents become 2 times that.
				const FBoxGeometry ExpectedBox(FVector3f(UE_KINDA_SMALL_NUMBER * 2));
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, ExpectedBox, FTransform3f());
			}
		}
		SECTION("Sphere")
		{
			FRigidShapeInstanceSetup Setup(FSphereGeometry(2));
			SECTION("Identity Transform")
			{
				Setup.LocalTransform.SetIdentity();
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup);
			}
			SECTION("Translation")
			{
				Setup.LocalTransform.SetTranslation(FVector3f(0, 1, 0));
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup);
			}
			SECTION("Rotation")
			{
				Setup.LocalTransform.SetRotation(FRotator3f(10, 20, 30).Quaternion());
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, Setup.Geometry, FTransform3f());
			}
			SECTION("Scale")
			{
				struct FSphereScaleCase
				{
					FSphereScaleCase(const FVector3f& InScale, const float InExpectedRadius) : Scale(InScale), ExpectedRadius(InExpectedRadius) {}
					FVector3f Scale;
					float ExpectedRadius;
				};
				const FSphereScaleCase CaseData = GENERATE(
					// Uniform:
					FSphereScaleCase(FVector3f(3), 6),
					// Non uniform (positive): min element is used
					FSphereScaleCase(FVector3f(2, 3, 4), 4),
					FSphereScaleCase(FVector3f(3, 4, 2), 4),
					FSphereScaleCase(FVector3f(4, 2, 3), 4),
					// Zero:
					FSphereScaleCase(FVector3f::Zero(), 0.2),
					// Negative:
					FSphereScaleCase(FVector3f(-2, -3, -4), 4), // All are negative, picks min of abs(scale)
					FSphereScaleCase(FVector3f(-2, 1, 3), 2) // Picks largest non-negative
				);
				CAPTURE(Chaos::FVec3f(CaseData.Scale));
				Setup.LocalTransform.SetScale3D(CaseData.Scale);
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, FSphereGeometry(CaseData.ExpectedRadius), FTransform3f());
			}
			SECTION("Full Transform")
			{
				Setup.LocalTransform.SetLocation(FVector3f(-1, -2, -3));
				Setup.LocalTransform.SetRotation(FRotator3f(10, 20, 30).Quaternion());
				Setup.LocalTransform.SetScale3D(FVector3f(3));
				FTransform3f ExpectedTransform;
				ExpectedTransform.SetLocation(Setup.LocalTransform.GetLocation());
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, FSphereGeometry(6), ExpectedTransform);
			}
			SECTION("Zero Radius")
			{
				Setup = FRigidShapeInstanceSetup(FSphereGeometry(0));
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, FSphereGeometry(0), FTransform3f());
			}
		}
		SECTION("Capsule")
		{
			FRigidShapeInstanceSetup Setup(FCapsuleGeometry(2, 3));

			SECTION("Identity Transform")
			{
				Setup.LocalTransform.SetIdentity();
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup);
			}
			SECTION("Translation")
			{
				Setup.LocalTransform.SetTranslation(FVector3f(0, 1, 0));
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup);
			}
			SECTION("Rotation")
			{
				const float Degrees = GENERATE(90, 45);
				const FVector3f Axis = GENERATE(
					FVector3f(1, 0, 0),
					FVector3f(0, 1, 0),
					FVector3f(0, 0, 1),
					FVector3f(1, 1, 0),
					FVector3f(1, 0, 1),
					FVector3f(0, 1, 1),
					FVector3f(1, 1, 1)
				);
				const FQuat4f Rotation = FQuat4f(Axis, FMath::DegreesToRadians(Degrees));
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, Setup.Geometry, Setup.LocalTransform);
			}
			SECTION("Scale")
			{
				struct FCapsuleScaleCase
				{
					FCapsuleScaleCase(const FVector3f& InScale, const FCapsuleGeometry& InGeometry) : Scale(InScale), ExpectedGeometry(InGeometry) {}
					FVector3f Scale;
					FCapsuleGeometry ExpectedGeometry;
				};
				// Capsule scaling is a bit difficult to understand without considering the full picture.
				// When a capsule is scaled, the full extents are what's actually scaled then the capsule is built from that.
				// This can be thought of as scaling the cylinder that fully contains the capsule.
				// So Capsule(Radius, HalfHeight) -> Cylinder(Radius, FullHalfHeight): Cylinder.FullHalfHeight = Capsule.Radius + Cylinder.HalfHeight.
				// So an example:
				// - Capsule(2, 3) with scale (2, 1, 1)
				//   - Capsule(2, 3) -> Cylinder(2, 3 + 2) -> Cylinder(2, 5)
				//   - So Cylinder(2, 5) * Scale(2, 1) -> Cylinder (4, 5)
				//   - Cylinder(4, 5) -> Capsule(4, 5 - 4) -> Capsule(4, 1)
				// Additionally, the radius and the half height are clamped to prevent invalid capsules:
				// - The radius is Clamp(0.1, HalfHeight)
				// - The half height is Clamp(.05, HalfHeight - Radius)
				FCapsuleScaleCase CaseData = GENERATE(
					FCapsuleScaleCase(FVector3f(2, 1, 1), FCapsuleGeometry(4, 1)),
					FCapsuleScaleCase(FVector3f(1, 2, 1), FCapsuleGeometry(4, 1)),
					// Capsule(2, 3) * (1, 1, 2) -> Cylinder(2, 5) * (1, 2) -> Cylinder(2, 10) -> Capsule(2, 10 - 2) -> Capsule(2, 8)
					FCapsuleScaleCase(FVector3f(1, 1, 2), FCapsuleGeometry(2, 8)),
					// Capsule(2, 3) * (2, 2, 2) -> Cylinder(2, 5) * (2, 2) -> Cylinder(4, 10) -> Capsule(4, 10 - 4) -> Capsule(2, 6)
					FCapsuleScaleCase(FVector3f(2, 2, 2), FCapsuleGeometry(4, 6)),
					// Zero:
					FCapsuleScaleCase(FVector3f::Zero(), FCapsuleGeometry(.2, .3)),
					// Capsule(2, 3) * (0, 0, 1) -> Cylinder(2, 5) * (0, 1) -> Cylinder(0, 5) -> Cylinder(0.1, 5) -> Capsule(0.1, 5 - 0.1) -> Capsule(0.1, 4.9)
					FCapsuleScaleCase(FVector3f(0, 0, 1), FCapsuleGeometry(.1, 4.9)),
					// This case tests radius being clamped to half height. This turns into Capsule(0, 0)
					FCapsuleScaleCase(FVector3f(1, 1, 0), FCapsuleGeometry(0.1f, 0.05f)),
					// Negative:
					FCapsuleScaleCase(FVector3f(-2, -2, -2), FCapsuleGeometry(4, 6)),
					FCapsuleScaleCase(FVector3f(-2, 1, 1), FCapsuleGeometry(4, 1)), // Same as (2, 1, 1)
					FCapsuleScaleCase(FVector3f(1, 1, -2), FCapsuleGeometry(2, 8)), // Same as (1, 1, 2)
					// This case tests radius being clamped to half height:
					// Capsule(2, 3) * (10, 1) -> Cylinder(2, 5) * (10, 1) -> Cylinder(20, 5) -> (Clamp Radius to HalfHeight) -> Cylinder(5, 5) ->Capsule(5, 5 - 5) -> Capsule(5, 0.1)
					FCapsuleScaleCase(FVector3f(10, 1, 1), FCapsuleGeometry(5, 0.05f))
				);
				CAPTURE(Chaos::FVec3f(CaseData.Scale));
				Setup.LocalTransform.SetScale3D(CaseData.Scale);
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, CaseData.ExpectedGeometry, FTransform3f());
			}
			SECTION("Full Transform")
			{
				Setup.LocalTransform.SetLocation(FVector3f(-1, -2, -3));
				Setup.LocalTransform.SetRotation(FRotator3f(10, 20, 30).Quaternion());
				// Capsule(2, 3) * (2, 3, 4) -> Cylinder(2, 5) * (3, 4) -> Cylinder(6, 20) -> Capsule(6, 20 - 6) -> Capsule(6, 14)
				Setup.LocalTransform.SetScale3D(FVector3f(2, 3, 4));
				FTransform3f ExpectedTransform = Setup.LocalTransform;
				ExpectedTransform.SetScale3D(FVec3f::One());
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, FCapsuleGeometry(6, 14), ExpectedTransform);
			}
			SECTION("Zero Input")
			{
				Setup = FRigidShapeInstanceSetup(FCapsuleGeometry(0, 0));
				// Internals currently clamp radius and height to 0.1.
				const FCapsuleGeometry Expected(0.1f, 0.05f);
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, Expected, FTransform3f());
			}
		}
	}
} // namespace Chaos::LowLevelTest

#endif // UE_RIGIDPHYSICS_API_ENABLED
