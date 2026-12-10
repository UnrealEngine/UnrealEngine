// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSoftBodyConstraints.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"
#include "Chaos/PBDSoftBodyCollisionConstraint.h"
#include "Chaos/SoftsExternalForces.h"
#include "HAL/IConsoleManager.h"

namespace Chaos
{
void FDeformableSoftBodyConstraints::UpdateFromSolver(const Softs::FSolverVec3& SolverGravity, bool bPerClothGravityOverrideEnabled,
	const Softs::FSolverVec3& FictitiousAngularVelocity, const Softs::FSolverVec3& ReferenceSpaceLocation,
	const Softs::FSolverVec3& SolverWindVelocity, const Softs::FSolverReal LegacyWindAdaptation)
{
	if (ExternalForces)
	{
		static IConsoleVariable* const GravityMultiplierVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("p.ChaosCloth.GravityMultiplier"));
		const float GravityMultiplier = GravityMultiplierVariable ? GravityMultiplierVariable->GetFloat() : 1.f;
		ExternalForces->SetWorldGravityMultiplier((Softs::FSolverReal)GravityMultiplier);
		ExternalForces->SetSolverGravityProperties(SolverGravity, bPerClothGravityOverrideEnabled);
		ExternalForces->SetFictitiousForcesData(FictitiousAngularVelocity, ReferenceSpaceLocation);
		ExternalForces->SetSolverWind(SolverWindVelocity, LegacyWindAdaptation);

		// Refresh the GS baked gravity each frame so SolverGravityOverride reaches the quasistatic GS solve.
		if (GSMainConstraint)
		{
			GSMainConstraint->ResetExternalAcceleration();
			GSMainConstraint->AddExternalAcceleration(ExternalForces->GetGravity());
		}
	}
}

void FDeformableSoftBodyConstraints::ApplyCollisionConstraint(
	Softs::FSolverParticlesRange& Particles,
	const Softs::FSolverReal Dt,
	const TArray<Softs::FSolverCollisionParticlesRange>& CollisionParticles)
{
	if (!Evolution)
	{
		return;
	}

	const Softs::FDeformableEvolutionGroupContext& Context = Evolution->GetGroupContextForSoftBody(Particles.GetRangeId());
	if (Context.NumPBDIterations == 1)
	{
		// When only doing one PBDIteration, there's no need for planar constraints.
		CollisionConstraint->Apply(Particles, Dt, CollisionParticles);
	}
	else
	{
		CollisionConstraint->ApplyWithPlanarConstraints(Particles, Dt, CollisionParticles, Context.CurrentPBDIteration == 0);
	}
}

void FDeformableSoftBodyConstraints::CreateExternalForces(
	const Softs::FCollectionPropertyConstFacade& ConfigProperties,
	const TMap<FString, TConstArrayView<FRealSingle>>& WeightMaps)
{
	if (Evolution)
	{
		// Always create external forces
		check(Normals);
		ExternalForces = MakeShared<Softs::FExternalForces>(
			Evolution->GetSoftBodyParticlesRange(ParticleRangeId),
			*Normals,
			WeightMaps,
			ConfigProperties
			);
	}
}
}  // End namespace Chaos
