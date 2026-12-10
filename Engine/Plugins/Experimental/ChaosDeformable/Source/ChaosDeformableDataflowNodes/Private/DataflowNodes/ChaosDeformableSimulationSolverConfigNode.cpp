// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowNodes/ChaosDeformableSimulationSolverConfigNode.h"
#include "ChaosDeformable/DeformableSolverLODProperties.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Chaos/CollectionPropertyFacade.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDeformableSimulationSolverConfigNode)


FChaosDeformableSimulationSolverConfigNode::FChaosDeformableSimulationSolverConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FChaosDeformableSimulationBaseConfigNode(InParam, InGuid)
{
	RegisterCollectionsConnections();

	// New nodes expose the per-LOD properties up front
	LODConfigs.AddDefaulted();
}

void FChaosDeformableSimulationSolverConfigNode::AddLODInvariantProperties(FPropertyHelper& PropertyHelper) const
{
	PropertyHelper.SetPropertyBool("UseGaussSeidelConstraints", bUseGaussSeidelConstraints);
	PropertyHelper.SetPropertyBool("DoQuasistatics", bDoQuasistatics);
	PropertyHelper.SetPropertyBool("AccelerateSolverUsingSOR", bAccelerateSolverUsingSOR);
	PropertyHelper.SetPropertyBool("UseGSCorotatedCodimensionalStretch", bUseGSCorotatedCodimensionalStretch);

	PropertyHelper.SetPropertyBool("UseSolverGravityOverride", bUseSolverGravityOverride);
	PropertyHelper.SetProperty("SolverGravityOverride", FVector3f(SolverGravityOverride));
	PropertyHelper.SetPropertyBool("UseFloor", bUseFloor);
	// LOD-invariant like the other GS solver knobs; also read from the LOD 0 collection by the flesh constraints
	PropertyHelper.SetProperty("OmegaSOR", OmegaSOR);
}

void FChaosDeformableSimulationSolverConfigNode::AddLODProperties(FPropertyHelper& PropertyHelper, int32 LODIndex) const
{
	using namespace UE::Chaos::Deformable;

	// The active entry targeting this LOD authors the whole block under plain base names
	for (const FChaosDeformableSolverConfigLODEntry& LODConfig : LODConfigs)
	{
		if (!LODConfig.bActive || LODConfig.LODIndex != LODIndex)
		{
			continue;
		}
		PropertyHelper.SetProperty(SolverLODProperties::NumIterationsName, LODConfig.NumIterations);
		PropertyHelper.SetProperty(SolverLODProperties::MaxNumIterationsName, LODConfig.MaxNumIterations);
		PropertyHelper.SetProperty(SolverLODProperties::NumSubstepsName, LODConfig.NumSubsteps);
		const float DynamicSubstepDeltaTimeValue = LODConfig.bEnableDynamicSubstepping ? LODConfig.DynamicSubstepDeltaTime : 0.f;
		PropertyHelper.SetProperty(SolverLODProperties::DynamicSubstepDeltaTimeName, DynamicSubstepDeltaTimeValue);
		PropertyHelper.SetPropertyBool(SolverLODProperties::EnableNumSelfCollisionSubstepsName, LODConfig.bEnableNumSelfCollisionSubsteps);
		PropertyHelper.SetProperty(SolverLODProperties::NumSelfCollisionSubstepsName, LODConfig.NumSelfCollisionSubsteps);
	}
}

int32 FChaosDeformableSimulationSolverConfigNode::GetNumAuthoredLODs() const
{
	int32 NumAuthoredLODs = 1;
	for (const FChaosDeformableSolverConfigLODEntry& LODConfig : LODConfigs)
	{
		if (LODConfig.bActive && LODConfig.LODIndex >= 0)
		{
			NumAuthoredLODs = FMath::Max(NumAuthoredLODs, LODConfig.LODIndex + 1);
		}
	}
	return NumAuthoredLODs;
}
