// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "ChaosCloth/ChaosSimulationMeshBase.h"
#include "Math/Transform.h"

namespace Chaos
{
FSimulationMeshBase::FSimulationMeshBase(const FString& InDebugName)
#if !UE_BUILD_SHIPPING
	: DebugName(InDebugName)
#endif
{
}

FSimulationMeshBase::~FSimulationMeshBase() = default;

Softs::FSolverReal FSimulationMeshBase::GetScale() const
{
	return GetComponentToWorldTransform().GetScale3D().GetMax();
}
} // namespace Chaos
