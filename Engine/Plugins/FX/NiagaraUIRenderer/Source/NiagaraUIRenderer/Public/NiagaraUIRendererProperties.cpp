// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraUIRendererProperties.h"

FNiagaraRenderer* UNiagaraUIRendererProperties::CreateEmitterRenderer(ERHIFeatureLevel::Type /*FeatureLevel*/, const FNiagaraEmitterInstance* /*Emitter*/, const FNiagaraSystemInstanceController& /*InController*/)
{
	return nullptr;
}

FNiagaraBoundsCalculator* UNiagaraUIRendererProperties::CreateBoundsCalculator()
{
	return nullptr;
}

bool UNiagaraUIRendererProperties::IsSimTargetSupported(ENiagaraSimTarget InSimTarget) const
{
	return InSimTarget == ENiagaraSimTarget::CPUSim;
}
