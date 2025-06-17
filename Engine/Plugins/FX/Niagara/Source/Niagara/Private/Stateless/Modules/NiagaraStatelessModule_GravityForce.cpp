// Copyright Epic Games, Inc. All Rights Reserved.

#include "Stateless/Modules/NiagaraStatelessModule_GravityForce.h"

#include "Stateless/NiagaraStatelessEmitterDataBuildContext.h"
#include "Stateless/Modules/NiagaraStatelessModuleCommon.h"

void UNiagaraStatelessModule_GravityForce::BuildEmitterData(const FNiagaraStatelessEmitterDataBuildContext& BuildContext) const
{
	if (!IsModuleEnabled())
	{
		return;
	}
	const FNiagaraStatelessRangeVector3 GravityRange = GravityDistribution.CalculateRange(GetDefaultValue());

	NiagaraStateless::FPhysicsBuildData& PhysicsBuildData = BuildContext.GetTransientBuildData<NiagaraStateless::FPhysicsBuildData>();
	PhysicsBuildData.GravityRange.Min = GravityRange.Min;
	PhysicsBuildData.GravityRange.Max = GravityRange.Max;
}
