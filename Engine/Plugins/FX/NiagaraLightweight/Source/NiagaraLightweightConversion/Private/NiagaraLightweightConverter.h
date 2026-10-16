// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FNiagaraSystemViewModel;

/**
 * Creates standard or lightweight emitter copies, transferring supported module settings. Editor-only.
 */
class FNiagaraLightweightConverter
{
public:
	static void ConvertToLightweight(FNiagaraSystemViewModel& SystemViewModel, FGuid EmitterHandleId);
	static void ConvertToStandard(FNiagaraSystemViewModel& SystemViewModel, FGuid EmitterHandleId);
};
