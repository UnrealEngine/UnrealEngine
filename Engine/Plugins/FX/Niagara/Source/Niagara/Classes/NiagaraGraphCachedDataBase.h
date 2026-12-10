// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
