// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraEventHandlerHandle.h"

#include "NiagaraEmitter.h"
#include "NiagaraScript.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraEventHandlerHandle)

FNiagaraEventHandlerHandle::FNiagaraEventHandlerHandle(UNiagaraScript& InScript)
{
	if (InScript.GetUsage() != ENiagaraScriptUsage::ParticleEventScript)
	{
		return;
	}

	const FVersionedNiagaraEmitter OwningEmitter = InScript.GetOuterEmitter();
	const FVersionedNiagaraEmitterData* EmitterData = OwningEmitter.GetEmitterData();
	if (EmitterData == nullptr || !EmitterData->GetEventHandlers().ContainsByPredicate([&InScript](const FNiagaraEventScriptProperties& Handler)
	{
		return Handler.Script == &InScript;
	}))
	{
		return;
	}

	Emitter = OwningEmitter.Emitter;
	EmitterVersion = EmitterData->Version.VersionGuid;
	UsageId = InScript.GetUsageId();
}

bool FNiagaraEventHandlerHandle::IsValid() const
{
	return GetScript() != nullptr;
}

UNiagaraScript* FNiagaraEventHandlerHandle::GetScript() const
{
	const TConstStructView<FNiagaraEventScriptProperties> Properties = GetProperties();
	return Properties.IsValid() ? Properties->Script.Get() : nullptr;
}

TConstStructView<FNiagaraEventScriptProperties> FNiagaraEventHandlerHandle::GetProperties() const
{
	const UNiagaraEmitter* ResolvedEmitter = Emitter.Get();
	const FVersionedNiagaraEmitterData* EmitterData = ResolvedEmitter ? ResolvedEmitter->GetEmitterData(EmitterVersion) : nullptr;
	if (EmitterData == nullptr || EmitterData->Version.VersionGuid != EmitterVersion)
	{
		return TConstStructView<FNiagaraEventScriptProperties>();
	}

	const FNiagaraEventScriptProperties* Properties = EmitterData->GetEventHandlers().FindByPredicate([this](const FNiagaraEventScriptProperties& Handler)
	{
		return Handler.Script != nullptr && Handler.Script->GetUsage() == ENiagaraScriptUsage::ParticleEventScript && Handler.Script->GetUsageId() == UsageId;
	});
	return Properties ? TConstStructView<FNiagaraEventScriptProperties>(*Properties) : TConstStructView<FNiagaraEventScriptProperties>();
}

bool FNiagaraEventHandlerHandle::operator==(const FNiagaraEventHandlerHandle& Other) const
{
	return Emitter.HasSameIndexAndSerialNumber(Other.Emitter) && EmitterVersion == Other.EmitterVersion && UsageId == Other.UsageId;
}
