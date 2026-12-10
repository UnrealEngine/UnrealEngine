// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/ChaosDeformableConstraintsBase.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "ChaosUnifiedDeformableSolver/DeformableEvolution.h"

namespace Chaos
{
void FDeformableConstraintsBase::InitializeStaticColor()
{
	if (GSMainConstraint && Evolution)
	{
		GSMainConstraint->InitStaticColor(Evolution->GetSoftBodyParticlesRange(ParticleRangeId));
	}
}

bool FDeformableConstraintsBase::GetUseGSRules(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties)
{
	return Softs::FGaussSeidelMainConstraints::GetUseGaussSeidelConstraints(DeformableCollectionProperties,
		Softs::DeformableEvolutionDefault::bUseGaussSeidelConstraints);
}
bool FDeformableConstraintsBase::GetUseSOR(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties)
{
	return Softs::FGaussSeidelMainConstraints::GetAccelerateSolverUsingSOR(DeformableCollectionProperties,
		Softs::FGaussSeidelMainConstraints::DefaultAccelerateSolverUsingSOR);
}
bool FDeformableConstraintsBase::GetDoQuasistatics(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties)
{
	return Softs::FGaussSeidelMainConstraints::GetDoQuasistatics(DeformableCollectionProperties,
		Softs::DeformableEvolutionDefault::bDoQuasistatics);
}
float FDeformableConstraintsBase::GetOmegaSOR(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties)
{
	return Softs::FGaussSeidelMainConstraints::GetOmegaSOR(DeformableCollectionProperties,
		Softs::FGaussSeidelMainConstraints::DefaultOmegaSOR);
}
bool FDeformableConstraintsBase::GetUseGSNeohookean(const Softs::FCollectionPropertyConstFacade& Properties)
{
	return Softs::FGaussSeidelMainConstraints::GetUseGSNeohookean(Properties,
		Softs::FGaussSeidelMainConstraints::DefaultUseGSNeohookean);
}
bool FDeformableConstraintsBase::GetDoBlended(const Softs::FCollectionPropertyConstFacade& Properties)
{
	return Softs::FUnifiedDeformableSolver::GetDoBlended(Properties, false);
}
float FDeformableConstraintsBase::GetBlendedZeta(const Softs::FCollectionPropertyConstFacade& Properties)
{
	return Softs::FUnifiedDeformableSolver::GetBlendedZeta(Properties, 0.f);
}
bool FDeformableConstraintsBase::GetUseGSCorotatedCodimensionalStretch(const Softs::FCollectionPropertyConstFacade& DeformableCollectionProperties)
{
	return Softs::FGaussSeidelMainConstraints::GetUseGSCorotatedCodimensionalStretch(DeformableCollectionProperties,
		Softs::FGaussSeidelMainConstraints::DefaultUseGSCorotatedCodimensionalStretch);
}
// TODO: replace literal `false` with FUnifiedDeformableSolver::Default* constants once added.
bool FDeformableConstraintsBase::GetDoLengthBasedMuscleActivation(const Softs::FCollectionPropertyConstFacade& Properties)
{
	return Softs::FUnifiedDeformableSolver::GetDoLengthBasedMuscleActivation(Properties, false);
}
bool FDeformableConstraintsBase::GetOverrideMuscleActivationWithAnimatedCurves(const Softs::FCollectionPropertyConstFacade& Properties)
{
	return Softs::FUnifiedDeformableSolver::GetOverrideMuscleActivationWithAnimatedCurves(Properties, false);
}
bool FDeformableConstraintsBase::GetDoInverseMuscleActivation(const Softs::FCollectionPropertyConstFacade& Properties)
{
	return Softs::FUnifiedDeformableSolver::GetDoInverseMuscleActivation(Properties, false);
}
bool FDeformableConstraintsBase::GetClampInverseActivationToOne(const Softs::FCollectionPropertyConstFacade& Properties)
{
	// Default true: enforce the biomechanical [0,1] activation range unless explicitly relaxed to [0,inf).
	return Softs::FUnifiedDeformableSolver::GetClampInverseActivationToOne(Properties, true);
}
}  // End namespace Chaos
