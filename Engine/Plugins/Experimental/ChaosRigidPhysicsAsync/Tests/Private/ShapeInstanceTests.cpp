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
	void CheckGeometryTransform(const FTransform3f& Expected, const FTransform3f& Actual)
	{
		// TODO: The Catch2 StringMaker isn't working correctly for FVector3f for some reason. Manually casting to Chaos::FVec3f for now...
		CHECK_THAT(Chaos::FVec3f(Expected.GetLocation()), Catch::ApproxEq(Chaos::FVec3f(Actual.GetLocation())));
		CHECK_THAT(Expected.GetRotation(), Catch::ApproxEq(Actual.GetRotation()));
		CHECK_THAT(Chaos::FVec3f(Expected.GetScale3D()), Catch::ApproxEq(Chaos::FVec3f(Actual.GetScale3D())));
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
			CHECK(ExpectedGeometry == ActualGeometry);
			// Visit the actual geometry type so we can control how we check the transform.
			// Some types don't have a unique transform, so instead we have to test the "pose" of the transform.
			ActualGeometry.Visit([&ExpectedTransform, &ActualTransform]<typename GeometryType>(const GeometryType& ActualGeometry)
			{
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
