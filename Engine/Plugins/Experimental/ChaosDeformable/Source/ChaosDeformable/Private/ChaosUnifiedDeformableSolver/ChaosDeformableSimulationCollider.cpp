// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationCollider.h"
#include "ChaosCloth/ChaosClothingSimulationColliderImpl.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationBase.h"
#include "ChaosCloth/ChaosClothingSimulationMesh.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"

namespace Chaos
{
	template class CHAOSDEFORMABLE_API TSimulationCollider<Softs::FUnifiedDeformableSolver, FDeformableSimulationBase>;
} // namespace Chaos
