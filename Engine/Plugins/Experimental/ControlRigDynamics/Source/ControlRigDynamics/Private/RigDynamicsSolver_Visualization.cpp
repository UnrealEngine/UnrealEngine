// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigDynamicsSolver.h"

#include "Engine/Engine.h"

#include "Materials/MaterialInstanceDynamic.h"

#include "Math/Color.h"

namespace RigDynamicsSolverDraw
{
	const FLinearColor SimulatedParticleColor = FColor::Yellow;
	const FLinearColor KinematicParticleColor = FColor::Blue;
	const FLinearColor ColliderColor = FColor::Red;
}

//======================================================================================================================
void FRigDynamicsSolver::Draw(
	FRigVMDrawInterface*                     DI,
	const URigHierarchy&                     Hierarchy,
	const UWorld*                            DebugWorld,
	const FRigDynamicsVisualizationSettings& VisualizationSettings) const
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_RigDynamics_Draw);

	if (!DI)
	{
		return;
	}

	// Draw colliders at their current positions, converting from simulation space to component space
	if (VisualizationSettings.bShowColliders)
	{
		for (const RigParticleSimulation::FCollider& Collider : SimulationState.Colliders)
		{
			for (const RigParticleSimulation::FPlaneCollider& PlaneCollider : Collider.PlaneColliders)
			{
				if (GEngine && GEngine->ConstraintLimitMaterialPrismatic)
				{
					DI->DrawPlane(
						SimulationSpaceState.ConvertSimSpaceTransformToComponentSpace(PlaneCollider.TM * Collider.TM),
						FVector2D(PlaneCollider.Extents * 0.5f),
						RigDynamicsSolverDraw::ColliderColor,
						true,
						RigDynamicsSolverDraw::ColliderColor,
						GEngine->ConstraintLimitMaterialPrismatic->GetRenderProxy());
				}
			}
			for (const RigParticleSimulation::FBoxCollider& BoxCollider : Collider.BoxColliders)
			{
				DI->DrawBox(
					SimulationSpaceState.ConvertSimSpaceTransformToComponentSpace(BoxCollider.TM * Collider.TM),
					FTransform(FQuat::Identity, FVector::ZeroVector, FVector(BoxCollider.Extents)),
					RigDynamicsSolverDraw::ColliderColor,
					VisualizationSettings.LineThickness);
			}
			for (const RigParticleSimulation::FCapsuleCollider& CapsuleCollider : Collider.CapsuleColliders)
			{
				const FTransform ShapeTM =
					SimulationSpaceState.ConvertSimSpaceTransformToComponentSpace(CapsuleCollider.TM * Collider.TM);
				if (CapsuleCollider.Length < KINDA_SMALL_NUMBER)
				{
					DI->DrawSphere(ShapeTM, FTransform(), CapsuleCollider.Radius,
						RigDynamicsSolverDraw::ColliderColor,
						VisualizationSettings.LineThickness,
						VisualizationSettings.ShapeDetail);
				}
				else
				{
					DI->DrawCapsule(ShapeTM, FTransform(), CapsuleCollider.Radius, CapsuleCollider.Length,
						RigDynamicsSolverDraw::ColliderColor,
						VisualizationSettings.LineThickness,
						VisualizationSettings.ShapeDetail);
				}
			}
		}
	}

	if (VisualizationSettings.bShowParticles)
	{
		for (int32 Index = 0; Index != SimulationState.Particles.Num(); ++Index)
		{
			const RigParticleSimulation::FParticle& Particle = SimulationState.Particles[Index];
			const RigParticleSimulation::FParticleCollider& ParticleCollider = SimulationState.ParticleColliders[Index];

			FTransform ParticleComponentTM = Hierarchy.GetGlobalTransform(ParticleOwnerComponents[Index].GetElementKey());
			ParticleComponentTM.SetTranslation(
				SimulationSpaceState.ConvertSimSpacePositionToComponentSpace(FVector(Particle.Position)));
			DI->DrawSphere(
				ParticleComponentTM,
				FTransform(),			
				ParticleCollider.Radius,
				Particle.InvMass != 0.0f
				? RigDynamicsSolverDraw::SimulatedParticleColor
				: RigDynamicsSolverDraw::KinematicParticleColor,
				VisualizationSettings.LineThickness,
				VisualizationSettings.ShapeDetail);
		}
	}

}

