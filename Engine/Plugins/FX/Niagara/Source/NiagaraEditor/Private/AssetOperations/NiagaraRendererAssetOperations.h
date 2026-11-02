// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class UNiagaraRendererProperties;
class UNiagaraStatelessEmitter;
struct FVersionedNiagaraEmitter;

namespace UE::Niagara::AssetOperations
{
	/** Tests the selected emitter's parent using the renderer's merge identity. */
	bool HasBaseRenderer(FVersionedNiagaraEmitter Emitter, const UNiagaraRendererProperties* Renderer);

	/** Requires membership, a different final index in [0, NumRenderers), and (unless opted in for processing) a non-inherited renderer. */
	bool CanMoveRenderer(FVersionedNiagaraEmitter Emitter, const UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bAllowInherited = false);
	bool CanMoveRenderer(const UNiagaraStatelessEmitter* Emitter, const UNiagaraRendererProperties* Renderer, int32 NewIndex);

	/**
	 * Returns true only for a reorder; rejected and unchanged requests have no edit effects.
	 * Uses GetEmitterData version resolution. Suppressing the transaction retains Modify and native notifications.
	 * Standard emitter notifications precede the native binding rebuild, which completes before returning.
	 */
	bool MoveRenderer(FVersionedNiagaraEmitter Emitter, UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bShouldTransact = true, bool bAllowInherited = false);
	bool MoveRenderer(UNiagaraStatelessEmitter* Emitter, UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bShouldTransact = true);
}
