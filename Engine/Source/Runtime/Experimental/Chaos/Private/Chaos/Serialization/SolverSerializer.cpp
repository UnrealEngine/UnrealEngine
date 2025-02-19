// Copyright Epic Games, Inc. All Rights Reserved.

#include "Chaos/Serialization/SolverSerializer.h"

#include "PBDRigidsSolver.h"
#include "Chaos/PBDJointConstraints.h"
#include "Chaos/Character/CharacterGroundConstraintContainer.h"
#include "Chaos/Serialization/SerializationUtils.h"
#include "Chaos/Serialization/SerializedDataBuffer.h"
#include "ChaosVisualDebugger/ChaosVDDataWrapperUtils.h"
#include "DataWrappers/ChaosVDCharacterGroundConstraintDataWrappers.h"
#include "DataWrappers/ChaosVDJointDataWrappers.h"
#include "Serialization/MemoryReader.h"

namespace Chaos
{
	FSolverSerializer::FSolverSerializer(FPBDRigidsSolver* InSolver) : SolverInstance(InSolver)
	{
	}

	void FSolverSerializer::SerializeToBuffer(FSerializedDataBuffer& OutSerializedData)
	{
		//TODO: Implement
	}

	void FSolverSerializer::PopulateFromSerializedBuffer(const FSerializedDataBuffer& InSerializedData)
	{
		//TODO: Implement
	}

	void FSolverSerializer::SerializeParticleStateToBuffer(FGeometryParticleHandle* InParticleHandle, FSerializedDataBuffer& OutSerializedData)
	{
		using namespace Chaos::Serialization::Private;

		if (!ensure(InParticleHandle))
		{
			UE_LOG(LogChaos, Warning, TEXT("[%hs]: Failed to serialize particle | Invalid Handle"), __func__);
			return;
		}

		// This allows us to serialize multiple particles in a single buffer, if the provided buffer was already used
		constexpr bool bSetOffset = true;
		constexpr bool bIsPersistent = false;

		FMemoryWriter MemWriter(OutSerializedData.GetDataAsByteArrayRef(), bIsPersistent, bSetOffset);
		MemWriter.SetShouldSkipUpdateCustomVersion(true);

		// TODO: Handle Geometry and shape data serialization for the case that need it
		FChaosVDParticleDataWrapper ParticleDataWrapper = FChaosVDDataWrapperUtils::BuildParticleDataWrapperFromParticle(InParticleHandle);

		FastStructSerialize(MemWriter, &ParticleDataWrapper);
	}

	void FSolverSerializer::SerializeConstraintStateToBuffer(FConstraintHandle* ConstraintHandlePtr, FSerializedDataBuffer& OutSerializedData)
	{
		using namespace Chaos::Serialization::Private;

		if (!ensure(ConstraintHandlePtr))
		{
			UE_LOG(LogChaos, Warning, TEXT("[%hs]: Failed to serialize constraint | Invalid Handle"), __func__);
			return;
		}

		// This allows us to serialize multiple particles in a single buffer, if the provided buffer was already used
		constexpr bool bSetOffset = true;
		constexpr bool bIsPersistent = false;

		FMemoryWriter MemWriter(OutSerializedData.GetDataAsByteArrayRef(), bIsPersistent, bSetOffset);
		MemWriter.SetShouldSkipUpdateCustomVersion(true);
			
		if (ConstraintHandlePtr->GetType().IsA(FPBDJointConstraintHandle::StaticType()))
		{
			const FPBDJointConstraintHandle* AsJointHandle = static_cast<FPBDJointConstraintHandle*>(ConstraintHandlePtr);	
			FChaosVDJointConstraint JointData = FChaosVDDataWrapperUtils::BuildJointDataWrapper(AsJointHandle);

			FastStructSerialize(MemWriter, &JointData);
		}
		else if (ConstraintHandlePtr->GetType().IsA(FCharacterGroundConstraintHandle::StaticType()))
		{
			const FCharacterGroundConstraintHandle* AsCharacterGroundHandle = static_cast<FCharacterGroundConstraintHandle*>(ConstraintHandlePtr);
			FChaosVDCharacterGroundConstraint CharacterGroundConstraintData = FChaosVDDataWrapperUtils::BuildCharacterGroundConstraintDataWrapper(AsCharacterGroundHandle);
			
			FastStructSerialize(MemWriter, &CharacterGroundConstraintData);
		}
	}

