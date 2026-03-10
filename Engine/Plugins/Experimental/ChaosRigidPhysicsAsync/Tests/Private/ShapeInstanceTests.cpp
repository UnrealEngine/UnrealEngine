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
				Setup.LocalTransform.SetScale3D(FVector3f(2, 3, 4));
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, FBoxGeometry(FVector3f(2, 6, 12)), FTransform3f());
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
			SECTION("Uniform Scale")
			{
				Setup.LocalTransform.SetScale3D(FVector3f(3));
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, FSphereGeometry(6), FTransform3f());
			}
			SECTION("Non-Uniform Scale")
			{
				// The min scale element is always used
				const FVector3f Scale = GENERATE(FVector3f(2, 3, 4), FVector3f(3, 4, 2), FVector3f(4, 2, 3));
				Setup.LocalTransform.SetScale3D(Scale);
				CreateAndCheckShapeInstanceAndTransform(Fixture, Setup, FSphereGeometry(4), FTransform3f());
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
				struct FScaleCase
				{
					FScaleCase(const FVector3f& InScale, const FCapsuleGeometry& InGeometry) : Scale(InScale), ExpectedGeometry(InGeometry) {}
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
				FScaleCase CaseData = GENERATE(
					FScaleCase(FVector3f(2, 1, 1), FCapsuleGeometry(4, 1)),
					FScaleCase(FVector3f(1, 2, 1), FCapsuleGeometry(4, 1)),
					// Capsule(2, 3) * (1, 1, 2) -> Cylinder(2, 5) * (1, 2) -> Cylinder(2, 10) -> Capsule(2, 10 - 2) -> Capsule(2, 8)
					FScaleCase(FVector3f(1, 1, 2), FCapsuleGeometry(2, 8)),
					// Capsule(2, 3) * (2, 2, 2) -> Cylinder(2, 5) * (2, 2) -> Cylinder(4, 10) -> Capsule(4, 10 - 4) -> Capsule(2, 6)
					FScaleCase(FVector3f(2, 2, 2), FCapsuleGeometry(4, 6))
				);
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
		}
	}

	TEST_CASE("ShapeInstance: ShapeFilter", "[Chaos][API][ShapeInstance][unit]")
	{
		FRigidTestFixture Fixture;
		FRigidShapeInstanceSetup Setup(FBoxGeometry(FVector3f(1, 2, 3)));

		const Chaos::Filter::FShapeFilterData ShapeFilter0 = Chaos::Filter::FShapeFilterBuilder().SetCollisionChannelIndex(1).Build();
		const Chaos::Filter::FShapeFilterData ShapeFilter1 = Chaos::Filter::FShapeFilterBuilder().SetCollisionChannelIndex(2).Build();

		FRigidShapeInstanceHandle ShapeInstanceHandle;
		if (FRigidContextGameRW Context = Fixture.LockRWChecked())
		{
			TRigidBodyPtr<FRigidContextGameRW> BodyPtr = Context->CreateBody(FRigidDebugName("Body1"), ERigidMovementType::Dynamic);
			Fixture.AutoCleanup(BodyPtr);

			TRigidShapeInstancePtr<FRigidContextGameRW> ShapeInstance0 = BodyPtr->CreateShape(Setup);
			ShapeInstanceHandle = ShapeInstance0;
			BodyPtr->Activate();

			ShapeInstance0->SetShapeFilter(ShapeFilter0);
			CHECK(ShapeInstance0->GetShapeFilter() == ShapeFilter0);
			ShapeInstance0->SetShapeFilter(ShapeFilter1);
			CHECK(ShapeInstance0->GetShapeFilter() == ShapeFilter1);
		}

		Fixture.RunPTCallback([ShapeInstanceHandle, &ShapeFilter1](const FRigidContextSimRW& Context)
			{
				const TRigidShapeInstancePtr<FRigidContextSimRW> ShapeInstancePtr = ShapeInstanceHandle.Pin(Context);
				CHECK(ShapeInstancePtr->GetShapeFilter() == ShapeFilter1);
			});
	}
} // namespace Chaos::LowLevelTest

#endif // UE_RIGIDPHYSICS_API_ENABLED
