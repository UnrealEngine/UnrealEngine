// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"

class UNiagaraSystem;
struct FNiagaraVariable;
struct FVersionedNiagaraEmitterData;

struct FNiagaraGraphCachedDataBase
{
	virtual ~FNiagaraGraphCachedDataBase() = default;
	virtual void GetStaticVariables(TArray<FNiagaraVariable>& OutVars) {}

	virtual bool IsValidForSystem(const UNiagaraSystem* InSystem) const { return false; };
	virtual void SetSourceSystem(const UNiagaraSystem* InSystem) {};

	virtual bool IsValidForEmitter(const FVersionedNiagaraEmitterData* InEmitterData) const { return false; };
	virtual void SetSourceEmitter(const FVersionedNiagaraEmitterData* InEmitterData) {};
};
