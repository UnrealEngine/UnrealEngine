// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

class UNiagaraRendererProperties;
struct FNiagaraEmitterHandle;

namespace UE::Niagara::AssetOperations
{
	/** Tests the selected emitter's parent using the renderer's merge identity. */
	bool HasBaseRenderer(const FNiagaraEmitterHandle& EmitterHandle, const UNiagaraRendererProperties* Renderer);

	/** Requires membership and a different final index in [0, NumRenderers). Callers apply any inheritance authoring restrictions. */
	bool CanMoveRenderer(const FNiagaraEmitterHandle& EmitterHandle, const UNiagaraRendererProperties* Renderer, int32 NewIndex);

	/**
	 * Returns true only for a reorder; rejected and unchanged requests have no edit effects. Inheritance does not restrict native moves.
	 * Uses GetEmitterData version resolution. Suppressing the transaction retains Modify and native notifications.
	 * Standard emitter notifications precede the native binding rebuild, which completes before returning.
	 */
	bool MoveRenderer(const FNiagaraEmitterHandle& EmitterHandle, UNiagaraRendererProperties* Renderer, int32 NewIndex, bool bShouldTransact = true);
}
