// Copyright Epic Games, Inc. All Rights Reserved.
#include "ChaosRigidPhysicsAsync/RigidBodyContainerAsync.h"

#include "ChaosRigidPhysicsAsync/RigidBodyAsync.h"
#include "ChaosRigidPhysicsAsync/RigidSceneAsync.h"
#include "RigidPhysics/RigidScene.h"

#if UE_RIGIDPHYSICS_API_ENABLED

namespace Chaos::Rigids::Async
{
	UE_RIGIDPHYSICS_RIGIDTYPED_IMPL(FRigidBodyPoolAsyncGT, UE::Physics::IRigidBodyContainer);

	FRigidBodyPoolAsyncGT::FRigidBodyPoolAsyncGT(FRigidSceneAsyncGT* InScene, const UE::Physics::FRigidDebugName& InName)
		: FRigidBodyContainer()
		, Name(InName)
		, BodyContainerId()
		, Scene(InScene)
		, BodyPool(10)
	{
	}

	FRigidBodyPoolAsyncGT::~FRigidBodyPoolAsyncGT()
	{
		UE_RIGIDPHYSICS_CHECK(GetBodyRegistry()->IsEmpty());
		UE_RIGIDPHYSICS_CHECK(BodyPool.GetNumAllocated() == 0);
	}

	void FRigidBodyPoolAsyncGT::CheckIsLocked() const
	{

	}

	UE::Physics::FRigidBodyContainerHandle FRigidBodyPoolAsyncGT::GetHandle() const
	{
		using namespace UE::Physics;
		return FRigidBodyContainerHandle(Scene->GetHandle(), BodyContainerId);
	}

	void FRigidBodyPoolAsyncGT::SetId(const UE::Physics::FRigidObjectId& InId)
	{
		BodyContainerId = InId;
	}

	FRigidSceneAsyncGT* FRigidBodyPoolAsyncGT::GetScene() const
	{
		return Scene;
	}

	int32 FRigidBodyPoolAsyncGT::GetNumBodies() const
	{
		CheckIsLocked();

		return GetBodyRegistry()->GetNumObjects();
	}

	FRigidBodyAsyncGT* FRigidBodyPoolAsyncGT::CreateBody(const UE::Physics::FRigidDebugName& InName, UE::Physics::ERigidMovementType InMovementType)
	{
		using namespace UE::Physics;

		FRigidBodyAsyncGT* Body = BodyPool.Alloc(this, InName, InMovementType);

		FRigidObjectId BodyId = GetBodyRegistry()->AddObject(Body);

		Body->SetId(BodyId);
		
		return Body;
	}

	void FRigidBodyPoolAsyncGT::DestroyBody(UE::Physics::IRigidBody* InBody)
	{
		using namespace UE::Physics;
		CheckIsLocked();
		UE_RIGIDPHYSICS_CHECK(InBody != nullptr);
		UE_RIGIDPHYSICS_CHECK(GetBodyRegistry()->FindObject(InBody->GetHandle().GetId()) == InBody);

		InBody->Deactivate();

		GetBodyRegistry()->RemoveObject(InBody->GetHandle().GetId());

		if (FRigidBodyAsyncGT* Body = InBody->AsAChecked<FRigidBodyAsyncGT>())
		{
			BodyPool.Free(Body);
		}
	}

}

namespace Chaos::Rigids::Async
{
	UE_RIGIDPHYSICS_RIGIDTYPED_IMPL(FRigidBodyPoolAsyncPT, UE::Physics::IRigidBodyContainer);

	FRigidBodyPoolAsyncPT::FRigidBodyPoolAsyncPT(const UE::Physics::FRigidDebugName& InName, const UE::Physics::FRigidBodyContainerHandle& InContainerHandle)
		: IRigidBodyContainer()
		, Handle(InContainerHandle)
		, BodyPool(1000, 0)
		, IdToBodyMap()
	{
	}

	FRigidBodyPoolAsyncPT::~FRigidBodyPoolAsyncPT()
	{
		// All bodies should have been destroyed before the pool is destroyed
		check(BodyPool.GetNumAllocated() == 0);
		check(IdToBodyMap.IsEmpty());
	}

	UE::Physics::FRigidBodyContainerHandle FRigidBodyPoolAsyncPT::GetHandle() const
	{
		return Handle;
	}

	int32 FRigidBodyPoolAsyncPT::GetNumBodies() const
	{
		return IdToBodyMap.Num();
	}

	FRigidBodyAsyncPT* FRigidBodyPoolAsyncPT::GetBody(const UE::Physics::FRigidObjectId& InBodyId) const
	{
		if (FRigidBodyAsyncPT*const* PBody = IdToBodyMap.Find(InBodyId))
		{
			return *PBody;
		}
		return nullptr;
	}

	void FRigidBodyPoolAsyncPT::CreateBodyPT(const UE::Physics::FRigidBodyHandle& InBodyHandle, FSingleParticlePhysicsProxy* InProxy)
	{
		UE_RIGIDPHYSICS_CHECK(GetBody(InBodyHandle.GetId()) == nullptr);

		FRigidBodyAsyncPT* Body = BodyPool.Alloc(InBodyHandle, InProxy);
		IdToBodyMap.Add(InBodyHandle.GetId(), Body);
	}

	void FRigidBodyPoolAsyncPT::DestroyBodyPT(const UE::Physics::FRigidBodyHandle& InBodyHandle)
	{
		if (FRigidBodyAsyncPT* Body = GetBody(InBodyHandle.GetId()))
		{
			IdToBodyMap.Remove(InBodyHandle.GetId());
			BodyPool.Free(Body);
		}
	}
}

#endif // UE_RIGIDPHYSICS_API_ENABLED