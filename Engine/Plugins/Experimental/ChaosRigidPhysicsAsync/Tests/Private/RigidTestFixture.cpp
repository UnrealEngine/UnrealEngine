// Copyright Epic Games, Inc. All Rights Reserved.
#include "RigidTestFixture.h"

#include "Chaos/LowLevelTest/ChaosTestHarness.h"
#include "Chaos/LowLevelTest/ChaosTestScene.h"

#if UE_RIGIDPHYSICS_API_ENABLED

#include "ChaosRigidPhysicsAsync/RigidFactoryAsync.h"
#include "ChaosRigidPhysicsAsync/RigidBodyAsync.h"
#include "ChaosRigidPhysicsAsync/RigidGeometryCollectionAsync.h"
#include "ChaosRigidPhysicsAsync/RigidSceneAsync.h"

#include "RigidPhysics/RigidBody.h"
#include "RigidPhysics/RigidContext.h"
#include "RigidPhysics/RigidShapeInstance.h"
#include "TestSceneModifier.h"
#include "RigidTestUtils.h"

namespace Chaos::LowLevelTest
{
	using namespace Chaos;
	using namespace Chaos::Rigids::Async;
	using namespace UE::Physics;
	
	FRigidTestFixture::FRigidTestFixture()
	{
		SceneHandle = Factory.CreateScene(FRigidDebugName::Make(TEXT("Main")), &SceneSettings);
	}

	FRigidTestFixture::~FRigidTestFixture()
	{
		if (FRigidContextGameRW Context = SceneHandle.LockRW())
		{
			for (FJointConstraintHandle& JointHandle : JointHandles)
			{
				Context->DestroyJointConstraint(JointHandle.Pin(Context));
			}
			for (FRigidBodyHandle& BodyHandle : BodyHandles)
			{
				Context->DestroyBody(BodyHandle.Pin(Context));
			}
			for (FRigidGeometryCollectionHandle& GCHandle : GeometryCollectionHandles)
			{
				Context->DestroyGeometryCollection(GCHandle.Pin(Context));
			}
		}
		Factory.DestroyScene(SceneHandle);
	}

	void FRigidTestFixture::AutoCleanup(FJointConstraintHandle Handle)
	{
		JointHandles.Add(Handle);
	}

	void FRigidTestFixture::AutoCleanup(FRigidBodyHandle Handle)
	{
		BodyHandles.Add(Handle);
	}

	void FRigidTestFixture::AutoCleanup(FRigidGeometryCollectionHandle Handle)
	{
		GeometryCollectionHandles.Add(Handle);
	}

	void FRigidTestFixture::RunPTCallback(TFunction<void(const FRigidContextSimRW&)> Callback, float Dt, int32 Iterations)
	{
		FTestRigidSceneModifier SceneModifier;
		SceneModifier.PreTickFunc = Callback;

		if (FRigidContextGameRW Context = SceneHandle.LockRW())
		{
			Context->RegisterModifier(&SceneModifier);
			for (int32 I = 0; I < Iterations; ++I)
			{
				Context->Tick(Dt);
			}
			Context->UnregisterModifier(&SceneModifier);
		}
	}
} // namespace Chaos::LowLevelTest

#endif
