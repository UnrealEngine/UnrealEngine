// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"

enum class ENiagaraMessageSeverity : uint8;
class UNiagaraStatelessEmitter;
class UParticleEmitter;
class UParticleLODLevel;

namespace CascadeConvStateless
{
	/**
	 * Configure an already-created stateless emitter from a Cascade emitter's LOD 0. Sets the emitter loop state, spawn
	 * infos, sprite renderer and the InitializeParticle attributes (lifetime/colour/size) from the equivalent Cascade
	 * modules. Warnings/errors are routed to Log. This is the Phase B skeleton — the full module→stateless mapping
	 * (velocity, forces, rotation, shape location, sub-UV, etc.) is Phase C.
	 */
	void BuildStatelessEmitter(UNiagaraStatelessEmitter* StatelessEmitter, UParticleEmitter* CascadeEmitter, UParticleLODLevel* Lod, int32 SortOrderHint, TFunctionRef<void(const FString&, ENiagaraMessageSeverity)> Log);
}
