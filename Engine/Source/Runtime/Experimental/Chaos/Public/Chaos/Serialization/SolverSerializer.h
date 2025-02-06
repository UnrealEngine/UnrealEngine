// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Chaos/ImplicitFwd.h"
#include "Chaos/ParticleHandleFwd.h"
#include "Containers/Array.h"
#include "Chaos/Framework/PhysicsProxyBase.h"
#include "Chaos/Serialization/SerializedDataBuffer.h"
#include "DataWrappers/ChaosVDImplicitObjectDataWrapper.h"
#include "SolverSerializer.generated.h"

namespace Chaos
{
struct FSerializedDataBufferHandle;
}

namespace Chaos
{
class FChaosArchive;
}

struct FChaosVDParticlePairMidPhase;
struct FChaosVDCharacterGroundConstraint;
struct FChaosVDCharacterGroundConstraintDataDataWrapper;
struct FChaosVDJointConstraint;
struct FChaosVDParticleDataWrapper;

using FSerializedImplicitObject = FChaosVDImplicitObjectDataWrapper<Chaos::FImplicitObjectPtr, Chaos::FChaosArchive>;

/**
 * Structure holding the serialized state of a rigid solver
 * Used to save it to disk or to re-hydrate a new solver instance
 */
USTRUCT()
struct UE_INTERNAL FSerializedSolverScene
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FChaosVDParticleDataWrapper> ParticleData;
	UPROPERTY()
	TArray<FChaosVDJointConstraint> JointConstraintData;
	UPROPERTY()
	TArray<FChaosVDCharacterGroundConstraint> CharacterGroundConstraintData;
	UPROPERTY()
	TArray<FChaosVDParticlePairMidPhase> CollisionMidPhaseData;

	TArray<FSerializedImplicitObject> ImplicitObjectData;
};

namespace Chaos
{
	class FPBDJointConstraintHandle;
	class FConstraintHandle;
	class FPBDRigidsSolver;

	typedef TUniquePtr<FSerializedDataBuffer> FSerializedDataBufferPtr;

	/* Object capable of serializing total or partially a rigid solver instance **/
	class FSolverSerializer
	{
	public:
		FSolverSerializer(FPBDRigidsSolver* InSolver);

		void SerializeToBuffer(FSerializedDataBuffer& OutSerializedData);
		void PopulateFromSerializedBuffer(const FSerializedDataBuffer& InSerializedData);

		CHAOS_API void SerializeParticleStateToBuffer(FGeometryParticleHandle* InParticleHandle, FSerializedDataBuffer& OutSerializedData);
		CHAOS_API void SerializeConstraintStateToBuffer(FConstraintHandle* ConstraintHandlePtr, FSerializedDataBuffer& OutSerializedData);

		void ApplySerializedStateToParticle(FGeometryParticleHandle* InParticleHandle, FSerializedDataBuffer& InSerializedData);
		void ApplySerializedStateToParticle(FGeometryParticleHandle* InParticleHandle, const FChaosVDParticleDataWrapper& InParticleState);

		void ApplySerializedStateToJointConstraint(FPBDJointConstraintHandle* ConstraintHandlePtr, FSerializedDataBuffer& InSerializedData);

		CHAOS_API void PushPendingSerializedStateForProxy(IPhysicsProxyBase* Proxy, FSerializedDataBufferPtr&& InState);
		CHAOS_API FSerializedDataBufferPtr PopPendingSerializedStateForProxy(IPhysicsProxyBase* Proxy);


	private:
		FPBDRigidsSolver* SolverInstance;
		TMap<IPhysicsProxyBase*, FSerializedDataBufferPtr> PendingMigratedPhysicsStateByProxy;
	};
}

