// Copyright Epic Games, Inc. All Rights Reserved.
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
