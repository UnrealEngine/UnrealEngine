// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowNodes/ChaosDeformableSimulationFleshConfigNode.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Chaos/CollectionPropertyFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDeformableSimulationFleshConfigNode)


FChaosDeformableSimulationFleshConfigNode::FChaosDeformableSimulationFleshConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FChaosClothAssetSimulationBaseConfigNode(InParam, InGuid)
{
	RegisterCollectionConnections();
}

void FChaosDeformableSimulationFleshConfigNode::AddProperties(FPropertyHelper& PropertyHelper) const
{
	// Lower the tetrahedral model enum to the solver's bool properties; fixed when the constraints are created, so not animatable
	constexpr ECollectionPropertyFlags NotAnimatable = ECollectionPropertyFlags::None;
	PropertyHelper.SetPropertyBool("UseGSNeohookean", TetrahedralModel == EDeformableTetrahedralModel::Neohookean, {}, NotAnimatable);
	PropertyHelper.SetPropertyBool("DoBlended", TetrahedralModel == EDeformableTetrahedralModel::BlendedCorotated, {}, NotAnimatable);
	PropertyHelper.SetProperty("BlendedZeta", BlendedZeta, {}, NotAnimatable);

	// Lower the base-mode enum to the solver's two independent bool properties; the curve override layers on top of either.
	PropertyHelper.SetPropertyBool(TEXT("DoLengthBasedMuscleActivation"), SolverMuscleActivation.GetDoLengthBasedMuscleActivation());
	PropertyHelper.SetPropertyBool(TEXT("DoInverseMuscleActivation"), SolverMuscleActivation.GetDoInverseMuscleActivation());
	PropertyHelper.SetPropertyBool(TEXT("OverrideMuscleActivationWithAnimatedCurves"), SolverMuscleActivation.bOverrideMuscleActivationWithAnimatedCurves);
	PropertyHelper.SetPropertyBool(TEXT("ClampInverseActivationToOne"), SolverMuscleActivation.bClampInverseActivationToOne);
}