	void FSolverSerializer::ApplySerializedStateToParticle(FGeometryParticleHandle* InParticleHandle, FSerializedDataBuffer& InSerializedData)
	{
		using namespace Chaos::Serialization::Private;
		if (!ensure(!InSerializedData.GetDataAsByteArrayRef().IsEmpty()))
		{
			return;
		}

		FMemoryReader MemReader(InSerializedData.GetDataAsByteArrayRef());
		MemReader.SetShouldSkipUpdateCustomVersion(true);
		
		FChaosVDParticleDataWrapper ParticleDataWrapper;

		FastStructSerialize(MemReader, &ParticleDataWrapper);

		ApplySerializedStateToParticle(InParticleHandle, ParticleDataWrapper);
	}

	void FSolverSerializer::ApplySerializedStateToParticle(FGeometryParticleHandle* InParticleHandle, const FChaosVDParticleDataWrapper& InParticleState)
	{
		if (!ensure(InParticleHandle->Type == static_cast<EParticleType>(InParticleState.Type)))
		{
			return;
		}
		
		FPBDRigidsEvolutionGBF& Evolution = *SolverInstance->GetEvolution();

		constexpr bool bIsTeleport = true;
		constexpr bool bWakeUp = false;
		Evolution.SetParticleTransform(InParticleHandle, InParticleState.ParticlePositionRotation.MX, InParticleState.ParticlePositionRotation.MR, bIsTeleport, bWakeUp);

		if (InParticleState.Type == EChaosVDParticleType::Static)
		{
			const FVec3 BoundsExpansion = FVec3(0);
			InParticleHandle->UpdateWorldSpaceState(InParticleHandle->GetTransformXR(), BoundsExpansion);
		}

		Evolution.SetParticleVelocities(InParticleHandle, InParticleState.ParticleVelocities.MV, InParticleState.ParticleVelocities.MW);

		if (TPBDRigidParticleHandleImp<FReal, 3, true>* RigidParticle = InParticleHandle->CastToRigidParticle())
		{
			InParticleState.ParticleDynamics.CopyTo(*RigidParticle);
			InParticleState.ParticleMassProps.CopyTo(*RigidParticle);
			InParticleState.ParticleDynamicsMisc.CopyTo<TPBDRigidParticleHandleImp<FReal, 3, true>, FRigidParticleControlFlags, EObjectStateType, ESleepType>(*RigidParticle);

			// Make sure the particle ends up in the correct SoA view
			Evolution.SetParticleObjectState(RigidParticle, RigidParticle->ObjectState());
			Evolution.SetParticleSleepType(RigidParticle, RigidParticle->SleepType());
		}

		if (TPBDRigidClusteredParticleHandleImp<FReal, 3, true>* ClusteredParticle = InParticleHandle->CastToClustered())
		{
			InParticleState.ParticleCluster.CopyTo(*ClusteredParticle);
		}

		if (InParticleState.ParticleDynamicsMisc.bDisabled)
		{
			Evolution.DisableParticle(InParticleHandle);
		}
		else
		{
			Evolution.EnableParticle(InParticleHandle);
		}
	}

	void FSolverSerializer::ApplySerializedStateToJointConstraint(Chaos::FPBDJointConstraintHandle* ConstraintHandlePtr, FSerializedDataBuffer& InSerializedData)
	{
		using namespace Chaos::Serialization::Private;

		if (!ConstraintHandlePtr)
		{
			return;
		}

		FMemoryReader Reader(InSerializedData.GetDataAsByteArrayRef());
		Reader.SetShouldSkipUpdateCustomVersion(true);
		FChaosVDJointConstraint JointData;
		FastStructSerialize(Reader, &JointData);
	
		FChaosVDDataWrapperUtils::ApplyJointDataWrapperToHandle(ConstraintHandlePtr, JointData);	
	}

	void FSolverSerializer::PushPendingSerializedStateForProxy(IPhysicsProxyBase* Proxy, FSerializedDataBufferPtr&& InState)
	{
		PendingMigratedPhysicsStateByProxy.Emplace(Proxy, MoveTemp(InState));
	}

	FSerializedDataBufferPtr FSolverSerializer::PopPendingSerializedStateForProxy(IPhysicsProxyBase* Proxy)
	{
		if (PendingMigratedPhysicsStateByProxy.IsEmpty())
		{
			return nullptr;
		}

		FSerializedDataBufferPtr FoundBufferRef = nullptr;
		PendingMigratedPhysicsStateByProxy.RemoveAndCopyValue(Proxy, FoundBufferRef);
		return MoveTemp(FoundBufferRef);
	}
}