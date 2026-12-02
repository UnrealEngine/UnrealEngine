// Copyright Epic Games, Inc. All Rights Reserved.
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCollider.h"
#include "ChaosCloth/ChaosClothingSimulationColliderImpl.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationBase.h"
#include "ChaosCloth/ChaosClothingSimulationMesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"

namespace Chaos
{
	template class CHAOSDEFORMABLE_API TSimulationCollider<Softs::FUnifiedDeformableSolver, FDeformableSimulationBase>;
} // namespace Chaos
