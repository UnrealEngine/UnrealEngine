// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "ChaosCloth/ChaosClothingSimulationCollider.h"

namespace Chaos
{
	namespace Softs
	{
		class FUnifiedDeformableSolver;
	}
	class FDeformableSimulationBase;

#if !UE_MERGED_MODULES
#if PLATFORM_COMPILER_CLANG
	extern template class CHAOSDEFORMABLE_API TSimulationCollider<Softs::FUnifiedDeformableSolver, FDeformableSimulationBase>;
#else
	extern template class TSimulationCollider<Softs::FUnifiedDeformableSolver, FDeformableSimulationBase>;
#endif
#endif

	// Collider simulation node for the unified deformable solver
	class FDeformableSimulationCollider final : public TSimulationCollider<Softs::FUnifiedDeformableSolver, FDeformableSimulationBase>
	{
	public:
		using TSimulationCollider::TSimulationCollider;
	};
} // namespace Chaos
